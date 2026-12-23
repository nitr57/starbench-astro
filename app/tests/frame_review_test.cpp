// SPDX-License-Identifier: GPL-3.0-or-later

// Frame Review with small synthetic frames in a folder of the test: reduced copies by area means
// and of mosaics in grey and in colour; the bound of the cache, the reads ahead and a file
// changed on disk; going through the frames by keys, the wheel and play (play stepped by hand,
// waiting for a frame not read yet); one zoom and position for every frame, also of differing
// sizes, and the full frame read for a view beyond the copy; both stretches and linked channels
// in the pixels shown; frames that cannot be read; numbers, sorting and rejecting beyond a value;
// stopping reads and measurements, and closing the window while they run; the marks taken by
// every list of frames with Undo Review; kept frames added to a window of frames and the File
// Browser's Review...; the move of rejected files into a subfolder with each refusal and the
// move back; the entry among the processes (found as blink too) that opens the review empty; its
// own list filled by Add Files..., Add Folder... and drops and emptied by Remove Selected and
// Clear, nothing on the disk touched; and the rule between a window's list and its own.

#include "app_test_support.h"
#include "calibration_window.h"
#include "command_icons.h"
#include "debayer_window.h"
#include "drizzle_window.h"
#include "file_browser_window.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "frame_review_cache.h"
#include "frame_review_frames.h"
#include "frame_review_link.h"
#include "frame_review_view.h"
#include "frame_review_window.h"
#include "integration_window.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "main_window.h"
#include "pipeline_window.h"
#include "preprocessing_frames.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "star_alignment_window.h"
#include "star_image_support.h"
#include "steady_text.h"
#include "tool_panel.h"

#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/registration_record.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSignalSpy>
#include <QThreadPool>
#include <QTreeView>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

using starbench::Image;
using starbench::app::FrameReviewButtons;
using starbench::app::FrameReviewRequest;
using starbench::app::FrameReviews;
using starbench::app::FrameReviewView;
using starbench::app::FrameReviewWindow;
using starbench::app::Log;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
namespace review = starbench::app::review;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// A frame of a level with a little noise; channels of their own levels where levels has more.
Image level_frame(std::size_t width, std::size_t height, std::vector<float> levels,
                  unsigned seed = 1) {
    Image image(width, height, levels.size());
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.0F, 0.002F);
    for (std::size_t c = 0; c < levels.size(); ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = levels[c] + noise(random);
            }
        }
    }
    return image;
}

/// A colour mosaic RGGB: red sites at red, green at green, blue at blue (with a little noise).
Image mosaic_frame(std::size_t width, std::size_t height, float red, float green, float blue) {
    Image image(width, height, 1);
    std::mt19937 random(5);
    std::normal_distribution<float> noise(0.0F, 0.001F);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const bool even_x = x % 2 == 0;
            const bool even_y = y % 2 == 0;
            const float level = even_y ? (even_x ? red : green) : (even_x ? green : blue);
            image.at(x, y, 0) = level + noise(random);
        }
    }
    image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    return image;
}

QString save(const Image& image, const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    starbench::save_image(image, path);
    return text_of(path);
}

/// Frames of a level in folder: frame_0.fits, frame_1.fits ...
QStringList write_frames(const std::filesystem::path& folder, int count, std::size_t width = 64,
                         std::size_t height = 48) {
    QStringList paths;
    for (int k = 0; k < count; ++k) {
        Image image = level_frame(width, height, {0.1F + 0.01F * static_cast<float>(k)},
                                  static_cast<unsigned>(k + 1));
        image.metadata().keywords.push_back({"EXPTIME", 120.0, "[s]"});
        image.metadata().keywords.push_back({"FILTER", std::string(k % 2 == 0 ? "L" : "Ha"), ""});
        image.metadata().keywords.push_back(
            {"DATE-OBS", "2026-09-14T21:" + std::to_string(10 + 2 * (count - k)) + ":00", ""});
        paths << save(image, folder / ("frame_" + std::to_string(k) + ".fits"));
    }
    return paths;
}

/// The number at the end of a path's stem: 3 for ".../frame_3.fits".
int number_of(const QString& path) {
    const QString stem = QFileInfo(path).completeBaseName();
    return stem.mid(stem.lastIndexOf(QLatin1Char('_')) + 1).toInt();
}

/// Readers that make frames of paths without files: a frame of 40 x 30 pixels of a level by its
/// number; frames of the numbers in blocked wait until released (or stopped).
struct FakeReaders {
    std::shared_ptr<std::atomic<bool>> released = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<int>> waiting = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::atomic<int>> stopped = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::atomic<int>> reads = std::make_shared<std::atomic<int>>(0);
    std::vector<int> blocked;
    std::vector<int> failing;

    void install(review::FrameCache& cache) const {
        cache.set_readers(
            [*this](const QString& path, std::size_t longest, review::MosaicLook look,
                    const std::atomic<bool>& stop) {
                ++*reads;
                const int number = number_of(path);
                if (std::find(failing.begin(), failing.end(), number) != failing.end()) {
                    throw starbench::ImageIoError(path.toStdString(), "The file is no image.");
                }
                if (std::find(blocked.begin(), blocked.end(), number) != blocked.end()) {
                    ++*waiting;
                    while (!released->load()) {
                        if (stop.load()) {
                            ++*stopped;
                            --*waiting;
                            throw starbench::ProcessCancelled();
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                    --*waiting;
                }
                const Image image =
                    level_frame(40, 30, {0.1F + 0.01F * static_cast<float>(number)});
                return review::reduce_image(image, longest, look);
            },
            [](const QString&, review::MosaicLook, const std::atomic<bool>&) {
                return std::make_shared<const Image>(level_frame(40, 30, {0.1F}));
            },
            [](const QString&) { return std::pair<std::int64_t, std::int64_t>{0, 0}; });
    }
};

QStringList fake_paths(int count) {
    QStringList paths;
    for (int k = 0; k < count; ++k) {
        paths << QStringLiteral("/review/frame_%1.fits").arg(k);
    }
    return paths;
}

bool ready(const FrameReviewWindow& window, int index) {
    return window.cache().state(index) == review::FrameCache::State::ready;
}

void press(QWidget* widget, int key, bool release = true) {
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &down);
    if (release) {
        QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(widget, &up);
    }
}

void lift(QWidget* widget, int key) {
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &up);
}

void turn_wheel(QWidget* widget, int notches) {
    const QPointF place(10.0, 10.0);
    QWheelEvent wheel(place, widget->mapToGlobal(place), QPoint(), QPoint(0, 120 * notches),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(widget, &wheel);
}

/// The mean of red, green and blue of the middle of the picture shown.
struct Colour {
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    [[nodiscard]] double grey() const { return (red + green + blue) / 3.0; }
};

Colour middle_colour(FrameReviewView& view) {
    const QImage& image = view.rendered();
    REQUIRE_FALSE(image.isNull());
    Colour sum;
    int n = 0;
    for (int y = image.height() * 2 / 5; y < image.height() * 3 / 5; ++y) {
        for (int x = image.width() * 2 / 5; x < image.width() * 3 / 5; ++x) {
            const QRgb pixel = image.pixel(x, y);
            sum.red += qRed(pixel);
            sum.green += qGreen(pixel);
            sum.blue += qBlue(pixel);
            ++n;
        }
    }
    return {sum.red / n, sum.green / n, sum.blue / n};
}

/// Opens a review on what a list asks for, while it lives, by the rule the main window applies.
struct ReviewOpener {
    explicit ReviewOpener(FrameReviewWindow& window) {
        FrameReviews::instance().set_handler(
            [&window](const FrameReviewRequest& request) { window.request(request); });
    }
    ~ReviewOpener() { FrameReviews::instance().set_handler({}); }
    ReviewOpener(const ReviewOpener&) = delete;
    ReviewOpener& operator=(const ReviewOpener&) = delete;
    ReviewOpener(ReviewOpener&&) = delete;
    ReviewOpener& operator=(ReviewOpener&&) = delete;
};

void fresh_session() {
    review::forget_marks();
    review::forget_numbers();
}

} // namespace

