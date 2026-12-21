// SPDX-License-Identifier: GPL-3.0-or-later

// Minimised windows of the workspace (minimised_windows.h): an image window shows a picture of
// its image below its bar (image_thumbnail.h), which fills the window and follows the image, and
// a button of its bar and an entry of its menu switch the picture off and on; minimised windows
// stay where they are dragged, inside the visible workspace; double clicks and the window's menu
// bring them back; the lists of windows keep them. Minimised windows are selected together, by
// clicks and by the rubber band of the process icons, dragged together, restored and closed
// together, and drawn selected.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_thumbnail.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_workspace.h"
#include "minimised_windows.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "status_line.h"
#include "style.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageThumbnail;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::MinimisedWindows;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// A linear image with a smooth background, a brighter disc and a few stars: dark until it is
/// stretched, and every part of it different from the others.
Image sky(std::size_t width, std::size_t height, std::size_t channels = 3) {
    Image image(width, height, channels);
    const double cx = static_cast<double>(width) * 0.6;
    const double cy = static_cast<double>(height) * 0.4;
    const double radius = static_cast<double>(std::min(width, height)) * 0.25;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double disc = std::exp(-(dx * dx + dy * dy) / (radius * radius));
            for (std::size_t c = 0; c < channels; ++c) {
                const double background =
                    0.002 + 0.001 * static_cast<double>(x) / static_cast<double>(width) +
                    0.0005 * static_cast<double>(c) +
                    0.0003 * static_cast<double>((x * 7 + y * 13 + c * 5) % 11) / 11.0;
                image.at(x, y, c) = static_cast<float>(background + 0.02 * disc);
            }
        }
    }
    for (std::size_t star = 0; star < 12; ++star) {
        const std::size_t x = (star * 37 + 11) % width;
        const std::size_t y = (star * 53 + 7) % height;
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, y, c) = 0.9F;
        }
    }
    return image;
}

/// A main window of 1366 by 768 on the offscreen platform, and a directory for its files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_minimised_") + name)),
          settings(QStringLiteral("minimised-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    ImageWindow& open(const Image& image, const std::string& file) {
        const auto path = directory / file;
        starbench::save_image(image, path);
        window.open_files({text_of(path)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
    }

    /// Lets the workspace and the queued work of the windows happen.
    static void settle() {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
    }

    [[nodiscard]] QSize area() const { return window.workspace().viewport()->size(); }

    [[nodiscard]] MinimisedWindows& minimised() const {
        auto* found = window.findChild<MinimisedWindows*>();
        REQUIRE(found != nullptr);
        return *found;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

QMdiSubWindow& sub_of(ImageWindow& window) {
    QMdiSubWindow* sub = window.sub_window();
    REQUIRE(sub != nullptr);
    return *sub;
}

ImageThumbnail& thumbnail_of(ImageWindow& window) {
    ImageThumbnail* thumbnail = window.thumbnail();
    REQUIRE(thumbnail != nullptr);
    return *thumbnail;
}

/// Minimises the window and waits until its picture is up to date.
void minimise(ImageWindow& window) {
    sub_of(window).showMinimized();
    Fixture::settle();
    REQUIRE(wait_until([&] { return thumbnail_of(window).up_to_date(); }));
    Fixture::settle();
}

/// The height of the bar of a floating window.
int bar_height(const QMdiSubWindow& sub) { return sub.contentsMargins().top(); }

/// The rectangle of a part of the bar of the floating window, as the style places it.
QRect bar_part(QMdiSubWindow& sub, QStyle::SubControl part) {
    QStyleOptionTitleBar option;
    option.initFrom(&sub);
    option.subControls = QStyle::SC_All;
    option.titleBarFlags = sub.windowFlags();
    option.titleBarState = static_cast<int>(sub.windowState());
    option.rect = QRect(0, 0, sub.width(), bar_height(sub));
    return sub.style()->subControlRect(QStyle::CC_TitleBar, &option, part, &sub);
}

void send(QWidget& widget, QEvent::Type type, QPoint global, Qt::MouseButton button,
          Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const QPoint local = widget.mapFromGlobal(global);
    QMouseEvent event(type, QPointF(local), QPointF(global), button, buttons, modifiers);
    QApplication::sendEvent(&widget, &event);
}

/// Drags the window, pressed at a point of it, by an offset, as the pointer does: it moves in
/// steps, and the window under it gets the events.
void drag(QMdiSubWindow& sub, QPoint at, QPoint by) {
    const QPoint start = sub.mapToGlobal(at);
    send(sub, QEvent::MouseMove, start, Qt::NoButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    constexpr int steps = 8;
    for (int i = 1; i <= steps; ++i) {
        send(sub, QEvent::MouseMove, start + by * i / steps, Qt::NoButton, Qt::LeftButton);
    }
    send(sub, QEvent::MouseButtonRelease, start + by, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
}

/// The rectangle of the button that switches the picture, as the style places it.
QRect face_button(QMdiSubWindow& sub) { return bar_part(sub, MinimisedWindows::face_button); }

/// Clicks with the left button at a point of the window, as the pointer does, with the keys.
void click(QMdiSubWindow& sub, QPoint at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const QPoint global = sub.mapToGlobal(at);
    send(sub, QEvent::MouseMove, global, Qt::NoButton, Qt::NoButton, modifiers);
    send(sub, QEvent::MouseButtonPress, global, Qt::LeftButton, Qt::LeftButton, modifiers);
    send(sub, QEvent::MouseButtonRelease, global, Qt::LeftButton, Qt::NoButton, modifiers);
    Fixture::settle();
}

/// The width of the window within its frame.
int inner_width(const QMdiSubWindow& sub) {
    return sub.width() - sub.contentsMargins().left() - sub.contentsMargins().right();
}

/// The picture's size for an image of that size in a window of that inner width: as wide as the
/// window, or as high as it is wide for an image higher than wide.
QSize filling(QSize image, int inner) {
    const double reduce = static_cast<double>(inner) / std::max(image.width(), image.height());
    return {static_cast<int>(std::ceil(image.width() * reduce - 1e-6)),
            static_cast<int>(std::ceil(image.height() * reduce - 1e-6))};
}

/// Whether two minimised windows overlap.
bool overlap(const QMdiSubWindow& a, const QMdiSubWindow& b) {
    return a.geometry().intersects(b.geometry());
}

/// A point of the bar's label, and one of the picture below it.
/// A distance of the size given that leads from the point towards the middle of the area.
QPoint inwards(QPoint from, QSize area, QPoint size) {
    return {from.x() > area.width() / 2 ? -size.x() : size.x(),
            from.y() > area.height() / 2 ? -size.y() : size.y()};
}

QPoint on_label(QMdiSubWindow& sub) { return bar_part(sub, QStyle::SC_TitleBarLabel).center(); }
QPoint on_picture(QMdiSubWindow& sub) { return {sub.width() / 2, bar_height(sub) + 20}; }

/// The largest difference of a channel between two pictures of the same size.
int largest_difference(const QImage& a, const QImage& b) {
    REQUIRE(a.size() == b.size());
    int largest = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            largest = std::max({largest, std::abs(qRed(p) - qRed(q)),
                                std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))});
        }
    }
    return largest;
}

double mean_brightness(const QImage& picture) {
    double sum = 0.0;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            sum += qGray(picture.pixel(x, y));
        }
    }
    return sum / std::max(1, picture.width() * picture.height());
}

/// What a view of the window's image shows at the size of its picture when it fits the image,
/// with the window's display stretch.
QImage view_at_picture_size(ImageWindow& window) {
    ImageView reference(window.session());
    reference.resize(thumbnail_of(window).picture_size());
    reference.set_display_stretch(window.view().display_stretch());
    reference.zoom_to_fit();
    return reference.converted().convertToFormat(QImage::Format_RGB32);
}

} // namespace