TEST_CASE("Frame Review reduces frames by area means, mosaics in grey and in colour",
          "[frame_review]") {
    TestSettings settings(QStringLiteral("frame_review_reduce"));
    CHECK(review::reduction_step(6000, 4000, 2048, false) == 3);
    CHECK(review::reduction_step(6000, 4000, 2048, true) == 4);
    CHECK(review::reduction_step(1000, 800, 2048, false) == 1);
    // A mosaic is always shown in whole cells.
    CHECK(review::reduction_step(1000, 800, 2048, true) == 2);

    // Blocks of 4 x 4 of a ramp: each pixel of the copy the mean of its block.
    Image ramp(64, 40, 1);
    for (std::size_t y = 0; y < 40; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            ramp.at(x, y, 0) = static_cast<float>(x) * 0.01F + static_cast<float>(y) * 0.001F;
        }
    }
    const QString ramp_path = save(ramp, settings.directory / "ramp.fits");
    const std::atomic<bool> go{false};
    const review::Reduced copy = review::read_reduced(ramp_path, 16, review::MosaicLook::grey, go);
    REQUIRE(copy.step == 4);
    CHECK(copy.width == 64);
    CHECK(copy.height == 40);
    CHECK(copy.image->width() == 16);
    CHECK(copy.image->height() == 10);
    CHECK_FALSE(copy.mosaic);
    CHECK(copy.size == QFileInfo(ramp_path).size());
    // Block (2, 1): x 8..11, y 4..7: mean x 9.5, mean y 5.5.
    CHECK(std::abs(copy.image->at(2, 1, 0) - (9.5F * 0.01F + 5.5F * 0.001F)) < 1e-5F);
    const review::Reduced same = review::reduce_image(ramp, 16, review::MosaicLook::grey);
    CHECK(std::abs(same.image->at(5, 7, 0) - copy.image->at(5, 7, 0)) < 1e-6F);

    // A mosaic: grey is the mean of the cells, colour the means of its sites.
    const QString mosaic_path =
        save(mosaic_frame(64, 40, 0.8F, 0.4F, 0.1F), settings.directory / "mosaic.fits");
    const review::Reduced grey =
        review::read_reduced(mosaic_path, 16, review::MosaicLook::grey, go);
    CHECK(grey.mosaic);
    CHECK(grey.step == 4);
    CHECK(grey.image->channels() == 1);
    CHECK(std::abs(grey.image->at(3, 3, 0) - 0.425F) < 2e-3F);
    const review::Reduced colour =
        review::read_reduced(mosaic_path, 16, review::MosaicLook::colour, go);
    REQUIRE(colour.image->channels() == 3);
    CHECK(std::abs(colour.image->at(3, 3, 0) - 0.8F) < 2e-3F);
    CHECK(std::abs(colour.image->at(3, 3, 1) - 0.4F) < 2e-3F);
    CHECK(std::abs(colour.image->at(3, 3, 2) - 0.1F) < 2e-3F);
    // The full frame in colour is debayered at its full size; in grey it is the mosaic.
    const auto full = review::read_full(mosaic_path, review::MosaicLook::colour, go);
    CHECK(full->width() == 64);
    CHECK(full->channels() == 3);
    CHECK(review::read_full(mosaic_path, review::MosaicLook::grey, go)->channels() == 1);

    // A stop asked for ends the read.
    const std::atomic<bool> stop{true};
    CHECK_THROWS_AS(review::read_reduced(ramp_path, 16, review::MosaicLook::grey, stop),
                    starbench::ProcessCancelled);
}

TEST_CASE("Frame Review keeps its cache within the budget and reads ahead", "[frame_review]") {
    FakeReaders readers;
    review::FrameCache cache;
    readers.install(cache);
    cache.set_files(fake_paths(20));
    std::vector<int> order(20);
    for (int k = 0; k < 20; ++k) {
        order[static_cast<std::size_t>(k)] = k;
    }
    const auto settled = [&cache] { return cache.running() == 0; };

    // Ahead in the direction of travel, wrapping; the reference kept; one behind.
    cache.show(0, order, 1, {15});
    REQUIRE(wait_until(
        [&] { return settled() && cache.state(0) == review::FrameCache::State::ready; }));
    for (int k = 0; k <= 8; ++k) {
        CHECK(cache.state(k) == review::FrameCache::State::ready);
    }
    CHECK(cache.state(9) == review::FrameCache::State::unread);
    CHECK(cache.state(15) == review::FrameCache::State::ready);
    CHECK(cache.state(19) == review::FrameCache::State::ready);
    CHECK(cache.reads_started() == 11);
    // Backwards from 10.
    cache.show(10, order, -1, {15});
    REQUIRE(wait_until(settled));
    for (int k = 2; k <= 11; ++k) {
        CHECK(cache.state(k) == review::FrameCache::State::ready);
    }

    // A budget of about four copies: the frame shown and the reference stay.
    const std::size_t copy = cache.reduced(10)->bytes();
    cache.set_budget(copy * 4 + copy / 2);
    CHECK(cache.memory() <= cache.budget());
    CHECK(cache.state(10) == review::FrameCache::State::ready);
    CHECK(cache.state(15) == review::FrameCache::State::ready);
    cache.show(3, order, 1, {15});
    REQUIRE(wait_until(settled));
    CHECK(cache.memory() <= cache.budget());
    CHECK(cache.state(3) == review::FrameCache::State::ready);
    CHECK(cache.state(4) == review::FrameCache::State::ready);
    CHECK(cache.state(15) == review::FrameCache::State::ready);
    CHECK(cache.state(12) == review::FrameCache::State::unread);
    // Even a budget too small for one copy shows the frame.
    cache.set_budget(1);
    cache.show(7, order, 1, {});
    REQUIRE(wait_until(settled));
    CHECK(cache.state(7) == review::FrameCache::State::ready);
    CHECK(cache.memory() <= copy + copy / 2);
}

TEST_CASE("Frame Review reads a frame whose file changed again", "[frame_review]") {
    TestSettings settings(QStringLiteral("frame_review_changed"));
    const QStringList paths = write_frames(settings.directory, 2);
    review::FrameCache cache;
    cache.set_files(paths);
    cache.show(0, {0, 1}, 1);
    REQUIRE(wait_until([&] { return cache.running() == 0; }));
    REQUIRE(cache.state(0) == review::FrameCache::State::ready);
    const float before = cache.reduced(0)->image->at(5, 5, 0);
    const int reads = cache.reads_started();
    // Unchanged: nothing is read.
    QSignalSpy changed(&cache, &review::FrameCache::changed);
    cache.check(0);
    REQUIRE(wait_until([&] { return cache.running() == 0; }, std::chrono::seconds(5)));
    QCoreApplication::processEvents();
    CHECK(changed.isEmpty());

    // The file written anew, brighter, and with a later time.
    const auto path = std::filesystem::path(paths.front().toStdString());
    const auto time = std::filesystem::last_write_time(path);
    starbench::save_image(level_frame(64, 48, {0.5F}), path);
    std::filesystem::last_write_time(path, time + std::chrono::seconds(5));
    cache.check(0);
    REQUIRE(wait_until([&] { return changed.size() == 1; }));
    REQUIRE(wait_until([&] { return cache.state(0) == review::FrameCache::State::ready; }));
    CHECK(cache.reads_started() > reads);
    CHECK(cache.reduced(0)->image->at(5, 5, 0) > before + 0.3F);
}

TEST_CASE("Frame Review goes through the frames by keys, the wheel and play", "[frame_review]") {
    fresh_session();
    FrameReviewWindow window(nullptr);
    FakeReaders readers;
    readers.blocked = {3};
    readers.install(window.cache());
    window.set_frames(fake_paths(5));
    REQUIRE(window.count() == 5);
    CHECK(window.current() == 0);
    REQUIRE(wait_until([&] { return ready(window, 0); }));

    QWidget* list = window.list();
    press(list, Qt::Key_Right);
    CHECK(window.current() == 1);
    press(list, Qt::Key_Down);
    CHECK(window.current() == 2);
    press(list, Qt::Key_Left);
    CHECK(window.current() == 1);
    press(list, Qt::Key_End);
    CHECK(window.current() == 4);
    press(list, Qt::Key_Right);
    CHECK(window.current() == 4);
    press(list, Qt::Key_Home);
    CHECK(window.current() == 0);
    press(list, Qt::Key_Up);
    CHECK(window.current() == 0);
    // The wheel over the list: one frame a notch, down is forwards.
    turn_wheel(window.list()->viewport(), -2);
    CHECK(window.current() == 2);
    turn_wheel(window.list()->viewport(), 1);
    CHECK(window.current() == 1);

    // Play: Space starts and stops it; each beat the next frame, waiting for frame 3.
    window.set_rate(10.0);
    press(list, Qt::Key_Space);
    REQUIRE(window.playing());
    CHECK(window.play_button()->text() == QStringLiteral("Pause"));
    REQUIRE(wait_until([&] { return ready(window, 2); }));
    window.play_tick();
    CHECK(window.current() == 2);
    REQUIRE(wait_until([&] { return readers.waiting->load() == 1; }));
    window.play_tick();
    CHECK(window.current() == 2);
    CHECK(window.waiting());
    CHECK(window.state_line()->text().contains(QStringLiteral("playing waits for frame_3.fits")));
    readers.released->store(true);
    REQUIRE(wait_until([&] { return ready(window, 3); }));
    window.play_tick();
    CHECK(window.current() == 3);
    CHECK_FALSE(window.waiting());
    REQUIRE(wait_until([&] { return ready(window, 4) && ready(window, 0); }));
    window.play_tick();
    window.play_tick();
    CHECK(window.current() == 0);
    press(list, Qt::Key_Space);
    CHECK_FALSE(window.playing());
    CHECK(window.play_button()->text() == QStringLiteral("Play"));
    // Typing in a field is not taken for keys of the review.
    window.subfolder_field()->setFocus();
    window.show_frame(0);
}