TEST_CASE("minimised windows: an image window shows a picture of its image below its bar",
          "[app][minimised]") {
    Fixture fixture("picture");
    ImageWindow& window = fixture.open(sky(300, 200), "sky.fits");
    window.view().set_display_stretch(true);
    QMdiSubWindow& sub = sub_of(window);
    ImageThumbnail& thumbnail = thumbnail_of(window);
    // Nothing is converted while the window is not minimised.
    CHECK_FALSE(thumbnail.isVisible());
    CHECK(thumbnail.conversions() == 0);

    minimise(window);
    REQUIRE(sub.isMinimized());
    CHECK_FALSE(sub.isShaded());
    CHECK(thumbnail.isVisible());
    CHECK(thumbnail.conversions() == 1);
    // As wide as the workspace makes any minimised window; the picture fills it within the frame,
    // directly below the bar, in the image's proportions.
    const QMargins frame = sub.contentsMargins();
    CHECK(sub.width() == sub.minimumSizeHint().width());
    const int inner = inner_width(sub);
    const QSize size = filling(QSize(300, 200), inner);
    CHECK(size.width() == inner);
    CHECK(thumbnail.picture_size() == size);
    CHECK(thumbnail.picture().size() == size * static_cast<int>(thumbnail.devicePixelRatioF()));
    CHECK(thumbnail.geometry() == QRect(frame.left(), bar_height(sub), inner, size.height()));
    CHECK(sub.height() == bar_height(sub) + size.height() + frame.bottom());
    const QRect picture = thumbnail.picture_rect();
    CHECK(picture == thumbnail.rect());
    // The pointer goes through the picture to the window, which handles it.
    CHECK(thumbnail.testAttribute(Qt::WA_TransparentForMouseEvents));

    // The picture is what a view of its size shows when it fits the image, with the display
    // stretch: the same conversion of the same image, so at most a rounding apart.
    REQUIRE(window.view().display_stretch());
    const QImage stretched = thumbnail.picture().convertToFormat(QImage::Format_RGB32);
    CHECK(largest_difference(stretched, view_at_picture_size(window)) <= 1);
    // And it is drawn where it lies: in the window, every pixel between the bar and the frame,
    // the left and right edges and the bottom edge included, is the picture's; none has the
    // colour of the panels.
    const QImage drawn = sub.grab().toImage().convertToFormat(QImage::Format_RGB32);
    REQUIRE(drawn.size() == sub.size());
    const QImage below_bar = drawn.copy(QRect(frame.left(), bar_height(sub), inner, size.height()));
    CHECK(largest_difference(below_bar, stretched) == 0);
    for (int y = bar_height(sub); y < sub.height() - frame.bottom(); ++y) {
        CHECK(drawn.pixelColor(frame.left(), y) != starbench::app::panel_colour());
        CHECK(drawn.pixelColor(sub.width() - 1 - frame.right(), y) !=
              starbench::app::panel_colour());
    }
    for (int x = frame.left(); x < sub.width() - frame.right(); ++x) {
        CHECK(drawn.pixelColor(x, sub.height() - 1 - frame.bottom()) !=
              starbench::app::panel_colour());
    }

    // Without the display stretch, the linear image: much darker, as the view shows it.
    window.view().set_display_stretch(false);
    REQUIRE(wait_until([&] { return thumbnail.up_to_date(); }));
    const QImage linear = thumbnail.picture().convertToFormat(QImage::Format_RGB32);
    CHECK(largest_difference(linear, view_at_picture_size(window)) <= 1);
    CHECK(mean_brightness(linear) + 40.0 < mean_brightness(stretched));
    CHECK(thumbnail.conversions() == 2);

    // A process window has none.
    starbench::app::ProcessWindow* process =
        fixture.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    // It floats until it is minimised; then a minimised window of the workspace holds it.
    QMdiSubWindow* process_sub = fixture.window.minimise_process_window(process);
    REQUIRE(process_sub != nullptr);
    Fixture::settle();
    REQUIRE(process_sub->isMinimized());
    CHECK(MinimisedWindows::face_of(*process_sub) == nullptr);
    CHECK(process_sub->size() == process_sub->minimumSizeHint());
    // Nor the button that switches it, nor the entry of the menu.
    CHECK_FALSE(face_button(*process_sub).isValid());
    CHECK_FALSE(MinimisedWindows::face_button_state(process_sub).has_value());
    QAction* entry = fixture.minimised().face_action(*process_sub);
    REQUIRE(entry != nullptr);
    process_sub->systemMenu()->popup(QPoint(10, 10));
    Fixture::settle();
    CHECK_FALSE(entry->isVisible());
    process_sub->systemMenu()->close();
}

TEST_CASE("minimised windows: the picture follows steps, undo and the shape of the image",
          "[app][minimised]") {
    Fixture fixture("follows");
    ImageWindow& window = fixture.open(sky(300, 200), "follows.fits");
    ImageSession& session = window.session();
    ImageThumbnail& thumbnail = thumbnail_of(window);
    QMdiSubWindow& sub = sub_of(window);
    minimise(window);
    const QImage before = thumbnail.picture().convertToFormat(QImage::Format_RGB32);
    const int conversions = thumbnail.conversions();

    QObject owner;
    const auto apply = [&](const char* identifier, const starbench::ParameterSet& parameters) {
        REQUIRE(session.apply(&owner, starbench::app::test::process(identifier), parameters,
                              starbench::app::ComputeDevices::cpu()));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        REQUIRE(wait_until([&] { return thumbnail.up_to_date(); }));
        Fixture::settle();
    };
    // A strong stretch of its own: the display stretch no longer applies.
    starbench::ParameterSet midtone =
        starbench::app::test::process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.002);
    apply("midtone_stretch", midtone);
    const QImage after = thumbnail.picture().convertToFormat(QImage::Format_RGB32);
    CHECK(largest_difference(after, before) > 10);
    CHECK(largest_difference(after, view_at_picture_size(window)) <= 1);
    CHECK(thumbnail.conversions() == conversions + 1);

    REQUIRE(session.undo(&owner));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(wait_until([&] { return thumbnail.up_to_date(); }));
    CHECK(largest_difference(thumbnail.picture().convertToFormat(QImage::Format_RGB32), before) <=
          1);

    // A crop to a tall image: the picture is as high as the window is wide now, in the middle
    // between bands of the colour around images in the view, and the window taller.
    const int wide_height = sub.height();
    const int inner = inner_width(sub);
    starbench::ParameterSet crop = starbench::app::test::process("crop").default_parameters();
    crop.set("left", std::int64_t{50});
    crop.set("top", std::int64_t{0});
    crop.set("width", std::int64_t{100});
    crop.set("height", std::int64_t{200});
    apply("crop", crop);
    CHECK(thumbnail.picture_size() == filling(QSize(100, 200), inner));
    CHECK(thumbnail.picture_size().height() == inner);
    CHECK(thumbnail.height() == inner);
    CHECK(sub.height() > wide_height);
    CHECK(sub.height() == bar_height(sub) + thumbnail.height() + sub.contentsMargins().bottom());
    const QRect tall = thumbnail.picture_rect();
    CHECK(tall.top() == 0);
    CHECK(std::abs(tall.left() - (thumbnail.width() - tall.right() - 1)) <= 1);
    const QImage bands = thumbnail.grab().toImage();
    CHECK(bands.pixelColor(0, inner / 2) == starbench::app::workspace_colour());
    CHECK(bands.pixelColor(inner - 1, inner / 2) == starbench::app::workspace_colour());

    // While the window is restored, steps convert nothing.
    sub.showNormal();
    Fixture::settle();
    CHECK_FALSE(thumbnail.isVisible());
    const int restored = thumbnail.conversions();
    REQUIRE(session.undo(&owner));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    window.view().set_display_stretch(false);
    Fixture::settle();
    CHECK(thumbnail.conversions() == restored);
    minimise(window);
    CHECK(thumbnail.conversions() == restored + 1);
    CHECK(thumbnail.picture_size() == filling(QSize(300, 200), inner));
}

TEST_CASE("minimised windows: minimised where its bar was, and it stays where it is dragged",
          "[app][minimised]") {
    Fixture fixture("drag");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    QMdiSubWindow& sub = sub_of(first);
    QMdiSubWindow& other = sub_of(second);
    MinimisedWindows& minimised = fixture.minimised();
    const QSize area = fixture.area();

    // A minimised window stays where its bar was: its top left corner is the window's.
    const QPoint first_corner = sub.pos();
    const QPoint second_corner = other.pos();
    REQUIRE(QRect(QPoint(0, 0), area).contains(first_corner));
    minimise(first);
    CHECK(sub.pos() == first_corner);
    CHECK(minimised.place(sub) == sub.pos());

    // Dragged by its bar, it follows the pointer.
    const QPoint start = sub.pos();
    drag(sub, on_label(sub), QPoint(500, 300));
    CHECK(sub.pos() == start + QPoint(500, 300));
    CHECK(minimised.place(sub) == sub.pos());
    // And by its picture.
    drag(sub, on_picture(sub), QPoint(100, 50));
    const QPoint put = start + QPoint(600, 350);
    CHECK(sub.pos() == put);
    CHECK(sub.isMinimized());

    // A press on a button of its bar does not drag it (released away from the button, which
    // then does nothing).
    QPointer<QMdiSubWindow> alive(&sub);
    drag(sub, bar_part(sub, QStyle::SC_TitleBarCloseButton).center(), QPoint(-200, -100));
    REQUIRE(alive != nullptr);
    CHECK(sub.pos() == put);

    // Another window minimised: it stays where its own bar was; the first stays.
    minimise(second);
    CHECK(sub.pos() == put);
    CHECK(other.pos() == second_corner);
    // Restored again: the first stays.
    other.showNormal();
    Fixture::settle();
    CHECK(sub.pos() == put);
    // The workspace a little smaller and back: it stays.
    fixture.window.resize(1300, 740);
    Fixture::settle();
    CHECK(sub.pos() == put);
    fixture.window.resize(1366, 768);
    Fixture::settle();
    CHECK(sub.pos() == put);
    // Another window reaching beyond the workspace, which scrolls: the other windows move, the
    // minimised one stays in its place in the visible workspace.
    const QRect other_frame(area.width() - 150, 20, 400, 300);
    other.setGeometry(other_frame);
    Fixture::settle();
    QScrollBar* scroll = fixture.window.workspace().horizontalScrollBar();
    REQUIRE(scroll->maximum() > 0);
    scroll->setValue(scroll->maximum());
    Fixture::settle();
    CHECK(other.x() < other_frame.x());
    CHECK(sub.pos() == put);
    scroll->setValue(0);
    other.setGeometry(QRect(40, 20, 400, 300));
    Fixture::settle();
    CHECK(sub.pos() == put);

    // Restored, it gets its size and place back; minimised again, it goes back to where the
    // user put it, each time.
    sub.showNormal();
    Fixture::settle();
    CHECK_FALSE(sub.isMinimized());
    CHECK_FALSE(thumbnail_of(first).isVisible());
    CHECK(first.isVisible());
    const QRect normal = sub.geometry();
    CHECK(normal.topLeft() == first_corner);
    for (int round = 0; round < 2; ++round) {
        sub.showMinimized();
        Fixture::settle();
        CHECK(sub.pos() == put);
        sub.showNormal();
        Fixture::settle();
        CHECK(sub.geometry() == normal);
    }
    // The restored window moved and resized: minimised, it is at its place again, and
    // restored where it was moved to.
    const QRect moved = normal.translated(60, 40).adjusted(-10, -10, 30, 20);
    sub.setGeometry(moved);
    Fixture::settle();
    sub.showMinimized();
    Fixture::settle();
    CHECK(sub.pos() == put);
    sub.showNormal();
    Fixture::settle();
    CHECK(sub.geometry() == moved);

    // A window that was minimised before goes back to its own place, also when its bar now is
    // where another minimised window lies.
    sub.showMinimized();
    Fixture::settle();
    other.move(sub.pos());
    Fixture::settle();
    minimise(second);
    CHECK(other.pos() == second_corner);
    CHECK(sub.pos() == put);
}