TEST_CASE("Frame Review keeps one zoom and position for every frame", "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_view"));
    QStringList paths = write_frames(settings.directory, 2, 200, 100);
    paths << save(level_frame(300, 300, {0.2F}), settings.directory / "frame_2.fits");
    FrameReviewWindow window(nullptr);
    window.view()->resize(400, 200);
    window.cache().set_longest_side(50);
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return ready(window, 0) && ready(window, 1); }));
    FrameReviewView& view = *window.view();
    const auto fit = [&view](double width, double height) {
        return std::min(view.width() / width, view.height() / height);
    };
    CHECK(view.fits());
    CHECK(std::abs(view.scale() - fit(200.0, 100.0)) < 1e-9);
    // The copy is a quarter of the frame; enlarged beyond it, the full frame is read and shown.
    CHECK(window.cache().reduced(0)->step == 4);
    CHECK(view.needs_full());
    REQUIRE(wait_until([&] { return view.shows_full(); }));
    CHECK(window.cache().full(0) != nullptr);
    CHECK(window.state_line()->text().startsWith(QStringLiteral("Full resolution")));

    view.zoom_actual_pixels();
    view.pan(QPointF(30.0, 10.0));
    const double scale = view.scale();
    const QPointF centre = view.centre();
    CHECK_FALSE(view.fits());
    press(window.list(), Qt::Key_Right);
    REQUIRE(window.current() == 1);
    CHECK(view.scale() == scale);
    CHECK(view.centre() == centre);
    // A frame of another size keeps the scale and the place.
    press(window.list(), Qt::Key_Right);
    REQUIRE(wait_until([&] { return ready(window, 2); }));
    CHECK(view.scale() == scale);
    CHECK(view.centre() == centre);
    CHECK(view.picture().width == 300);
    // Fitting fits each frame by its own size.
    press(window.list(), Qt::Key_F);
    CHECK(view.fits());
    CHECK(std::abs(view.scale() - fit(300.0, 300.0)) < 1e-9);
    press(window.list(), Qt::Key_Left);
    CHECK(std::abs(view.scale() - fit(200.0, 100.0)) < 1e-9);
    press(window.list(), Qt::Key_1);
    CHECK(view.scale() == 1.0);
}

TEST_CASE("Frame Review stretches every frame from the reference, or each by itself",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_stretch"));
    const QStringList paths{
        save(level_frame(200, 100, {0.1F}, 1), settings.directory / "dark_sky.fits"),
        save(level_frame(200, 100, {0.2F}, 2), settings.directory / "bright_sky.fits"),
        save(level_frame(200, 100, {0.3F, 0.1F, 0.1F}, 3), settings.directory / "red.fits"),
        save(mosaic_frame(200, 100, 0.3F, 0.1F, 0.1F), settings.directory / "mosaic.fits")};
    FrameReviewWindow window(nullptr);
    window.view()->resize(400, 200);
    window.set_frames(paths);
    REQUIRE(window.stretch() == FrameReviewWindow::Stretch::common);
    REQUIRE(window.linked());
    REQUIRE(wait_until([&] { return ready(window, 0) && ready(window, 1); }));
    const double dark = middle_colour(*window.view()).grey();
    window.next();
    const double bright = middle_colour(*window.view()).grey();
    CHECK(bright > dark + 60.0);
    CHECK(window.state_line()->text().contains(QStringLiteral("stretch of the reference")));

    // Each by itself: both look alike.
    window.set_stretch(FrameReviewWindow::Stretch::each);
    CHECK(std::abs(middle_colour(*window.view()).grey() - dark) < 15.0);
    CHECK(window.state_line()->text().contains(QStringLiteral("stretched by itself")));

    // The bright frame as the reference: the dark one goes black.
    window.set_stretch(FrameReviewWindow::Stretch::common);
    window.set_reference(1);
    window.previous();
    CHECK(middle_colour(*window.view()).grey() < dark - 30.0);
    // C held shows the reference in the frame's place.
    press(window.list(), Qt::Key_C, false);
    CHECK(window.comparing());
    CHECK(std::abs(middle_colour(*window.view()).grey() - dark) < 15.0);
    lift(window.list(), Qt::Key_C);
    CHECK_FALSE(window.comparing());

    // Linked channels keep the red cast; unlinked each channel is stretched by itself.
    window.show_frame(2);
    REQUIRE(wait_until([&] { return ready(window, 2); }));
    CHECK(window.state_line()->text().contains(QStringLiteral("channels differ")));
    Colour linked = middle_colour(*window.view());
    CHECK(linked.red > linked.green + 40.0);
    window.set_linked(false);
    Colour unlinked = middle_colour(*window.view());
    CHECK(std::abs(unlinked.red - unlinked.green) < (linked.red - linked.green) / 4.0);
    window.set_linked(true);

    // A mosaic in grey, then in a quick colour.
    window.set_stretch(FrameReviewWindow::Stretch::each);
    window.show_frame(3);
    REQUIRE(wait_until([&] { return ready(window, 3); }));
    CHECK(window.state_line()->text().contains(QStringLiteral("mosaic in grey")));
    Colour grey = middle_colour(*window.view());
    CHECK(std::abs(grey.red - grey.green) < 2.0);
    window.set_mosaic_look(review::MosaicLook::colour);
    REQUIRE(wait_until([&] { return ready(window, 3); }));
    CHECK(window.cache().reduced(3)->look == review::MosaicLook::colour);
    CHECK(window.state_line()->text().contains(QStringLiteral("mosaic in quick colour")));
    Colour colour = middle_colour(*window.view());
    CHECK(colour.red > colour.green + 40.0);
}

TEST_CASE("Frame Review shows frames that cannot be read and passes them in play",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_broken"));
    QStringList paths = write_frames(settings.directory, 4);
    {
        QFile broken(paths[1]);
        REQUIRE(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        broken.write("no image at all");
    }
    FrameReviewWindow window(nullptr);
    window.view()->resize(200, 150);
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return ready(window, 0); }));
    window.next();
    REQUIRE(
        wait_until([&] { return window.cache().state(1) == review::FrameCache::State::failed; }));
    CHECK(window.state_line()->text().startsWith(QStringLiteral("Cannot be read: ")));
    CHECK(window.view()->picture().empty());
    CHECK(window.model()
              .data(window.model().index(1, review::name_column), Qt::ToolTipRole)
              .toString()
              .contains(QStringLiteral("\n")));
    window.show_frame(0);
    REQUIRE(wait_until([&] { return ready(window, 2); }));
    window.play();
    window.play_tick();
    CHECK(window.current() == 2);
    window.pause();
    // Measuring passes over it too, saying why.
    window.set_measurement([](const QString& path, const std::atomic<bool>&) {
        if (number_of(path) == 1) {
            throw starbench::ImageIoError(path.toStdString(), "The file is no image.");
        }
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    });
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(window.frame(1).numbers_problem.contains(QStringLiteral("no image")));
    CHECK(window.frame(3).numbers.has_value());
}