TEST_CASE("minimised windows: a minimised window cannot leave the visible workspace",
          "[app][minimised]") {
    Fixture fixture("inside");
    ImageWindow& window = fixture.open(sky(300, 200), "inside.fits");
    QMdiSubWindow& sub = sub_of(window);
    MinimisedWindows& minimised = fixture.minimised();
    minimise(window);
    const QSize area = fixture.area();

    // Dragged far beyond the top left corner, it stops at it; beyond the bottom right, there.
    drag(sub, on_label(sub), QPoint(-3000, -3000));
    CHECK(sub.pos() == QPoint(0, 0));
    drag(sub, on_label(sub), QPoint(5000, 5000));
    CHECK(sub.geometry().bottomRight() == QPoint(area.width() - 1, area.height() - 1));
    const QPoint put(area.width() - sub.width() - 20, area.height() - sub.height() - 10);
    minimised.move_to(sub, put);
    CHECK(sub.pos() == put);

    // The workspace smaller: the window moves in as far as needed; larger again: back.
    fixture.window.resize(900, 600);
    Fixture::settle();
    const QSize small = fixture.area();
    REQUIRE(small.width() < put.x() + sub.width());
    CHECK(sub.geometry().right() == small.width() - 1);
    CHECK(sub.geometry().bottom() == small.height() - 1);
    CHECK(minimised.place(sub) == put);
    fixture.window.resize(1366, 768);
    Fixture::settle();
    CHECK(sub.pos() == put);
    // Smaller than the window: its top left corner stays in view.
    fixture.window.resize(300, 200);
    Fixture::settle();
    CHECK(sub.x() == 0);
    CHECK(sub.y() >= 0);
    fixture.window.resize(1366, 768);
    Fixture::settle();
    CHECK(sub.pos() == put);

    // Restored, and minimised again while the workspace is smaller: shown moved in, it keeps its
    // place, and goes back to it when the workspace is larger again.
    sub.showNormal();
    Fixture::settle();
    REQUIRE_FALSE(sub.isMinimized());
    fixture.window.resize(900, 600);
    Fixture::settle();
    sub.showMinimized();
    Fixture::settle();
    REQUIRE(sub.isMinimized());
    CHECK(sub.geometry().right() == fixture.area().width() - 1);
    CHECK(sub.geometry().bottom() == fixture.area().height() - 1);
    CHECK(minimised.place(sub) == put);
    fixture.window.resize(1366, 768);
    Fixture::settle();
    CHECK(sub.pos() == put);
    CHECK(minimised.place(sub) == put);
}