TEST_CASE("Frame Review measures, sorts and rejects beyond a value", "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers"));
    const QStringList paths = write_frames(settings.directory, 6);
    FrameReviewWindow window(nullptr);
    window.set_measurement([](const QString& path, const std::atomic<bool>&) {
        const int k = number_of(path);
        const QFileInfo file(path);
        review::FrameNumbers numbers;
        numbers.size = file.size();
        numbers.modified = file.lastModified().toMSecsSinceEpoch();
        numbers.stars = static_cast<std::size_t>(100 - k);
        numbers.used = numbers.stars;
        numbers.fwhm = 2.0 + 0.5 * ((k * 5) % 6);
        numbers.eccentricity = 0.3;
        numbers.background = 0.1;
        numbers.noise = 0.01;
        numbers.weight = 10.0 - k;
        return numbers;
    });
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return window.frame(5).facts.has_value(); }));
    CHECK(window.frame(0).facts->header.frame.filter == QStringLiteral("L"));
    window.measure();
    CHECK(window.measure_button()->text() == QStringLiteral("Stop Measuring"));
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(window.measure_button()->text() == QStringLiteral("Measure"));
    // fwhm by frame: 2.0 4.5 4.0 3.5 3.0 2.5
    const auto& model = window.model();
    CHECK(model.data(model.index(1, review::fwhm_column), Qt::DisplayRole).toString() ==
          QStringLiteral("4.50"));
    CHECK(model.data(model.index(0, review::weight_column), Qt::DisplayRole).toString() ==
          QStringLiteral("1.00"));
    CHECK(model.data(model.index(5, review::weight_column), Qt::DisplayRole).toString() ==
          QStringLiteral("0.50"));
    REQUIRE(window.plot()->data().strips.size() == 1);
    REQUIRE(window.plot()->data().strips[0].values.size() == 6);
    CHECK(window.plot()->data().strips[0].values[1] == 4.5);

    auto* formula = window.findChild<QLineEdit*>(QStringLiteral("review_weight_formula"));
    REQUIRE(formula);
    window.set_plotted_measures({review::Measure::weight});
    formula->setText(QStringLiteral("1 / fwhm"));
    CHECK(window.plot()->data().strips.at(0).values.at(5) == 0.8);
    formula->setText(QStringLiteral("1 /"));
    CHECK(model.relative_weight(5) == 0.8);
    formula->clear();
    CHECK(model.relative_weight(5) == 0.5);
    window.set_plotted_measures({review::Measure::fwhm});

    // Sorted by FWHM, the order of travel follows.
    window.sort(review::fwhm_column, Qt::AscendingOrder);
    CHECK(window.order() == std::vector<int>{0, 5, 4, 3, 2, 1});
    CHECK(window.plot()->data().strips[0].values[1] == 2.5);
    window.show_frame(5);
    window.next();
    CHECK(window.current() == 4);
    // By time: the frames were taken in the reverse order of their names.
    window.sort(review::time_column, Qt::AscendingOrder);
    CHECK(window.order() == std::vector<int>{5, 4, 3, 2, 1, 0});
    window.sort(review::name_column, Qt::DescendingOrder);
    CHECK(window.order() == std::vector<int>{5, 4, 3, 2, 1, 0});
    window.sort(review::number_column, Qt::AscendingOrder);

    // Rejecting above a value, and the count.
    CHECK(window.reject_beyond(review::fwhm_column, 3.2, true) == 3);
    CHECK(window.frame(1).hand == review::HandMark::rejected);
    CHECK(window.kept_count() == 3);
    CHECK(window.count_label()->text() == QStringLiteral("3 of 6 kept"));
    CHECK(window.rejected_files() == QStringList{paths[1], paths[2], paths[3]});
    window.show_frame(0);
    press(window.list(), Qt::Key_X);
    CHECK(window.kept_count() == 2);
    CHECK(window.caption()->text().contains(QStringLiteral("rejected")));
    // The box of a row.
    window.model().setData(window.model().index(0, review::kept_column), Qt::Checked,
                           Qt::CheckStateRole);
    CHECK(window.kept_count() == 3);
    // Marks and numbers stay for the session: the set opened again finds them.
    window.set_frames(paths);
    CHECK(window.kept_count() == 3);
    REQUIRE(wait_until([&] { return window.frame(5).numbers.has_value(); }));

    // The real measurement of stars.
    const QString stars =
        save(starbench::app::test::star_image(240, 180, 3.0), settings.directory / "stars.fits");
    const std::atomic<bool> go{false};
    const review::FrameNumbers measured = review::measure_frame(stars, go, 2);
    CHECK(measured.stars > 20);
    CHECK(measured.fwhm > 2.5);
    CHECK(measured.fwhm < 3.6);
    CHECK(std::isfinite(measured.weight));
}

TEST_CASE("Frame Review takes the total exposure of a stack in a weight formula",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_exposure"));
    // A single exposure, a stack of equal exposures and one of several, and no exposure at all.
    QStringList paths;
    const std::vector<std::vector<std::pair<const char*, double>>> headers{
        {{"EXPTIME", 300.0}},
        {{"EXPTIME", 1200.0}, {"TEXPTIME", 1200.0}, {"DIT", 60.0}},
        {{"EXPTIME", 600.0}, {"TEXPTIME", 600.0}},
        {}};
    for (std::size_t k = 0; k < headers.size(); ++k) {
        Image image = level_frame(64, 48, {0.1F}, static_cast<unsigned>(k + 1));
        for (const auto& [name, seconds] : headers[k]) {
            image.metadata().keywords.push_back({name, seconds, "[s]"});
        }
        paths << save(image, settings.directory / ("frame_" + std::to_string(k) + ".fits"));
    }
    FrameReviewWindow window(nullptr);
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return window.frame(3).facts.has_value(); }));
    auto* formula = window.findChild<QLineEdit*>(QStringLiteral("review_weight_formula"));
    REQUIRE(formula);
    formula->setText(QStringLiteral("exposure"));
    const auto& model = window.model();
    CHECK(model.relative_weight(0) == 0.25);
    CHECK(model.relative_weight(1) == 1.0);
    CHECK(model.relative_weight(2) == 0.5);
    CHECK(std::isnan(model.relative_weight(3)));
    // The column still shows the exposure of one frame.
    CHECK(model.number(1, review::exposure_column) == 60.0);
    CHECK(std::isnan(model.number(2, review::exposure_column)));
    formula->clear();
}

TEST_CASE("Frame Review stops reading and measuring, and closes while they run", "[frame_review]") {
    fresh_session();
    auto measuring = std::make_shared<std::atomic<int>>(0);
    auto ended = std::make_shared<std::atomic<int>>(0);
    const auto blocking = [measuring, ended](const QString&, const std::atomic<bool>& stop) {
        ++*measuring;
        while (!stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ++*ended;
        throw starbench::ProcessCancelled();
        return review::FrameNumbers{};
    };
    FakeReaders readers;
    readers.blocked = {2, 3, 4, 5, 6, 7, 8};
    {
        FrameReviewWindow window(nullptr);
        readers.install(window.cache());
        window.set_measurement(blocking);
        // One frame at a time, so that the count of those begun says what runs.
        window.set_parallel_measurements(1);
        window.set_frames(fake_paths(10));
        REQUIRE(wait_until([&] { return readers.waiting->load() >= 2; }));
        // Jumping far stops the reads no longer wanted.
        window.show_frame(9);
        window.cache().set_read_ahead(0);
        window.show_frame(9);
        REQUIRE(wait_until([&] { return readers.stopped->load() >= 2; }));
        window.measure();
        REQUIRE(wait_until([&] { return measuring->load() == 1; }));
        // Closing its frame meanwhile asks first, and Escape keeps the measuring.
        CHECK(starbench::app::test::asked_on_closing(window) ==
              QStringList{QStringLiteral("Frame Review is running. Cancel the run?")});
        CHECK(window.measuring());
        window.stop_measuring();
        REQUIRE(wait_until([&] { return ended->load() == 1; }));
        CHECK_FALSE(window.measuring());
        CHECK(window.message()->text().startsWith(QStringLiteral("Measuring stopped")));
        CHECK_FALSE(window.frame(9).numbers.has_value());
        CHECK(window.frame(9).numbers_problem.isEmpty());

        // Closed while a read and a measurement run.
        window.cache().set_read_ahead(8);
        window.show_frame(1);
        REQUIRE(wait_until([&] { return readers.waiting->load() >= 1; }));
        window.measure();
        REQUIRE(wait_until([&] { return measuring->load() == 2; }));
    }
    REQUIRE(wait_until([&] { return ended->load() == 2 && readers.waiting->load() == 0; }));
    QThreadPool::globalInstance()->waitForDone();
    QCoreApplication::processEvents();
}

namespace {

/// Review... of a list, two frames rejected and left out there, and Undo Review; then once more,
/// with a change of the list in between, after which Undo Review is gone.
void check_list(QWidget& owner, FrameReviewWindow& review, const QStringList& files,
                const std::function<QStringList()>& taken, const std::function<void()>& change,
                bool unticks) {
    // The buttons of the list (Preprocessing also has those of its review before integrating).
    FrameReviewButtons* buttons = nullptr;
    for (FrameReviewButtons* found : owner.findChildren<FrameReviewButtons*>()) {
        if (buttons == nullptr && !found->by_hand()) {
            buttons = found;
        }
    }
    REQUIRE(buttons != nullptr);
    REQUIRE(buttons->review_button()->isEnabled());
    CHECK(buttons->unticks() == unticks);
    REQUIRE(buttons->undo_button()->isHidden());
    buttons->review_button()->click();
    REQUIRE(review.count() == static_cast<int>(files.size()));
    CHECK(review.leave_out_button()->text() ==
          QStringLiteral("Leave Out in %1").arg(buttons->name()));
    review.set_rejected(1, true);
    review.set_rejected(3, true);
    CHECK(review.leave_out_in_list() == 2);
    QStringList expected = files;
    expected.removeAt(3);
    expected.removeAt(1);
    CHECK(taken() == expected);
    CHECK_FALSE(buttons->undo_button()->isHidden());
    // Taken twice, nothing more happens.
    CHECK(review.leave_out_in_list() == 0);
    buttons->undo_button()->click();
    CHECK(taken() == files);
    CHECK(buttons->undo_button()->isHidden());

    CHECK(review.leave_out_in_list() == 2);
    change();
    CHECK(buttons->undo_button()->isHidden());
    CHECK_FALSE(buttons->undo());
    review.set_rejected(1, false);
    review.set_rejected(3, false);
}

QStringList used_of(const std::function<int()>& count, const std::function<bool(int)>& used,
                    const std::function<QString(int)>& path) {
    QStringList result;
    for (int row = 0; row < count(); ++row) {
        if (used(row)) {
            result << path(row);
        }
    }
    return result;
}

} // namespace

TEST_CASE("Frame Review gives its marks to each list of frames, with Undo Review",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_lists"));
    const QStringList files = write_frames(settings.directory / "lights", 5);
    const QString extra =
        save(level_frame(64, 48, {0.1F}), settings.directory / "other" / "extra.fits");
    QThreadPool pool;
    Log log;
    FrameReviewWindow review(nullptr);
    const ReviewOpener opener(review);

    SECTION("Integration, Star Alignment and Local Normalisation untick") {
        starbench::app::IntegrationWindow integration(pool, log);
        integration.add_files(files);
        check_list(
            integration, review, files,
            [&] {
                return used_of([&] { return static_cast<int>(integration.frames().size()); },
                               [&](int row) { return integration.used(row); },
                               [&](int row) { return integration.frames()[row]; });
            },
            [&] { integration.set_used(0, false); }, true);
        starbench::app::StarAlignmentWindow alignment(pool, log);
        alignment.add_files(files);
        check_list(
            alignment, review, files,
            [&] {
                return used_of([&] { return static_cast<int>(alignment.frames().size()); },
                               [&](int row) { return alignment.used(row); },
                               [&](int row) { return alignment.frames()[row]; });
            },
            [&] { alignment.set_used(0, false); }, true);
        starbench::app::LocalNormalisationWindow normalisation(pool, log);
        normalisation.add_files(files);
        check_list(
            normalisation, review, files,
            [&] {
                return used_of([&] { return static_cast<int>(normalisation.frames().size()); },
                               [&](int row) { return normalisation.used(row); },
                               [&](int row) { return normalisation.frames()[row]; });
            },
            [&] { normalisation.set_used(0, false); }, true);
    }
    SECTION("Drizzle Integration unticks the frames of its record") {
        starbench::RegistrationRecord record;
        record.reference = files.front().toStdString();
        record.reference_width = 64;
        record.reference_height = 48;
        for (const QString& file : files) {
            starbench::RecordedFrame frame;
            frame.input = file.toStdString();
            frame.status = starbench::RegisteredFrame::Status::registered;
            frame.width = 64;
            frame.height = 48;
            record.frames.push_back(frame);
        }
        const auto record_path = settings.directory / "lights" / "registration.json";
        starbench::write_registration_record(record, record_path);
        starbench::app::DrizzleWindow drizzle(pool, log);
        REQUIRE(drizzle.set_record(text_of(record_path)));
        check_list(
            drizzle, review, files,
            [&] {
                return used_of([&] { return static_cast<int>(files.size()); },
                               [&](int row) { return drizzle.used(row); },
                               [&](int row) { return files[row]; });
            },
            [&] { drizzle.set_used(0, false); }, true);
    }
    SECTION("Calibration, Debayer and Preprocessing remove") {
        starbench::app::CalibrationWindow calibration(pool, log);
        calibration.add_lights(files);
        REQUIRE(wait_until([&] { return !calibration.reading(); }));
        REQUIRE(calibration.lights() == files);
        check_list(
            calibration, review, files, [&] { return calibration.lights(); },
            [&] {
                calibration.add_lights({extra});
                REQUIRE(wait_until([&] { return !calibration.reading(); }));
            },
            false);
        starbench::app::DebayerWindow debayer(pool, log);
        debayer.add_files(files);
        check_list(
            debayer, review, files, [&] { return debayer.frames(); },
            [&] { debayer.add_files({extra}); }, false);
        starbench::app::PipelineWindow preprocessing(pool, log, &settings.store);
        preprocessing.add_files(files, starbench::preprocessing::FrameKind::light);
        REQUIRE(wait_until([&] { return !preprocessing.reading(); }));
        const auto lights = [&] {
            QStringList paths;
            for (const auto& frame : preprocessing.arrangement().frames) {
                paths << QString::fromStdString(frame.path);
            }
            return paths;
        };
        REQUIRE(lights() == files);
        check_list(
            preprocessing, review, files, lights,
            [&] {
                preprocessing.add_files({extra}, starbench::preprocessing::FrameKind::light);
                REQUIRE(wait_until([&] { return !preprocessing.reading(); }));
            },
            false);
    }
    // The list closed: Leave Out cannot reach it.
    review.set_rejected(0, true);
    CHECK_FALSE(review.leave_out_button()->isEnabled());
    CHECK(review.leave_out_in_list() == 0);
    CHECK(review.message()->text() ==
          QStringLiteral("The window the review was opened from is closed."));
}

TEST_CASE("Frame Review adds kept frames to a window, and opens from the File Browser",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_browser"));
    const QStringList files = write_frames(settings.directory / "night", 4);
    QThreadPool pool;
    Log log;
    FrameReviewWindow review(nullptr);
    const ReviewOpener opener(review);

    starbench::app::FileBrowserWindow browser(&settings.store);
    browser.resize(1000, 600);
    browser.show_folder(text_of(settings.directory / "night"));
    REQUIRE(wait_until([&] { return !browser.reading(); }));
    const QStringList shown = browser.review_files();
    CHECK(QSet<QString>(shown.begin(), shown.end()) == QSet<QString>(files.begin(), files.end()));
    auto* button = browser.findChild<QPushButton*>(QStringLiteral("review_frames"));
    REQUIRE(button != nullptr);
    CHECK(button->isEnabled());
    button->click();
    REQUIRE(review.count() == 4);
    for (int k = 0; k < 4; ++k) {
        CHECK(review.frame(k).path == shown[k]);
    }
    CHECK_FALSE(review.leave_out_button()->isVisibleTo(&review));

    // The kept frames into the Integration window.
    starbench::app::IntegrationWindow integration(pool, log);
    const int target = review.target_box()->findText(QStringLiteral("Integration"));
    REQUIRE(target >= 0);
    review.set_rejected(2, true);
    CHECK(review.add_kept_to(review.target_box()->itemData(target).toString()) == 3);
    QStringList kept = shown;
    kept.removeAt(2);
    CHECK(integration.frames() == kept);
    CHECK(review.message()->text() == QStringLiteral("Added 3 kept frame(s) to Integration."));
}

TEST_CASE("Frame Review moves rejected files into a subfolder and back", "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_move"));
    const auto folder = settings.directory / "night";
    const QStringList files = write_frames(folder, 5);

    SECTION("Names that are no folder names are refused") {
        CHECK(review::subfolder_problem(QStringLiteral("rejected")).isEmpty());
        CHECK(review::subfolder_problem(QStringLiteral("bad clouds")).isEmpty());
        for (const char* name :
             {"", "  ", ".", "..", "a/b", "a\\b", "x:y", "what?", " lead", "trail.", "tab\there"}) {
            INFO(name);
            CHECK_FALSE(review::subfolder_problem(QString::fromUtf8(name)).isEmpty());
        }
    }
    SECTION("A file where the subfolder would be: nothing moves") {
        QFile blocker(text_of(folder / "rejected"));
        REQUIRE(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        const review::MoveOutcome outcome =
            review::move_into_subfolder({files[0], files[1]}, QStringLiteral("rejected"));
        CHECK_FALSE(outcome.problem.isEmpty());
        CHECK(outcome.moved.empty());
        CHECK(QFileInfo::exists(files[0]));
    }
    SECTION("A name taken in the subfolder and a file gone are refused, the others move") {
        std::filesystem::create_directories(folder / "rejected");
        QFile taken(text_of(folder / "rejected" / "frame_1.fits"));
        REQUIRE(taken.open(QIODevice::WriteOnly));
        taken.write("older");
        taken.close();
        std::filesystem::remove(files[2].toStdString());
        const review::MoveOutcome outcome =
            review::move_into_subfolder({files[0], files[1], files[2]}, QStringLiteral("rejected"));
        CHECK(outcome.problem.isEmpty());
        REQUIRE(outcome.moved.size() == 1);
        CHECK(outcome.moved[0].to == text_of(folder / "rejected" / "frame_0.fits"));
        CHECK(outcome.refused.size() == 2);
        CHECK(outcome.folders_made.isEmpty());
        // Nothing was written over.
        QFile still(text_of(folder / "rejected" / "frame_1.fits"));
        REQUIRE(still.open(QIODevice::ReadOnly));
        CHECK(still.readAll() == QByteArray("older"));
        CHECK(QFileInfo::exists(files[1]));
        // Back, but not where the place is taken; the subfolder it did not make stays.
        const review::MoveOutcome back = review::move_back(outcome.moved, outcome.folders_made);
        CHECK(back.moved.size() == 1);
        CHECK(QFileInfo::exists(files[0]));
        CHECK(QFileInfo::exists(text_of(folder / "rejected")));
    }
    SECTION("In the window: asked once, moved, and moved back") {
        FrameReviewWindow window(nullptr);
        window.set_frames(files);
        CHECK_FALSE(window.move_button()->isEnabled());
        CHECK_FALSE(window.ask_move());
        window.set_rejected(1, true);
        window.set_rejected(4, true);
        REQUIRE(window.move_button()->isEnabled());
        CHECK(window.subfolder_field()->text() == QStringLiteral("rejected"));
        // A bad name refuses before asking.
        window.subfolder_field()->setText(QStringLiteral("../up"));
        CHECK_FALSE(window.ask_move());
        CHECK_FALSE(window.asking());
        window.subfolder_field()->setText(QStringLiteral("clouds"));
        REQUIRE(window.ask_move());
        CHECK(window.asking());
        CHECK(window.message()->text().startsWith(
            QStringLiteral("Move 2 rejected file(s) into the subfolder “clouds” of ")));
        window.cancel_move();
        CHECK_FALSE(window.asking());
        CHECK(window.message()->text() == QStringLiteral("Nothing was moved."));
        CHECK(QFileInfo::exists(files[1]));

        REQUIRE(window.ask_move());
        window.confirm_button()->click();
        REQUIRE(wait_until([&] { return !window.moving(); }));
        CHECK(window.moved_count() == 2);
        CHECK(window.message()->text() == QStringLiteral("Moved 2 file(s) into “clouds”."));
        CHECK_FALSE(QFileInfo::exists(files[1]));
        CHECK(QFileInfo::exists(text_of(folder / "clouds" / "frame_1.fits")));
        CHECK(QFileInfo::exists(text_of(folder / "clouds" / "frame_4.fits")));
        // The frames are read from where they are now; marks stay.
        CHECK(window.frame(1).path == text_of(folder / "clouds" / "frame_1.fits"));
        CHECK(window.frame(1).original == files[1]);
        CHECK(window.rejected_files() == QStringList{files[1], files[4]});
        window.show_frame(1);
        REQUIRE(wait_until([&] { return ready(window, 1); }));
        // Moved already: not asked again.
        CHECK_FALSE(window.ask_move());

        // Back, except a file whose place was taken meanwhile.
        QFile taken(files[4]);
        REQUIRE(taken.open(QIODevice::WriteOnly));
        taken.close();
        window.move_back_button()->click();
        REQUIRE(wait_until([&] { return !window.moving(); }));
        CHECK(QFileInfo::exists(files[1]));
        CHECK(window.frame(1).path == files[1]);
        CHECK(window.moved_count() == 1);
        CHECK(window.message()->text().contains(QStringLiteral("Not moved: ")));
        CHECK(QFileInfo::exists(text_of(folder / "clouds" / "frame_4.fits")));
        std::filesystem::remove(files[4].toStdString());
        window.move_back();
        REQUIRE(wait_until([&] { return !window.moving(); }));
        CHECK(window.moved_count() == 0);
        CHECK(QFileInfo::exists(files[4]));
        // The subfolder made, empty again, is gone.
        CHECK_FALSE(QFileInfo::exists(text_of(folder / "clouds")));
        CHECK_FALSE(window.move_back_button()->isEnabled());
    }
}