TEST_CASE("minimised windows: restored by a double click, the buttons or the window's menu",
          "[app][minimised]") {
    Fixture fixture("restore");
    ImageWindow& window = fixture.open(sky(300, 200), "restore.fits");
    QMdiSubWindow& sub = sub_of(window);
    minimise(window);
    const QRect bar_label = bar_part(sub, QStyle::SC_TitleBarLabel);

    // The bar has the buttons to restore, maximise and close it.
    CHECK(bar_part(sub, QStyle::SC_TitleBarNormalButton).isValid());
    CHECK(bar_part(sub, QStyle::SC_TitleBarMaxButton).isValid());
    CHECK(bar_part(sub, QStyle::SC_TitleBarCloseButton).isValid());
    CHECK(bar_label.isValid());

    // Its tooltip gives the whole name.
    CHECK(window.rename(QStringLiteral("A rather long name for a small window")).isEmpty());
    Fixture::settle();
    QHelpEvent tip(QEvent::ToolTip, on_picture(sub), sub.mapToGlobal(on_picture(sub)));
    QApplication::sendEvent(&sub, &tip);
    CHECK(QToolTip::text().contains(QStringLiteral("A rather long name for a small window")));
    QToolTip::hideText();

    // A double click on the picture restores it.
    const QPoint at = sub.mapToGlobal(on_picture(sub));
    send(sub, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK_FALSE(sub.isMinimized());
    CHECK(window.isVisible());

    // A double click on the bar too.
    minimise(window);
    const QPoint label = sub.mapToGlobal(bar_part(sub, QStyle::SC_TitleBarLabel).center());
    send(sub, QEvent::MouseMove, label, Qt::NoButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonDblClick, label, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, label, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK_FALSE(sub.isMinimized());

    // The restore button.
    minimise(window);
    const QPoint button = bar_part(sub, QStyle::SC_TitleBarNormalButton).center();
    QTest::mouseMove(&sub, button);
    QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, button);
    Fixture::settle();
    CHECK_FALSE(sub.isMinimized());

    // The window's menu, by a click with the right button on the picture: restore, maximise
    // and close are there.
    minimise(window);
    QContextMenuEvent menu_event(QContextMenuEvent::Mouse, on_picture(sub),
                                 sub.mapToGlobal(on_picture(sub)));
    QApplication::sendEvent(&sub, &menu_event);
    Fixture::settle();
    QMenu* menu = sub.systemMenu();
    REQUIRE(menu != nullptr);
    CHECK(menu->isVisible());
    QAction* maximise = nullptr;
    int enabled = 0;
    for (QAction* action : menu->actions()) {
        if (action->text().remove(QLatin1Char('&')).startsWith(QStringLiteral("Maximi"))) {
            maximise = action;
        }
        enabled += action->isEnabled() && !action->isSeparator() ? 1 : 0;
    }
    REQUIRE(maximise != nullptr);
    CHECK(maximise->isEnabled());
    CHECK(enabled >= 3);
    menu->close();
    maximise->trigger();
    Fixture::settle();
    CHECK(sub.isMaximized());
    CHECK_FALSE(thumbnail_of(window).isVisible());
}

TEST_CASE("minimised windows: the lists of windows and switching keep a minimised image",
          "[app][minimised]") {
    Fixture fixture("lists");
    ImageWindow& first = fixture.open(sky(300, 200), "listed.fits");
    ImageWindow& second = fixture.open(sky(200, 300), "other.fits");
    minimise(first);
    QMdiSubWindow& sub = sub_of(first);

    const auto windows = fixture.window.image_windows();
    CHECK(std::find(windows.begin(), windows.end(), &first) != windows.end());
    CHECK(sub.windowTitle().startsWith(QStringLiteral("listed")));
    starbench::app::MainWindowWorkspace workspace(fixture.window, fixture.pool);
    bool listed = false;
    for (const starbench::app::McpImage& image : workspace.images()) {
        listed = listed || image.session == &first.session();
    }
    CHECK(listed);

    // Switching from window to window reaches it and leaves it minimised where it is.
    const QPoint place = sub.pos();
    fixture.window.activate(&second);
    fixture.window.workspace().activateNextSubWindow();
    Fixture::settle();
    CHECK(fixture.window.workspace().activeSubWindow() == &sub);
    CHECK(fixture.window.active_image_window() == &first);
    CHECK(sub.isMinimized());
    CHECK(sub.pos() == place);

    // Another window maximised covers the workspace with the minimised one; it stays minimised
    // in its place, and is there when the other is restored.
    sub_of(second).showMaximized();
    Fixture::settle();
    CHECK(sub.isMinimized());
    CHECK(sub.pos() == place);
    sub_of(second).showNormal();
    Fixture::settle();
    CHECK(sub.isMinimized());
    CHECK(sub.pos() == place);
    CHECK(thumbnail_of(first).isVisible());
}

TEST_CASE("minimised windows: a process window is movable too, without a picture",
          "[app][minimised]") {
    Fixture fixture("process");
    starbench::app::ProcessWindow* process =
        fixture.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    // It floats until it is minimised; then a minimised window of the workspace holds it.
    QMdiSubWindow* sub = fixture.window.minimise_process_window(process);
    REQUIRE(sub != nullptr);
    Fixture::settle();
    REQUIRE(sub->isMinimized());
    const QSize area = fixture.area();
    CHECK(MinimisedWindows::face_of(*sub) == nullptr);
    CHECK(sub->size() == sub->minimumSizeHint());
    CHECK(QRect(QPoint(0, 0), area).contains(sub->geometry()));
    const QPoint start = sub->pos();
    const QPoint by = inwards(start, area, QPoint(200, 100));
    drag(*sub, on_label(*sub), by);
    CHECK(sub->pos() == start + by);
    fixture.window.resize(1300, 700);
    Fixture::settle();
    CHECK(sub->pos() == start + by);
}

TEST_CASE("minimised windows: very wide and very tall images keep their proportions",
          "[app][minimised]") {
    Fixture fixture("shapes");
    ImageWindow& wide = fixture.open(sky(1000, 40), "wide.fits");
    ImageWindow& tall = fixture.open(sky(40, 1000), "tall.fits");
    minimise(wide);
    minimise(tall);
    QMdiSubWindow& wide_sub = sub_of(wide);
    QMdiSubWindow& tall_sub = sub_of(tall);
    const int inner = inner_width(wide_sub);
    // A strip as wide as the window, and a narrow picture as high as the window is wide: the
    // window is never much higher than wide.
    CHECK(thumbnail_of(wide).picture_size() == filling(QSize(1000, 40), inner));
    CHECK(thumbnail_of(wide).picture_rect() == thumbnail_of(wide).rect());
    CHECK(thumbnail_of(tall).picture_size() == filling(QSize(40, 1000), inner));
    CHECK(thumbnail_of(tall).height() == inner);
    CHECK(tall_sub.width() == wide_sub.width());
    CHECK(tall_sub.height() == bar_height(tall_sub) + inner + tall_sub.contentsMargins().bottom());
    CHECK_FALSE(overlap(wide_sub, tall_sub));
}

TEST_CASE("minimised windows: a button of the bar switches the picture off and on",
          "[app][minimised]") {
    Fixture fixture("switch");
    ImageWindow& window = fixture.open(sky(300, 200), "switch.fits");
    QMdiSubWindow& sub = sub_of(window);
    ImageThumbnail& thumbnail = thumbnail_of(window);
    MinimisedWindows& minimised = fixture.minimised();
    // A window that is not minimised has no such button.
    CHECK_FALSE(face_button(sub).isValid());
    minimise(window);
    const QRect with_picture = sub.geometry();
    const int conversions = thumbnail.conversions();

    // At the right with the other buttons, left of them, of their size; the title ends before it.
    const QRect button = face_button(sub);
    const QRect restore = bar_part(sub, QStyle::SC_TitleBarNormalButton);
    REQUIRE(button.isValid());
    CHECK(button.size() == restore.size());
    CHECK(button.top() == restore.top());
    CHECK(button.right() < restore.left());
    CHECK(restore.left() - button.right() ==
          bar_part(sub, QStyle::SC_TitleBarMaxButton).left() - restore.right());
    CHECK(bar_part(sub, QStyle::SC_TitleBarLabel).right() < button.left());
    CHECK(MinimisedWindows::bar_part_at(sub, button.center()) == MinimisedWindows::face_button);
    CHECK(MinimisedWindows::face_button_state(&sub) == std::optional<bool>(true));
    // Its tooltip says what it does.
    QHelpEvent tip(QEvent::ToolTip, button.center(), sub.mapToGlobal(button.center()));
    QApplication::sendEvent(&sub, &tip);
    CHECK(QToolTip::text().contains(QStringLiteral("Hide the picture")));
    QToolTip::hideText();

    // A click switches the picture off: the window is its bar alone, as a minimised window
    // without a picture, and its bar stays where it was; it is neither dragged nor restored.
    click(sub, button.center());
    CHECK(sub.isMinimized());
    CHECK_FALSE(thumbnail.isVisible());
    CHECK(sub.pos() == with_picture.topLeft());
    CHECK(sub.size() == sub.minimumSizeHint());
    CHECK(sub.height() == bar_height(sub));
    CHECK_FALSE(minimised.face_shown(sub));
    CHECK(MinimisedWindows::face_button_state(&sub) == std::optional<bool>(false));
    QHelpEvent tip_off(QEvent::ToolTip, button.center(), sub.mapToGlobal(button.center()));
    QApplication::sendEvent(&sub, &tip_off);
    CHECK(QToolTip::text().contains(QStringLiteral("Show the picture")));
    QToolTip::hideText();

    // Nothing is converted while it is off, whatever changes.
    window.view().set_display_stretch(false);
    QObject owner;
    starbench::ParameterSet midtone =
        starbench::app::test::process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.01);
    REQUIRE(window.session().apply(&owner, starbench::app::test::process("midtone_stretch"),
                                   midtone, starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !window.session().busy(); }));
    Fixture::settle();
    CHECK(thumbnail.conversions() == conversions);
    CHECK_FALSE(thumbnail.isVisible());

    // A second click switches it on: the picture is back, of what the image is now.
    click(sub, face_button(sub).center());
    CHECK(sub.isMinimized());
    CHECK(thumbnail.isVisible());
    CHECK(sub.geometry() == with_picture);
    REQUIRE(wait_until([&] { return thumbnail.up_to_date(); }));
    CHECK(thumbnail.conversions() == conversions + 1);
    CHECK(largest_difference(thumbnail.picture().convertToFormat(QImage::Format_RGB32),
                             view_at_picture_size(window)) <= 1);

    // A double click on the button switches once and does not restore the window.
    const QPoint at = sub.mapToGlobal(face_button(sub).center());
    send(sub, QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK(sub.isMinimized());
    CHECK_FALSE(minimised.face_shown(sub));
    CHECK(sub.pos() == with_picture.topLeft());

    // Pressed on the button and dragged away: the window does not move, and released away from
    // the button nothing is switched.
    drag(sub, face_button(sub).center(), QPoint(-200, -100));
    CHECK(sub.pos() == with_picture.topLeft());
    CHECK_FALSE(minimised.face_shown(sub));
    // The bar alone is still dragged by its label, and stays where it is put.
    drag(sub, on_label(sub), QPoint(300, 200));
    CHECK(sub.pos() == with_picture.topLeft() + QPoint(300, 200));
    // Double-clicked on its label, it is restored, and minimised again it keeps its choice.
    const QPoint label = sub.mapToGlobal(on_label(sub));
    send(sub, QEvent::MouseMove, label, Qt::NoButton, Qt::NoButton);
    send(sub, QEvent::MouseButtonDblClick, label, Qt::LeftButton, Qt::LeftButton);
    send(sub, QEvent::MouseButtonRelease, label, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK_FALSE(sub.isMinimized());
    CHECK_FALSE(face_button(sub).isValid());
    sub.showMinimized();
    Fixture::settle();
    CHECK(sub.isMinimized());
    CHECK_FALSE(thumbnail.isVisible());
    CHECK(sub.height() == bar_height(sub));
    // Where it was dragged.
    CHECK(sub.pos() == with_picture.topLeft() + QPoint(300, 200));
}

TEST_CASE("minimised windows: the window's menu switches the picture too, also from the keyboard",
          "[app][minimised]") {
    Fixture fixture("menu");
    ImageWindow& window = fixture.open(sky(300, 200), "menu.fits");
    QMdiSubWindow& sub = sub_of(window);
    MinimisedWindows& minimised = fixture.minimised();
    QAction* entry = minimised.face_action(sub);
    REQUIRE(entry != nullptr);
    REQUIRE(sub.systemMenu() != nullptr);
    CHECK(sub.systemMenu()->actions().contains(entry));
    CHECK(entry->isCheckable());
    CHECK(entry->text().remove(QLatin1Char('&')) == QStringLiteral("Show Picture"));
    // Only while minimised.
    sub.systemMenu()->popup(sub.mapToGlobal(QPoint(10, 10)));
    Fixture::settle();
    CHECK_FALSE(entry->isVisible());
    sub.systemMenu()->close();

    minimise(window);
    QContextMenuEvent menu_event(QContextMenuEvent::Mouse, on_picture(sub),
                                 sub.mapToGlobal(on_picture(sub)));
    QApplication::sendEvent(&sub, &menu_event);
    Fixture::settle();
    REQUIRE(sub.systemMenu()->isVisible());
    CHECK(entry->isVisible());
    CHECK(entry->isChecked());
    sub.systemMenu()->close();
    const QPoint place = sub.pos();
    entry->trigger();
    Fixture::settle();
    CHECK(sub.isMinimized());
    CHECK_FALSE(minimised.face_shown(sub));
    CHECK_FALSE(thumbnail_of(window).isVisible());
    CHECK(sub.height() == bar_height(sub));
    CHECK(sub.pos() == place);

    // From the keyboard (the menu key on the active window, which has the focus): the same menu,
    // the entry off now; and by Shift+F10.
    fixture.window.workspace().setActiveSubWindow(&sub);
    Fixture::settle();
    REQUIRE(QApplication::focusWidget() == &sub);
    QTest::keyClick(fixture.window.windowHandle(), Qt::Key_Menu);
    Fixture::settle();
    REQUIRE(sub.systemMenu()->isVisible());
    CHECK(entry->isVisible());
    CHECK_FALSE(entry->isChecked());
    sub.systemMenu()->close();
    Fixture::settle();
    QTest::keyClick(fixture.window.windowHandle(), Qt::Key_F10, Qt::ShiftModifier);
    Fixture::settle();
    REQUIRE(sub.systemMenu()->isVisible());
    sub.systemMenu()->close();
    entry->trigger();
    Fixture::settle();
    CHECK(minimised.face_shown(sub));
    CHECK(thumbnail_of(window).isVisible());
    CHECK(sub.height() > bar_height(sub));
    CHECK(sub.pos() == place);
}

TEST_CASE("minimised windows: the choice made last carries to the next window and start",
          "[app][minimised]") {
    Fixture fixture("carry");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(300, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(300, 200), "third.fits");
    MinimisedWindows& minimised = fixture.minimised();
    CHECK(minimised.faces_shown());

    // The picture switched off on one window: the next one minimised has none, and converts
    // nothing.
    minimise(first);
    click(sub_of(first), face_button(sub_of(first)).center());
    CHECK_FALSE(minimised.faces_shown());
    CHECK_FALSE(fixture.settings.store.value(QString::fromLatin1(MinimisedWindows::faces_shown_key))
                    .toBool());
    sub_of(second).showMinimized();
    Fixture::settle();
    CHECK_FALSE(minimised.face_shown(sub_of(second)));
    CHECK_FALSE(thumbnail_of(second).isVisible());
    CHECK(thumbnail_of(second).conversions() == 0);
    CHECK(sub_of(second).height() == bar_height(sub_of(second)));

    // Switched on there: the windows minimised from then on show it; the first keeps its own
    // choice, also when it is restored and minimised again.
    click(sub_of(second), face_button(sub_of(second)).center());
    CHECK(minimised.faces_shown());
    minimise(third);
    CHECK(minimised.face_shown(sub_of(third)));
    CHECK(thumbnail_of(third).isVisible());
    sub_of(first).showNormal();
    Fixture::settle();
    sub_of(first).showMinimized();
    Fixture::settle();
    CHECK_FALSE(minimised.face_shown(sub_of(first)));
    CHECK_FALSE(thumbnail_of(first).isVisible());

    // Off again, and a new main window with the same settings starts with it off.
    click(sub_of(third), face_button(sub_of(third)).center());
    CHECK_FALSE(minimised.faces_shown());
    QThreadPool pool;
    MainWindow next(pool, fixture.settings.settings);
    next.set_confirm_discard(false);
    next.resize(1366, 768);
    next.show();
    REQUIRE(QTest::qWaitForWindowExposed(&next));
    auto* next_minimised = next.findChild<MinimisedWindows*>();
    REQUIRE(next_minimised != nullptr);
    CHECK_FALSE(next_minimised->faces_shown());
    const auto path = fixture.directory / "next.fits";
    starbench::save_image(sky(300, 200), path);
    next.open_files({text_of(path)});
    REQUIRE(wait_until([&] { return next.files_opening() == 0; }));
    Fixture::settle();
    ImageWindow* opened = next.active_image_window();
    REQUIRE(opened != nullptr);
    sub_of(*opened).showMinimized();
    Fixture::settle();
    CHECK_FALSE(thumbnail_of(*opened).isVisible());
    CHECK(thumbnail_of(*opened).conversions() == 0);
    CHECK(sub_of(*opened).height() == bar_height(sub_of(*opened)));
}

TEST_CASE("minimised windows: windows with and without pictures are placed apart",
          "[app][minimised]") {
    Fixture fixture("mixed");
    MinimisedWindows& minimised = fixture.minimised();
    std::vector<ImageWindow*> windows;
    for (int i = 0; i < 7; ++i) {
        windows.push_back(&fixture.open(i % 2 == 0 ? sky(300, 200) : sky(200, 300),
                                        "mixed_" + std::to_string(i) + ".fits"));
    }
    const QSize area = fixture.area();
    std::vector<QMdiSubWindow*> placed;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        // Every third window switches the choice before the next one is minimised.
        if (i % 3 == 2) {
            QMdiSubWindow& last = *placed.back();
            minimised.set_face_shown(last, !minimised.face_shown(last));
            Fixture::settle();
        }
        QMdiSubWindow& sub = sub_of(*windows[i]);
        sub.showMinimized();
        Fixture::settle();
        INFO("window " << i << " at " << sub.x() << ", " << sub.y() << ", " << sub.width() << " x "
                       << sub.height());
        CHECK(QRect(QPoint(0, 0), area).contains(sub.geometry()));
        // Placed where no other minimised window is.
        for (const QMdiSubWindow* other : placed) {
            CHECK_FALSE(sub.geometry()
                            .adjusted(-MinimisedWindows::gap + 1, -MinimisedWindows::gap + 1,
                                      MinimisedWindows::gap - 1, MinimisedWindows::gap - 1)
                            .intersects(other->geometry()));
        }
        placed.push_back(&sub);
    }
    // Both kinds are there.
    const auto bars = std::count_if(placed.begin(), placed.end(), [&](const QMdiSubWindow* sub) {
        return sub->height() == bar_height(*sub);
    });
    CHECK(bars > 0);
    CHECK(bars < static_cast<long>(placed.size()));
}