TEST_CASE("Frame Review keeps its own rules across a restart after editing a stack",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_stack_choices"));
    const auto path = text_of(settings.directory / "review.ini");
    const std::vector<review::Rule> own{review::default_rule(review::Measure::fwhm)};
    {
        QSettings store(path, QSettings::IniFormat);
        const auto files = write_frames(settings.directory / "lights", 2);
        FrameReviewButtons::Hooks hooks;
        hooks.name = QStringLiteral("Preprocessing");
        hooks.by_hand = true;
        hooks.frames = [&] { return files; };
        FrameReviewButtons buttons(std::move(hooks), nullptr);
        FrameReviewWindow window(&store);
        window.set_rules(own);
        window.set_per_filter(true);
        auto* formula = window.findChild<QLineEdit*>(QStringLiteral("review_weight_formula"));
        REQUIRE(formula);
        formula->setText(QStringLiteral("stars / fwhm"));
        formula->setText(QStringLiteral("stars /"));

        FrameReviewRequest stack;
        stack.files = files;
        stack.list = &buttons;
        stack.rules = QStringLiteral("weight below value 0.75 on");
        stack.per_filter = true;
        window.request(stack);
        REQUIRE_FALSE(window.own_list());
        REQUIRE(window.rules() != own);
        window.set_rules({});
        window.set_per_filter(false);
        CHECK(window.rules().empty());
        CHECK_FALSE(window.per_filter());
    }

    QSettings reopened(path, QSettings::IniFormat);
    FrameReviewWindow restarted(&reopened);
    const auto* formula = restarted.findChild<QLineEdit*>(QStringLiteral("review_weight_formula"));
    REQUIRE(formula);
    CHECK(formula->text() == QStringLiteral("stars / fwhm"));
    CHECK(restarted.rules() == own);
    CHECK(restarted.per_filter());
}

TEST_CASE("Frame Review keeps its choices in the settings", "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_choices"));
    {
        FrameReviewWindow window(&settings.store);
        CHECK(window.stretch() == FrameReviewWindow::Stretch::common);
        CHECK(window.linked());
        CHECK(window.rate() == 4.0);
        window.set_stretch(FrameReviewWindow::Stretch::each);
        window.set_linked(false);
        window.set_rate(12.5);
        window.set_mosaic_look(review::MosaicLook::colour);
        window.subfolder_field()->setText(QStringLiteral("bad"));
        emit window.subfolder_field()->textEdited(QStringLiteral("bad"));
        window.set_plotted(review::noise_column);
    }
    FrameReviewWindow window(&settings.store);
    CHECK(window.stretch() == FrameReviewWindow::Stretch::each);
    CHECK(window.stretch_box()->currentIndex() == 1);
    CHECK_FALSE(window.linked());
    CHECK(window.rate() == 12.5);
    CHECK(window.cache().look() == review::MosaicLook::colour);
    CHECK(window.subfolder_field()->text() == QStringLiteral("bad"));
}

namespace {

/// The data of a drag of local files and folders.
std::unique_ptr<QMimeData> dragged(const QStringList& paths) {
    auto data = std::make_unique<QMimeData>();
    QList<QUrl> urls;
    for (const QString& path : paths) {
        urls << QUrl::fromLocalFile(path);
    }
    data->setUrls(urls);
    return data;
}

/// Drops the paths on the window as a drag from a file manager would.
bool drop_on(QWidget& window, const QStringList& paths) {
    const std::unique_ptr<QMimeData> data = dragged(paths);
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, data.get(), Qt::LeftButton,
                          Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &enter);
    if (!enter.isAccepted()) {
        return false;
    }
    QDropEvent drop(QPointF(20, 20), Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &drop);
    return drop.isAccepted();
}

QStringList paths_in_review(const FrameReviewWindow& window) {
    QStringList paths;
    for (int index = 0; index < window.count(); ++index) {
        paths << window.frame(index).path;
    }
    return paths;
}

bool all_exist(const QStringList& files) {
    return std::all_of(files.begin(), files.end(),
                       [](const QString& file) { return QFileInfo::exists(file); });
}

/// Measures without reading the pixels: numbers by the frame's number, for the file as it is.
FrameReviewWindow::Measurement fake_measurement() {
    return [](const QString& path, const std::atomic<bool>&) {
        review::FrameNumbers numbers;
        numbers.stars = 100;
        numbers.fwhm = 2.0 + number_of(path);
        numbers.weight = 1.0;
        const QFileInfo info(path);
        numbers.size = info.size();
        numbers.modified = info.lastModified().toMSecsSinceEpoch();
        return numbers;
    };
}

} // namespace