TEST_CASE("minimised windows: the title keeps a few letters beside the buttons",
          "[app][minimised]") {
    Fixture fixture("title");
    ImageWindow& window = fixture.open(sky(300, 200), "title.fits");
    QMdiSubWindow& sub = sub_of(window);
    CHECK(window.rename(QStringLiteral("abcdefghijklmnopqrstuvwxyz abcdefghijklmnopqrstuvwxyz"))
              .isEmpty());
    minimise(window);
    // At the least width of a minimised window.
    CHECK(sub.width() == sub.minimumSizeHint().width());
    const QRect label = bar_part(sub, QStyle::SC_TitleBarLabel);
    CHECK(label.right() < face_button(sub).left());
    // In the weight of the active window's title, cut with an ellipsis: at least four letters
    // stay before it.
    QFont font = sub.font();
    font.setWeight(starbench::app::title_weight);
    const QString shown = QFontMetrics(font).elidedText(
        sub.windowTitle().remove(QStringLiteral("[*]")), Qt::ElideRight, label.width());
    INFO("shown: " << shown.toStdString() << ", room " << label.width());
    CHECK(shown.endsWith(QChar(0x2026)));
    CHECK(shown.size() - 1 >= 4);
    // The tooltip gives it whole.
    QHelpEvent tip(QEvent::ToolTip, label.center(), sub.mapToGlobal(label.center()));
    QApplication::sendEvent(&sub, &tip);
    CHECK(QToolTip::text().contains(
        QStringLiteral("abcdefghijklmnopqrstuvwxyz abcdefghijklmnopqrstuvwxyz")));
    QToolTip::hideText();
}

TEST_CASE("minimised windows: the button of the picture looks as the others do",
          "[app][minimised]") {
    Fixture fixture("look");
    ImageWindow& window = fixture.open(sky(300, 200), "look.fits");
    QMdiSubWindow& sub = sub_of(window);
    minimise(window);
    const QRect button = face_button(sub);
    const QRect restore = bar_part(sub, QStyle::SC_TitleBarNormalButton);
    // A point of the button's fill beside its symbol.
    const auto fill = [&](const QRect& rect) {
        return sub.grab().toImage().pixelColor(rect.left() + 2, rect.center().y());
    };
    const QColor rest = fill(button);
    CHECK(rest == fill(restore));
    // The window shows the part under the pointer once it has settled after being resized.
    const auto over = [&](const QRect& rect) {
        return wait_until([&] {
            send(sub, QEvent::MouseMove, sub.mapToGlobal(rect.center()), Qt::NoButton,
                 Qt::NoButton);
            return fill(rect) != rest;
        });
    };
    // Pressed, and released away from it, which clicks nothing.
    const auto pressed = [&](const QRect& rect) {
        REQUIRE(over(rect));
        send(sub, QEvent::MouseButtonPress, sub.mapToGlobal(rect.center()), Qt::LeftButton,
             Qt::LeftButton);
        const QColor colour = fill(rect);
        const QPoint away = sub.mapToGlobal(on_picture(sub));
        send(sub, QEvent::MouseMove, away, Qt::NoButton, Qt::LeftButton);
        send(sub, QEvent::MouseButtonRelease, away, Qt::LeftButton, Qt::NoButton);
        Fixture::settle();
        return colour;
    };
    REQUIRE(over(restore));
    const QColor restore_over = fill(restore);
    REQUIRE(over(button));
    const QColor button_over = fill(button);
    // The other button is at rest again.
    CHECK(fill(restore) == rest);
    const QColor restore_pressed = pressed(restore);
    const QColor button_pressed = pressed(button);
    INFO("rest " << rest.name().toStdString() << ", under the pointer "
                 << restore_over.name().toStdString() << " and " << button_over.name().toStdString()
                 << ", pressed " << restore_pressed.name().toStdString() << " and "
                 << button_pressed.name().toStdString());
    CHECK(button_over == restore_over);
    CHECK(button_pressed == restore_pressed);
    CHECK(button_pressed != button_over);
    // Released away from it: nothing happened.
    CHECK(sub.isMinimized());
    CHECK(fixture.minimised().face_shown(sub));
}