TEST_CASE("Frame Review is listed among the processes, also found as blink, and opens empty",
          "[frame_review][tool_panel][main_window]") {
    fresh_session();
    using starbench::app::CatalogueEntry;
    const CatalogueEntry entry = starbench::app::find_entry("frame_review");
    REQUIRE(entry);
    REQUIRE(entry.command() != nullptr);
    CHECK(entry.process() == nullptr);
    CHECK(entry.label() == QStringLiteral("Frame Review"));
    CHECK_FALSE(entry.summary().isEmpty());
    // It works on files, not on the active image, and keeps nothing as an icon.
    CHECK_FALSE(entry.command()->on_image);
    CHECK(starbench::app::find_icon_command("frame_review") == nullptr);
    // A symbol of its own.
    CHECK(starbench::app::has_process_symbol("frame_review"));
    CHECK_FALSE(starbench::app::process_symbol_marks_external_tool("frame_review"));

    // "blink" finds it, as a search word only: its label and summary do not say it, and it is
    // the only entry found by it.
    CHECK_FALSE(entry.label().contains(QStringLiteral("blink"), Qt::CaseInsensitive));
    CHECK_FALSE(entry.summary().contains(QStringLiteral("blink"), Qt::CaseInsensitive));
    CHECK(entry.search_words().contains(QStringLiteral("blink")));
    for (const char* search : {"blink", "BLINK", "Blink", "frame review", "review"}) {
        CAPTURE(search);
        CHECK(starbench::app::entry_matches(entry, QString::fromLatin1(search)));
    }
    const auto groups = starbench::app::filter_groups(
        starbench::app::catalogue_groups(starbench::all_processes(),
                                         starbench::app::catalogue_commands()),
        QStringLiteral("blink"));
    REQUIRE(groups.size() == 1);
    CHECK(groups.front().key == QStringLiteral("Preprocessing"));
    CHECK(groups.front().entries == std::vector<CatalogueEntry>{entry});

    QThreadPool pool;
    TestSettings settings(QStringLiteral("frame_review_entry"));
    const QStringList files = write_frames(settings.directory / "night", 3);
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    starbench::app::MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // First in the group Preprocessing of the panel.
    CHECK(main.tool_panel().group_titles().front() == QStringLiteral("Preprocessing"));
    CHECK(main.tool_panel().listed().front() == entry);
    // Found by the panel's search under blink, and opened from it: empty, with a list of its own
    // and what to do.
    main.tool_panel().search_field()->setText(QStringLiteral("blink"));
    REQUIRE(main.tool_panel().listed() == std::vector<CatalogueEntry>{entry});
    main.tool_panel().open_current();
    FrameReviewWindow* review = main.frame_review_window();
    REQUIRE(review != nullptr);
    main.tool_panel().search_field()->clear();
    CHECK(main.tool_panel().recent().front() == entry);
    CHECK(review->count() == 0);
    CHECK(review->own_list());
    CHECK(review->message()->text().startsWith(QStringLiteral("Add frames to review with")));
    CHECK(review->source_line()->text().startsWith(QStringLiteral("The review's own list.")));
    CHECK(review->add_files_button()->isEnabled());
    CHECK(review->add_folder_button()->isEnabled());
    CHECK_FALSE(review->clear_button()->isEnabled());
    CHECK_FALSE(review->remove_button()->isEnabled());
    CHECK_FALSE(review->play_button()->isEnabled());

    // It fits the small screen, and keeps its size from empty to full.
    QApplication::processEvents();
    const QWidget* frame = review->window();
    CHECK(review->minimumSizeHint().width() <= 1366);
    CHECK(review->minimumSizeHint().height() <= 768);
    CHECK(frame->frameGeometry().width() <= 1366);
    CHECK(frame->frameGeometry().height() <= 768);
    const QSize empty = review->size();
    review->add_frames(files);
    REQUIRE(review->count() == 3);
    QApplication::processEvents();
    CHECK(review->size() == empty);

    // The Process menu opens the same one window, with its frames as they were.
    QAction* menu_entry = main.process_menu()->findChild<QAction*>(QStringLiteral("frame_review"));
    REQUIRE(menu_entry != nullptr);
    CHECK(menu_entry->text() == QStringLiteral("Frame Review"));
    CHECK(menu_entry->statusTip() == entry.summary());
    menu_entry->trigger();
    CHECK(main.frame_review_window() == review);
    CHECK(review->count() == 3);
    CHECK(main.findChildren<FrameReviewWindow*>().size() == 1);
}

TEST_CASE("Frame Review's own list: Add Files, Add Folder with subfolders, drops, Remove "
          "Selected and Clear, and no file is touched",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_own_list"));
    const auto night = settings.directory / "night";
    const QStringList first = write_frames(night / "a", 2);
    // frame_2 ... frame_4, the last two in a subfolder of a subfolder (which sorts after
    // frame_2).
    QStringList second;
    for (int k = 2; k < 5; ++k) {
        const auto folder = k < 3 ? night / "b" : night / "b" / "sub";
        Image image = level_frame(64, 48, {0.1F + 0.01F * static_cast<float>(k)});
        second << save(image, folder / ("frame_" + std::to_string(k) + ".fits"));
    }
    {
        // Not an image file: a folder brings image files only.
        QFile notes(text_of(night / "b" / "notes.txt"));
        REQUIRE(notes.open(QIODevice::WriteOnly));
        notes.write("clouds after midnight");
    }
    const QStringList every = first + second;

    FrameReviewWindow window(&settings.store);
    window.set_measurement(fake_measurement());
    starbench::app::test::FileRequests requests;

    // Add Files...: the files chosen, in their order.
    requests.answer.paths = first;
    window.add_files_button()->click();
    REQUIRE(requests.requests.size() == 1);
    CHECK(requests.requests.back().mode == starbench::app::file_dialogs::Mode::open_files);
    REQUIRE(window.count() == 2);
    CHECK(paths_in_review(window) == first);
    CHECK(window.own_list());
    CHECK(window.reference() == 0);
    CHECK(window.current() == 0);
    // The folder is remembered for the next dialog.
    CHECK(starbench::app::remembered_frame_folder(
              &settings.store, QStringLiteral("frame_review")) == text_of(night / "a"));

    // Marks and numbers before more frames come.
    window.set_rejected(1, true);
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    REQUIRE(window.frame(0).numbers.has_value());
    REQUIRE(window.frame(1).numbers.has_value());
    window.show_frame(1);

    // Add Folder...: its image files and those of its subfolders, on a thread of their own,
    // after the frames there; a file in the review already is not added again.
    requests.answer.paths = {text_of(night)};
    window.add_folder_button()->click();
    CHECK(requests.requests.back().mode == starbench::app::file_dialogs::Mode::choose_folder);
    REQUIRE(wait_until([&] { return !window.listing(); }));
    REQUIRE(window.count() == 5);
    CHECK(paths_in_review(window) == every);
    CHECK(window.message()->text() ==
          QStringLiteral("Added 3 frame(s); 5 in the review. 2 file(s) were in it already."));
    // What was there stays: marks, numbers, the frame shown and the reference.
    CHECK_FALSE(window.frame(0).rejected);
    CHECK(window.frame(1).rejected);
    CHECK(window.frame(0).numbers.has_value());
    CHECK(window.frame(1).numbers.has_value());
    CHECK(window.frame(1).numbers->fwhm == 3.0);
    CHECK_FALSE(window.frame(2).numbers.has_value());
    CHECK(window.current() == 1);
    CHECK(window.reference() == 0);
    CHECK(window.kept_count() == 4);

    // A drop of a file and of a folder already there adds nothing more.
    CHECK(drop_on(window, {first[0], text_of(night / "b")}));
    REQUIRE(wait_until([&] { return !window.listing(); }));
    CHECK(window.count() == 5);
    CHECK(window.message()->text() == QStringLiteral("The 4 file(s) are in the review already."));

    // Remove Selected: the frames of the rows chosen, out of the review only.
    window.list()->selectionModel()->clearSelection();
    for (const int frame : {1, 3}) {
        window.list()->selectionModel()->select(
            window.model().index(window.model().row_of(frame), 0),
            QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    REQUIRE(window.remove_button()->isEnabled());
    window.remove_button()->click();
    REQUIRE(window.count() == 3);
    CHECK(paths_in_review(window) == QStringList{every[0], every[2], every[4]});
    CHECK(window.message()->text().startsWith(
        QStringLiteral("Took 2 frame(s) out of the review; no file was touched.")));
    CHECK(window.message()->text().contains(QStringLiteral("1 rejected")));
    CHECK(all_exist(every));
    // The frame shown was taken out: the next one left is shown; the reference stays.
    CHECK(window.current() == 1);
    CHECK(window.reference() == 0);
    CHECK(window.frame(0).numbers.has_value());
    REQUIRE(wait_until([&] { return ready(window, window.current()); }));

    // A drop of files brings them back, with the mark they had.
    CHECK(drop_on(window, {every[1], every[3]}));
    REQUIRE(window.count() == 5);
    CHECK(window.frame(3).path == every[1]);
    CHECK(window.frame(3).rejected);
    CHECK(window.frame(3).numbers.has_value() == false);
    REQUIRE(wait_until([&] { return window.frame(3).numbers.has_value(); }));
    CHECK(window.frame(3).numbers->fwhm == 3.0);

    // A drop that is no file does nothing.
    auto text = std::make_unique<QMimeData>();
    text->setText(QStringLiteral("frame_0.fits"));
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, text.get(), Qt::LeftButton,
                          Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &enter);
    CHECK_FALSE(enter.isAccepted());

    // Clear: every frame out of the review, the files where they were.
    window.clear_button()->click();
    CHECK(window.count() == 0);
    CHECK(window.own_list());
    CHECK(window.message()->text().startsWith(
        QStringLiteral("Took the 5 frame(s) out of the review; no file was touched.")));
    CHECK_FALSE(window.clear_button()->isEnabled());
    CHECK(all_exist(every));
    CHECK(QFileInfo::exists(text_of(night / "b" / "notes.txt")));
    // Cancelled dialogs add nothing.
    requests.answer.paths.clear();
    window.add_files_button()->click();
    window.add_folder_button()->click();
    CHECK(window.count() == 0);
}

TEST_CASE("Frame Review: a window's list and the review's own list, and the rule between them",
          "[frame_review]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_two_lists"));
    const QStringList lights = write_frames(settings.directory / "lights", 4);
    const QStringList others = write_frames(settings.directory / "others", 2);
    // The others are frame_0 and frame_1 of another folder.
    QThreadPool pool;
    Log log;
    FrameReviewWindow review(nullptr);
    // The main window's way: each request goes through the rule.
    FrameReviews::instance().set_handler(
        [&review](const FrameReviewRequest& request) { review.request(request); });
    struct Reset {
        ~Reset() { FrameReviews::instance().set_handler({}); }
    } reset;
    starbench::app::IntegrationWindow integration(pool, log);
    integration.add_files(lights);
    auto* buttons = integration.findChild<FrameReviewButtons*>();
    REQUIRE(buttons != nullptr);

    SECTION("Review... of a window while the own list holds marks asks first") {
        review.add_frames(others);
        REQUIRE(review.count() == 2);
        review.set_rejected(1, true);
        buttons->review_button()->click();
        // Asked; nothing changed yet.
        CHECK(review.question() == FrameReviewWindow::Question::replace);
        CHECK(review.own_list());
        CHECK(review.count() == 2);
        CHECK(review.message()->text().startsWith(
            QStringLiteral("Show the 4 frame(s) of Integration in place of the review's own "
                           "list? Its 2 frame(s), 1 of them rejected,")));
        // Frames are not added or taken out while the question waits.
        CHECK_FALSE(review.add_files_button()->isEnabled());
        CHECK_FALSE(review.clear_button()->isEnabled());
        review.keep_button()->click();
        CHECK(review.question() == FrameReviewWindow::Question::none);
        CHECK(review.own_list());
        CHECK(paths_in_review(review) == others);
        CHECK(review.frame(1).rejected);
        CHECK(review.message()->text().startsWith(QStringLiteral("The review keeps its own list")));
        CHECK(review.add_files_button()->isEnabled());
        CHECK(review.clear_button()->isEnabled());

        // Asked again and replaced: the window's list, with Leave Out in it.
        buttons->review_button()->click();
        REQUIRE(review.question() == FrameReviewWindow::Question::replace);
        review.replace_button()->click();
        CHECK_FALSE(review.own_list());
        CHECK(paths_in_review(review) == lights);
        CHECK(review.leave_out_button()->isVisibleTo(&review));
        CHECK(review.source_line()->text().startsWith(QStringLiteral("The list of Integration:")));
        // The own list's marks are kept for the session: added again, they come back.
        review.clear_frames();
        review.add_frames(others);
        CHECK(review.frame(1).rejected);
    }
    SECTION("An own list without marks gives way to a window's list, and says so") {
        review.add_frames(others);
        REQUIRE(review.count() == 2);
        buttons->review_button()->click();
        CHECK(review.question() == FrameReviewWindow::Question::none);
        CHECK(paths_in_review(review) == lights);
        CHECK(review.message()->text() ==
              QStringLiteral("4 frame(s) of Integration, in place of the review's own list, "
                             "which had no rejected frame."));
    }
    SECTION("Frames added by hand to the review of a window's list ask first") {
        buttons->review_button()->click();
        REQUIRE_FALSE(review.own_list());
        review.set_rejected(2, true);
        // Asked; Cancel adds nothing and keeps the window's list.
        review.add_frames(others);
        REQUIRE(review.question() == FrameReviewWindow::Question::add);
        CHECK(review.message()->text().startsWith(
            QStringLiteral("Add 2 frame(s) to the review? It then has a list of its own")));
        review.cancel_add();
        CHECK(review.count() == 4);
        CHECK_FALSE(review.own_list());
        CHECK(review.message()->text() == QStringLiteral("Nothing was added."));
        CHECK(review.add_files_button()->isEnabled());
        // A drop asks too; Add makes the review's own list, the frames and marks staying.
        CHECK(drop_on(review, others));
        REQUIRE(review.question() == FrameReviewWindow::Question::add);
        review.add_confirm_button()->click();
        CHECK(review.own_list());
        CHECK(paths_in_review(review) == lights + others);
        CHECK(review.frame(2).rejected);
        CHECK_FALSE(review.leave_out_button()->isVisibleTo(&review));
        CHECK(review.add_kept_button()->isVisibleTo(&review));
        CHECK(review.source_line()->text().startsWith(QStringLiteral("The review's own list.")));
        // It no longer acts on the window's list, which is as it was.
        CHECK(review.leave_out_in_list() == 0);
        CHECK(integration.frames() == lights);
        for (int row = 0; row < 4; ++row) {
            CHECK(integration.used(row));
        }
    }
    SECTION("Remove Selected keeps the window's list; Clear leaves an empty own list") {
        buttons->review_button()->click();
        review.set_rejected(1, true);
        review.set_rejected(3, true);
        CHECK(review.remove_frames({3}) == 1);
        CHECK_FALSE(review.own_list());
        // Leave Out gives the window only the rejected frames still in the review.
        CHECK(review.leave_out_in_list() == 1);
        CHECK_FALSE(integration.used(1));
        CHECK(integration.used(3));
        buttons->undo_button()->click();
        review.clear_frames();
        CHECK(review.own_list());
        CHECK(review.count() == 0);
        CHECK(integration.frames() == lights);
    }
    SECTION("The File Browser's Review... adds to the own list") {
        review.add_frames({others[0]});
        starbench::app::FileBrowserWindow browser(&settings.store);
        browser.resize(1000, 600);
        browser.show_folder(text_of(settings.directory / "lights"));
        REQUIRE(wait_until([&] { return !browser.reading(); }));
        REQUIRE(browser.review_frames());
        CHECK(review.own_list());
        REQUIRE(review.count() == 5);
        CHECK(review.frame(0).path == others[0]);
    }
    CHECK(all_exist(lights));
    CHECK(all_exist(others));
}