TEST_CASE("minimised windows: the buttons of a minimised window that is not the active one",
          "[app][minimised]") {
    Fixture fixture("inactive");
    ImageWindow& window = fixture.open(sky(300, 200), "first.fits");
    ImageWindow* copy = fixture.window.duplicate_image(&window);
    REQUIRE(copy != nullptr);
    Fixture::settle();
    QMdiSubWindow& first = sub_of(window);
    QMdiSubWindow& second = sub_of(*copy);
    const QRect first_frame = first.geometry();
    const auto click = [](QMdiSubWindow& sub, QStyle::SubControl part) {
        const QPoint button = bar_part(sub, part).center();
        QTest::mouseMove(&sub, button);
        QTest::mouseClick(&sub, Qt::LeftButton, Qt::NoModifier, button);
        Fixture::settle();
    };
    // Both minimised, the second last: it is the active one, and they lie apart.
    minimise(window);
    minimise(*copy);
    REQUIRE(fixture.window.workspace().activeSubWindow() == &second);
    CHECK_FALSE(first.geometry().intersects(second.geometry()));

    // One click on the restore button of the other restores it.
    click(first, QStyle::SC_TitleBarNormalButton);
    CHECK_FALSE(first.isMinimized());
    CHECK(first.geometry() == first_frame);
    CHECK(window.isVisible());
    CHECK(second.isMinimized());
    // And of the one that was left, now not the active one.
    REQUIRE(fixture.window.workspace().activeSubWindow() == &first);
    click(second, QStyle::SC_TitleBarNormalButton);
    CHECK_FALSE(second.isMinimized());

    // The maximise button likewise.
    minimise(window);
    minimise(*copy);
    click(first, QStyle::SC_TitleBarMaxButton);
    CHECK(first.isMaximized());
    first.showNormal();
    Fixture::settle();

    // And the close button: one click closes the window.
    minimise(window);
    REQUIRE(second.isMinimized());
    REQUIRE(fixture.window.workspace().activeSubWindow() != &second);
    const QPointer<QMdiSubWindow> closing(&second);
    click(second, QStyle::SC_TitleBarCloseButton);
    CHECK(wait_until([&] { return fixture.window.image_windows().size() == 1; }));
    CHECK((closing == nullptr || !closing->isVisible()));

    // Pressed on a button and released elsewhere, nothing happens.
    ImageWindow* another = fixture.window.duplicate_image(&window);
    REQUIRE(another != nullptr);
    Fixture::settle();
    QMdiSubWindow& third = sub_of(*another);
    minimise(*another);
    minimise(window);
    const QPoint button = bar_part(third, QStyle::SC_TitleBarNormalButton).center();
    QTest::mousePress(&third, Qt::LeftButton, Qt::NoModifier, button);
    QTest::mouseRelease(&third, Qt::LeftButton, Qt::NoModifier,
                        bar_part(third, QStyle::SC_TitleBarLabel).center());
    Fixture::settle();
    CHECK(third.isMinimized());
}

TEST_CASE("minimised windows: in front of every other window, in their own order",
          "[app][minimised]") {
    Fixture fixture("front");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(400, 300), "third.fits");
    QMdiArea& workspace = fixture.window.workspace();
    QMdiSubWindow& one = sub_of(first);
    QMdiSubWindow& two = sub_of(second);
    QMdiSubWindow& big = sub_of(third);
    minimise(first);
    minimise(second);
    // Both minimised windows over the third window, the second partly over the first.
    fixture.minimised().move_to(one, big.pos() + QPoint(20, 40));
    fixture.minimised().move_to(two, big.pos() + QPoint(60, 50));
    Fixture::settle();
    REQUIRE(one.geometry().intersects(big.geometry()));
    REQUIRE(two.geometry().intersects(one.geometry()));

    const auto index = [&](const QMdiSubWindow& sub) {
        return workspace.subWindowList(QMdiArea::StackingOrder).indexOf(&sub);
    };
    // Whether a click on the middle of the bar of the window reaches it.
    const auto reached = [&](QMdiSubWindow& sub) {
        const QPoint point = sub.mapTo(&fixture.window, QPoint(sub.width() / 3, 8));
        const QWidget* at = fixture.window.childAt(point);
        return at == &sub || (at != nullptr && sub.isAncestorOf(at));
    };
    // The minimised windows in front of every other one, the first behind the second.
    const auto in_front = [&] {
        for (QMdiSubWindow* sub : workspace.subWindowList()) {
            if (!sub->isMinimized() && (index(*sub) > index(one) || index(*sub) > index(two))) {
                return false;
            }
        }
        return index(one) < index(two) && reached(one) && reached(two);
    };
    CHECK(in_front());

    // Another window made active, and brought to the front.
    fixture.window.activate(&third);
    Fixture::settle();
    REQUIRE(workspace.activeSubWindow() == &big);
    CHECK(in_front());
    big.raise();
    Fixture::settle();
    CHECK(in_front());
    // A newly opened image window, and a newly opened process window.
    ImageWindow& fourth = fixture.open(sky(200, 200), "fourth.fits");
    REQUIRE(workspace.activeSubWindow() == fourth.sub_window());
    CHECK(in_front());
    fixture.window.open_process_window(starbench::app::test::process("crop"));
    Fixture::settle();
    CHECK(in_front());
    // A window maximised.
    big.showMaximized();
    Fixture::settle();
    CHECK(in_front());
    big.showNormal();
    Fixture::settle();
    CHECK(in_front());

    // The first made active comes in front of the second, and stays there when another window
    // becomes the active one.
    workspace.setActiveSubWindow(&one);
    Fixture::settle();
    REQUIRE(one.isMinimized());
    CHECK(index(one) > index(two));
    CHECK(reached(one));
    fixture.window.activate(&third);
    Fixture::settle();
    CHECK(index(one) > index(two));
    CHECK(index(one) > index(big));

    // Restored, the second is the active window, in front of the windows that are not
    // minimised and behind the first.
    two.showNormal();
    Fixture::settle();
    REQUIRE_FALSE(two.isMinimized());
    CHECK(workspace.activeSubWindow() == &two);
    for (QMdiSubWindow* sub : workspace.subWindowList()) {
        if (sub != &two && !sub->isMinimized()) {
            CHECK(index(*sub) < index(two));
        }
    }
    CHECK(index(one) > index(two));
    CHECK(reached(one));
}

TEST_CASE("minimised windows: the layer of the process icons stays below minimised windows",
          "[app][minimised]") {
    Fixture fixture("below");
    ImageWindow& window = fixture.open(sky(300, 200), "first.fits");
    ImageWindow* copy = fixture.window.duplicate_image(&window);
    REQUIRE(copy != nullptr);
    Fixture::settle();
    QMdiSubWindow& first = sub_of(window);
    QMdiSubWindow& second = sub_of(*copy);
    // Whether a click on the bar of the window reaches the window.
    const auto reached = [&](QMdiSubWindow& sub) {
        const QPoint point = sub.mapTo(&fixture.window, QPoint(sub.width() / 2, 8));
        const QWidget* at = fixture.window.childAt(point);
        return at == &sub || (at != nullptr && sub.isAncestorOf(at));
    };
    minimise(window);
    CHECK(reached(first));
    // The workspace lowers the first when the second is minimised; nothing lies over it.
    minimise(*copy);
    CHECK(reached(first));
    CHECK(reached(second));
    second.showNormal();
    Fixture::settle();
    CHECK(reached(first));
    minimise(*copy);
    first.showNormal();
    Fixture::settle();
    minimise(window);
    CHECK(reached(first));
    CHECK(reached(second));
}

namespace {

using Selection = std::vector<QMdiSubWindow*>;

void send_key(QWidget& widget, int key) {
    QKeyEvent override(QEvent::ShortcutOverride, key, Qt::NoModifier);
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
    Fixture::settle();
}

/// The entry of the window's menu with the name, as the menu shows it when it opens.
QAction& menu_entry(QMdiSubWindow& sub, const char* name) {
    QMenu* menu = sub.systemMenu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
    REQUIRE(action != nullptr);
    return *action;
}

/// The names of the entries of the window's menu that show, in their order, separators as "|".
QStringList shown_entries(QMdiSubWindow& sub) {
    QMenu* menu = sub.systemMenu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QStringList names;
    for (const QAction* action : menu->actions()) {
        if (action->isVisible()) {
            names << (action->isSeparator() ? QStringLiteral("|") : action->objectName());
        }
    }
    return names;
}

/// A mouse event of the left button at a point of the layer of the process icons.
void on_layer(QWidget& layer, QEvent::Type type, QPoint point,
              Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const Qt::MouseButton button =
        type == QEvent::MouseMove ? Qt::NoButton : Qt::MouseButton::LeftButton;
    const Qt::MouseButtons buttons =
        type == QEvent::MouseButtonRelease ? Qt::MouseButtons() : Qt::MouseButtons(Qt::LeftButton);
    QMouseEvent event(type, QPointF(point), layer.mapToGlobal(QPointF(point)), button, buttons,
                      modifiers);
    QApplication::sendEvent(&layer, &event);
}

/// A rubber band on the layer from one point to another.
void band(QWidget& layer, QPoint from, QPoint to,
          Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    on_layer(layer, QEvent::MouseButtonPress, from, modifiers);
    on_layer(layer, QEvent::MouseMove, (from + to) / 2, modifiers);
    on_layer(layer, QEvent::MouseMove, to, modifiers);
    on_layer(layer, QEvent::MouseButtonRelease, to, modifiers);
    Fixture::settle();
}

/// While it exists, answers every question about unsaved changes with the button, and counts
/// them.
class DiscardAnswerer {
  public:
    explicit DiscardAnswerer(QMessageBox::StandardButton answer) {
        timer_.setInterval(10);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this, answer] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box == nullptr || box->button(answer) == nullptr) {
                return;
            }
            texts_ << box->text();
            box->button(answer)->click();
        });
        timer_.start();
    }

    [[nodiscard]] const QStringList& texts() const noexcept { return texts_; }

  private:
    QTimer timer_;
    QStringList texts_;
};

/// Makes a step on the image, which then has unsaved changes.
void change(ImageWindow& window) {
    QObject owner;
    starbench::ParameterSet midtone =
        starbench::app::test::process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.2);
    REQUIRE(window.session().apply(&owner, starbench::app::test::process("midtone_stretch"),
                                   midtone, starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !window.session().busy(); }));
    Fixture::settle();
    REQUIRE(window.session().modified());
}

} // namespace

TEST_CASE("minimised windows: a click selects, Ctrl and Shift add, and the selection ends",
          "[app][minimised][minimised_selection]") {
    Fixture fixture("select");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(200, 200), "third.fits");
    QMdiSubWindow& a = sub_of(first);
    QMdiSubWindow& b = sub_of(second);
    QMdiSubWindow& c = sub_of(third);
    MinimisedWindows& minimised = fixture.minimised();
    const QSignalSpy several(&minimised, &MinimisedWindows::several_selected);

    // A window that is not minimised is never selected.
    minimised.set_selection({&a});
    CHECK(minimised.selection().empty());
    minimise(first);
    minimise(second);
    minimise(third);
    CHECK(minimised.selection().empty());

    // A click selects the window alone.
    click(a, on_label(a));
    CHECK(minimised.selection() == Selection{&a});
    CHECK(MinimisedWindows::selected_state(&a));
    CHECK_FALSE(MinimisedWindows::selected_state(&b));
    click(b, on_picture(b));
    CHECK(minimised.selection() == Selection{&b});
    CHECK_FALSE(MinimisedWindows::selected_state(&a));
    // Ctrl adds; the status line says what several can do, once.
    click(a, on_label(a), Qt::ControlModifier);
    CHECK(minimised.selection() == Selection{&b, &a});
    CHECK(several.count() == 1);
    CHECK(fixture.window.status_line().text().contains(QStringLiteral("2 minimised windows")));
    // Shift adds.
    click(c, on_label(c), Qt::ShiftModifier);
    CHECK(minimised.selection() == Selection{&b, &a, &c});
    CHECK(several.count() == 1);
    // Ctrl takes away.
    click(a, on_label(a), Qt::ControlModifier);
    CHECK(minimised.selection() == Selection{&b, &c});
    CHECK_FALSE(MinimisedWindows::selected_state(&a));
    // A press on one of several selected windows keeps them all; released without a drag, it
    // selects it alone.
    const QPoint at = b.mapToGlobal(on_label(b));
    send(b, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    CHECK(minimised.selection() == Selection{&b, &c});
    send(b, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK(minimised.selection() == Selection{&b});
    // A click on a button of its bar selects nothing.
    send(a, QEvent::MouseButtonPress, a.mapToGlobal(face_button(a).center()), Qt::LeftButton,
         Qt::LeftButton);
    send(a, QEvent::MouseButtonRelease, a.mapToGlobal(on_picture(a)), Qt::LeftButton, Qt::NoButton);
    Fixture::settle();
    CHECK(minimised.selection() == Selection{&b});

    // Select All Minimised Windows, in the menu of a minimised window.
    QAction& all = menu_entry(a, "select_all_minimised");
    CHECK(all.isVisible());
    all.trigger();
    CHECK(minimised.selection().size() == 3);
    CHECK(several.count() == 2);
    // Escape on a selected active window clears the selection.
    fixture.window.workspace().setActiveSubWindow(&c);
    Fixture::settle();
    REQUIRE(minimised.selection().size() == 3);
    send_key(c, Qt::Key_Escape);
    CHECK(minimised.selection().empty());

    // Restored, a window leaves the selection; minimised again, it is not selected.
    minimised.select_all();
    b.showNormal();
    Fixture::settle();
    CHECK(minimised.selection() == Selection{&a, &c});
    CHECK_FALSE(MinimisedWindows::selected_state(&b));
    CHECK_FALSE(menu_entry(b, "select_all_minimised").isVisible());
    minimise(second);
    CHECK(minimised.selection() == Selection{&a, &c});
    // Closed, it leaves too.
    const QSignalSpy changed(&minimised, &MinimisedWindows::selection_changed);
    c.close();
    Fixture::settle();
    CHECK(minimised.selection() == Selection{&a});
    CHECK(changed.count() >= 1);
    // A double click restores the window double-clicked only.
    minimised.select_all();
    REQUIRE(minimised.selection().size() == 2);
    send(b, QEvent::MouseButtonDblClick, b.mapToGlobal(on_label(b)), Qt::LeftButton,
         Qt::LeftButton);
    Fixture::settle();
    CHECK_FALSE(b.isMinimized());
    CHECK(a.isMinimized());
    CHECK(minimised.selection() == Selection{&a});
}

TEST_CASE("minimised windows: dragging one of the selected windows drags them all",
          "[app][minimised][minimised_selection]") {
    Fixture fixture("drag_selected");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(200, 200), "third.fits");
    QMdiSubWindow& a = sub_of(first);
    QMdiSubWindow& b = sub_of(second);
    QMdiSubWindow& c = sub_of(third);
    MinimisedWindows& minimised = fixture.minimised();
    minimise(first);
    minimise(second);
    minimise(third);
    const QSize area = fixture.area();
    minimised.move_to(a, QPoint(100, 50));
    minimised.move_to(b, QPoint(400, 50));
    minimised.move_to(c, QPoint(700, 300));
    Fixture::settle();
    minimised.set_selection({&a, &b});

    // Both move by the same distance; the window not selected stays.
    drag(a, on_label(a), QPoint(60, 30));
    CHECK(a.pos() == QPoint(160, 80));
    CHECK(b.pos() == QPoint(460, 80));
    CHECK(c.pos() == QPoint(700, 300));
    CHECK(minimised.place(b) == QPoint(460, 80));
    CHECK(minimised.selection() == Selection{&a, &b});
    // By the picture of the other one too.
    drag(b, on_picture(b), QPoint(-20, 40));
    CHECK(a.pos() == QPoint(140, 120));
    CHECK(b.pos() == QPoint(440, 120));
    // As far as the dragged one can go; the others follow it.
    drag(a, on_label(a), QPoint(-400, 0));
    CHECK(a.pos() == QPoint(0, 120));
    CHECK(b.pos() == QPoint(300, 120));
    // Each is kept inside the visible workspace.
    drag(a, on_label(a), QPoint(area.width(), 0));
    CHECK(a.geometry().right() <= area.width() - 1);
    CHECK(b.geometry().right() == area.width() - 1);
    CHECK(c.pos() == QPoint(700, 300));
    // A window that is not selected moves alone.
    const QPoint a_at = a.pos();
    const QPoint b_at = b.pos();
    minimised.move_to(c, QPoint(500, 300));
    Fixture::settle();
    drag(c, on_label(c), QPoint(-200, 0));
    CHECK(c.pos() == QPoint(300, 300));
    CHECK(a.pos() == a_at);
    CHECK(b.pos() == b_at);
    CHECK(minimised.selection() == Selection{&c});
}

TEST_CASE("minimised windows: the rubber band of the process icons selects them too",
          "[app][minimised][minimised_selection][process_icons]") {
    Fixture fixture("band");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    QMdiSubWindow& a = sub_of(first);
    QMdiSubWindow& b = sub_of(second);
    MinimisedWindows& minimised = fixture.minimised();
    starbench::app::ProcessIconWorkspace& workspace = fixture.window.process_icons();
    starbench::app::ProcessIcons& icons = workspace.icons();
    starbench::app::ProcessIconLayer& layer = workspace.layer();
    const starbench::Process& crop = starbench::app::test::process("crop");
    const auto icon = icons.add(starbench::app::ProcessIcon{&crop, crop.default_parameters(),
                                                            QStringLiteral("A"), QPoint(20, 20)});
    minimise(first);
    minimise(second);
    minimised.move_to(a, QPoint(300, 100));
    minimised.move_to(b, QPoint(700, 100));
    Fixture::settle();
    QWidget* viewport = fixture.window.workspace().viewport();
    using Ids = std::vector<starbench::app::ProcessIcons::Id>;

    SECTION("the icons behind the windows") {
        REQUIRE_FALSE(layer.in_front());
        // The empty background is the layer's.
        CHECK(viewport->childAt(QPoint(5, 5)) == &layer);
        CHECK(viewport->childAt(a.geometry().center()) != &layer);
        band(layer, QPoint(5, 5), QPoint(400, 150));
        CHECK(minimised.selection() == Selection{&a});
        CHECK(icons.selection() == Ids{icon});
        // Ctrl adds what another band touches.
        band(layer, QPoint(650, 5), QPoint(750, 150), Qt::ControlModifier);
        CHECK(minimised.selection() == Selection{&a, &b});
        CHECK(icons.selection() == Ids{icon});
        // A band without Ctrl starts afresh.
        band(layer, QPoint(650, 5), QPoint(750, 150));
        CHECK(minimised.selection() == Selection{&b});
        CHECK(icons.selection().empty());
        // A click on the empty background clears both.
        band(layer, QPoint(5, 5), QPoint(400, 150));
        REQUIRE(minimised.selection().size() == 1);
        on_layer(layer, QEvent::MouseButtonPress, QPoint(300, 400));
        on_layer(layer, QEvent::MouseButtonRelease, QPoint(300, 400));
        CHECK(minimised.selection().empty());
        CHECK(icons.selection().empty());
        // And so does Escape.
        band(layer, QPoint(5, 5), QPoint(900, 150));
        REQUIRE(minimised.selection().size() == 2);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&layer, &escape);
        CHECK(minimised.selection().empty());
        CHECK(icons.selection().empty());
    }

    SECTION("the icons in front of the windows") {
        layer.set_in_front(true);
        // The layer takes the presses over the windows too.
        CHECK(viewport->childAt(a.geometry().center()) == &layer);
        band(layer, a.geometry().center(), QPoint(5, 5));
        CHECK(minimised.selection() == Selection{&a});
        CHECK(icons.selection() == Ids{icon});
        CHECK(layer.in_front());
        band(layer, b.geometry().center(), b.geometry().center() + QPoint(10, 10),
             Qt::ControlModifier);
        CHECK(minimised.selection() == Selection{&a, &b});
        // A click on an empty place puts the layer back and clears the selection.
        on_layer(layer, QEvent::MouseButtonPress, QPoint(300, 400));
        on_layer(layer, QEvent::MouseButtonRelease, QPoint(300, 400));
        CHECK_FALSE(layer.in_front());
        CHECK(minimised.selection().empty());
        CHECK(icons.selection().empty());
    }
}