// Not run with the others: the times of the review on frames of a camera's size, written into
// the folder of STARBENCH_REVIEW_BENCH (which must exist). Reports the time to the first
// picture, the frames shown a second while playing as fast as reads allow, and the memory kept.
TEST_CASE("Frame Review timing on large frames", "[.][frame_review_benchmark]") {
    const char* place = std::getenv("STARBENCH_REVIEW_BENCH");
    if (place == nullptr) {
        SKIP("STARBENCH_REVIEW_BENCH is not set");
    }
    const std::filesystem::path folder(place);
    const char* size_text = std::getenv("STARBENCH_REVIEW_BENCH_MP");
    const int megapixels = size_text != nullptr ? std::atoi(size_text) : 24;
    const char* count_text = std::getenv("STARBENCH_REVIEW_BENCH_FRAMES");
    const int count = count_text != nullptr ? std::atoi(count_text) : 24;
    const auto width = static_cast<std::size_t>(
        std::lround(std::sqrt(static_cast<double>(megapixels) * 1e6 * 1.5)));
    const std::size_t height = width * 2 / 3;
    QStringList paths;
    for (int k = 0; k < count; ++k) {
        const auto path =
            folder / ("bench_" + std::to_string(megapixels) + "_" + std::to_string(k) + ".fits");
        if (!std::filesystem::exists(path)) {
            Image image = level_frame(width, height, {0.1F + 0.001F * static_cast<float>(k)},
                                      static_cast<unsigned>(k));
            starbench::save_image(image, path);
        }
        paths << text_of(path);
    }
    FrameReviewWindow window(nullptr);
    window.resize(1400, 900);
    window.show();
    window.set_memory_budget(std::size_t{2} << 30U);
    const auto start = std::chrono::steady_clock::now();
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return ready(window, 0); }, std::chrono::minutes(5)));
    const double first =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    // Playing as fast as the frames are read: a beat whenever the next frame is ready.
    const auto play_start = std::chrono::steady_clock::now();
    int shown = 0;
    window.play();
    while (shown < count - 1) {
        REQUIRE(wait_until(
            [&] {
                const int row = (window.model().row_of(window.current()) + 1) % count;
                return ready(window, window.model().frame_at(row));
            },
            std::chrono::minutes(5)));
        window.play_tick();
        (void)window.view()->rendered();
        ++shown;
    }
    window.pause();
    const double playing =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - play_start).count();
    // Again round: what the cache kept is shown at once.
    const auto again_start = std::chrono::steady_clock::now();
    int again = 0;
    for (int k = 0; k < count; ++k) {
        window.next();
        if (ready(window, window.current())) {
            ++again;
        }
        (void)window.view()->rendered();
    }
    const double again_time =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - again_start).count();
    // At actual pixels: the full frame shown, then the next (read ahead while the first shows).
    const auto full_start = std::chrono::steady_clock::now();
    window.view()->zoom_actual_pixels();
    REQUIRE(wait_until([&] { return window.view()->shows_full(); }, std::chrono::minutes(5)));
    const double full_first =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - full_start).count();
    REQUIRE(wait_until([&] { return window.cache().running() == 0; }, std::chrono::minutes(5)));
    const auto next_start = std::chrono::steady_clock::now();
    window.next();
    REQUIRE(wait_until([&] { return window.view()->shows_full(); }, std::chrono::minutes(5)));
    const double full_next =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - next_start).count();
    std::cout << "frames " << count << " of " << width << " x " << height << "\n"
              << "full frame at actual pixels " << full_first << " s, the next " << full_next
              << " s\n"
              << "first picture " << first << " s\n"
              << "playing from disk " << shown / playing << " frames/s\n"
              << "stepping through kept copies " << count / again_time << " frames/s (" << again
              << " ready)\n"
              << "memory kept " << static_cast<double>(window.cache().memory()) / 1048576.0
              << " MiB of " << static_cast<double>(window.cache().budget()) / 1048576.0 << " MiB\n";
}