TEST_CASE("minimised windows: the menu restores the selected windows and shows their pictures",
          "[app][minimised][minimised_selection]") {
    Fixture fixture("restore_selected");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(200, 200), "third.fits");
    QMdiSubWindow& a = sub_of(first);
    QMdiSubWindow& b = sub_of(second);
    QMdiSubWindow& c = sub_of(third);
    MinimisedWindows& minimised = fixture.minimised();
    starbench::app::ProcessWindow* process =
        fixture.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    QMdiSubWindow* tool = fixture.window.minimise_process_window(process);
    REQUIRE(tool != nullptr);
    minimise(first);
    minimise(second);
    minimise(third);
    Fixture::settle();

    // With one selected, the menu is the window's own.
    minimised.set_selection({&a});
    const QStringList own = shown_entries(a);
    CHECK_FALSE(own.contains(QStringLiteral("restore_selected_minimised")));
    CHECK(own.contains(QStringLiteral("select_all_minimised")));
    // With several, the entries for them come first, then the window's own.
    minimised.set_selection({&a, &b, tool});
    QStringList entries = shown_entries(a);
    REQUIRE(entries.size() > 4);
    CHECK(entries.mid(0, 4) == QStringList{QStringLiteral("restore_selected_minimised"),
                                           QStringLiteral("close_selected_minimised"),
                                           QStringLiteral("hide_selected_pictures"),
                                           QStringLiteral("|")});
    CHECK(entries.mid(4) == own);
    // Not on a window that is not selected.
    CHECK_FALSE(shown_entries(c).contains(QStringLiteral("restore_selected_minimised")));

    // Hide Pictures and Show Pictures act on those with pictures.
    menu_entry(a, "hide_selected_pictures").trigger();
    Fixture::settle();
    CHECK_FALSE(minimised.face_shown(a));
    CHECK_FALSE(minimised.face_shown(b));
    CHECK(minimised.face_shown(c));
    entries = shown_entries(b);
    CHECK(entries.contains(QStringLiteral("show_selected_pictures")));
    CHECK_FALSE(entries.contains(QStringLiteral("hide_selected_pictures")));
    menu_entry(b, "show_selected_pictures").trigger();
    Fixture::settle();
    CHECK(minimised.face_shown(a));
    CHECK(minimised.face_shown(b));

    // Restore Selected from the menu of b: all three come back, b the active one; c stays.
    menu_entry(b, "restore_selected_minimised").trigger();
    Fixture::settle();
    CHECK_FALSE(a.isMinimized());
    CHECK_FALSE(b.isMinimized());
    CHECK(c.isMinimized());
    CHECK(fixture.window.workspace().activeSubWindow() == &b);
    // The process window floats again.
    REQUIRE(wait_until([&] { return fixture.window.sub_window_of(process) == nullptr; }));
    CHECK(process->isVisible());
    CHECK(minimised.selection().empty());

    // Enter on the active selected window restores the selected ones.
    minimise(first);
    minimise(second);
    minimised.set_selection({&a, &c});
    fixture.window.workspace().setActiveSubWindow(&c);
    Fixture::settle();
    REQUIRE(fixture.window.workspace().activeSubWindow() == &c);
    send_key(c, Qt::Key_Return);
    CHECK_FALSE(a.isMinimized());
    CHECK_FALSE(c.isMinimized());
    CHECK(b.isMinimized());
    CHECK(fixture.window.workspace().activeSubWindow() == &c);
}

TEST_CASE("minimised windows: Close Selected and Delete ask once about unsaved changes",
          "[app][minimised][minimised_selection]") {
    Fixture fixture("close_selected");
    fixture.window.set_confirm_discard(true);
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    ImageWindow& third = fixture.open(sky(200, 200), "third.fits");
    const QPointer<QMdiSubWindow> a(&sub_of(first));
    const QPointer<QMdiSubWindow> b(&sub_of(second));
    const QPointer<QMdiSubWindow> c(&sub_of(third));
    MinimisedWindows& minimised = fixture.minimised();
    change(first);
    change(second);
    minimise(first);
    minimise(second);
    minimise(third);

    SECTION("declined: none closes") {
        DiscardAnswerer answerer(QMessageBox::Cancel);
        minimised.set_selection({a, b, c});
        menu_entry(*a, "close_selected_minimised").trigger();
        Fixture::settle();
        CHECK(answerer.texts().size() == 1);
        REQUIRE(answerer.texts().size() == 1);
        CHECK(answerer.texts().front().contains(first.session().name()));
        CHECK(answerer.texts().front().contains(second.session().name()));
        CHECK(a != nullptr);
        CHECK(b != nullptr);
        CHECK(c != nullptr);
        CHECK(minimised.selection().size() == 3);
        CHECK(fixture.window.confirms_discard());
    }

    SECTION("accepted: all close after one question") {
        DiscardAnswerer answerer(QMessageBox::Discard);
        minimised.set_selection({a, b, c});
        menu_entry(*b, "close_selected_minimised").trigger();
        REQUIRE(wait_until([&] { return a == nullptr && b == nullptr && c == nullptr; }));
        CHECK(answerer.texts().size() == 1);
        CHECK(fixture.window.image_windows().empty());
        CHECK(minimised.selection().empty());
        // The question stays on for the next close.
        CHECK(fixture.window.confirms_discard());
    }

    SECTION("Delete on the active window, without unsaved changes among them") {
        DiscardAnswerer answerer(QMessageBox::Cancel);
        // The third image has no changes: no question comes.
        click(*c, on_label(*c));
        REQUIRE(minimised.selection() == Selection{c});
        send_key(*c, Qt::Key_Delete);
        REQUIRE(wait_until([&] { return c == nullptr; }));
        CHECK(answerer.texts().isEmpty());
        CHECK(a != nullptr);
        CHECK(b != nullptr);
        // With changes: one question, declined, nothing closes.
        click(*a, on_label(*a));
        click(*b, on_label(*b), Qt::ControlModifier);
        REQUIRE(minimised.selection() == Selection{a, b});
        send_key(*b, Qt::Key_Delete);
        Fixture::settle();
        CHECK(answerer.texts().size() == 1);
        CHECK(a != nullptr);
        CHECK(b != nullptr);
    }
}

TEST_CASE("minimised windows: a selected window is drawn as a selected row framed in the accent",
          "[app][minimised][minimised_selection]") {
    Fixture fixture("selected_look");
    ImageWindow& first = fixture.open(sky(300, 200), "first.fits");
    ImageWindow& second = fixture.open(sky(240, 200), "second.fits");
    QMdiSubWindow& a = sub_of(first);
    QMdiSubWindow& b = sub_of(second);
    MinimisedWindows& minimised = fixture.minimised();
    minimise(first);
    minimise(second);
    // A point of the bar between its title and its buttons, where only its fill is, and one of
    // the frame beside the bar.
    const auto look = [](QMdiSubWindow& sub) {
        const QImage image = sub.grab().toImage();
        const int y = bar_height(sub) / 2 + 2;
        return std::pair{image.pixelColor(face_button(sub).left() - 3, y), image.pixelColor(0, y)};
    };
    fixture.window.workspace().setActiveSubWindow(&a);
    Fixture::settle();
    const auto [active_fill, active_frame] = look(a);
    const auto [rest_fill, rest_frame] = look(b);
    CHECK(rest_fill == starbench::app::title_bar_colour());
    CHECK(active_fill == starbench::app::title_bar_colour());

    minimised.set_selection({&a, &b});
    Fixture::settle();
    CHECK(MinimisedWindows::selected_state(&a));
    CHECK(MinimisedWindows::selected_state(&b));
    CHECK_FALSE(MinimisedWindows::selected_state(&fixture.window));
    const auto [selected_fill, selected_frame] = look(b);
    CHECK(selected_fill == starbench::app::selection_colour(starbench::app::title_bar_colour()));
    CHECK(selected_frame == starbench::app::accent_colour());
    CHECK(selected_fill != active_fill);
    CHECK(selected_frame != active_frame);
    CHECK(look(a).first == selected_fill);
    // Restored, it is drawn as any window.
    b.showNormal();
    Fixture::settle();
    CHECK_FALSE(MinimisedWindows::selected_state(&b));
}
