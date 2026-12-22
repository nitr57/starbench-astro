// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "file_io.h"
#include "observation_tools.h"
#include "stack_analysis.h"
#include "test_support.h"

#include <starbench/stack_analysis.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QDoubleSpinBox>
#include <QListWidget>
#include <QPushButton>
#include <QTemporaryDir>

#include <cmath>
#include <limits>

using starbench::analyse_stack;
using starbench::CometTrack;
using starbench::ExecutionContext;
using starbench::FrameIO;
using starbench::Image;
using starbench::ProcessError;
using starbench::app::StackAnalysis;

namespace {

struct Lights {
    FrameIO io;
    std::vector<std::filesystem::path> paths;

    void add(Image image) {
        paths.emplace_back(std::to_string(paths.size()) + ".fits");
        io.images[paths.back()] = {std::make_shared<const Image>(std::move(image)), {}};
    }
};

} // namespace

TEST_CASE("stack analysis: interleaving, missing samples and the signed difference",
          "[app][stack_analysis]") {
    Lights frames;
    for (const float v : {1.0F, 2.0F, 3.0F, 4.0F, 5.0F}) {
        Image image(8, 6, 3);
        image.at(0, 0) = v;
        image.at(4, 2, 1) = v == 1 ? std::numeric_limits<float>::quiet_NaN() : v;
        image.at(5, 2, 2) = v == 4 ? 4.0F : 0.0F;
        image.at(7, 5, 0) = std::numeric_limits<float>::quiet_NaN();
        frames.add(std::move(image));
    }
    for (const auto& path : frames.paths) {
        frames.io.images.at(path).metadata.keywords.push_back({"EXPTIME", 30.0, {}});
    }
    const auto split = analyse_stack(frames.paths, {}, {}, frames.io);
    CHECK(starbench::app::exposure_seconds(split.first.metadata()) == 90);
    CHECK(starbench::app::exposure_seconds(split.second.metadata()) == 60);
    CHECK_FALSE(starbench::app::exposure_seconds(split.result.metadata()));
    CHECK(split.first.at(0, 0) == 3.0F);
    CHECK(split.second.at(0, 0) == 3.0F);
    CHECK(split.first.at(4, 2, 1) == 4.0F);
    CHECK(split.result.at(4, 2, 1) == 1.0F);
    CHECK(split.result.at(5, 2, 2) == -2.0F);
    CHECK(std::isnan(split.result.at(7, 5)));
    CHECK(split.rms == std::sqrt(5.0 / 143.0));
}

TEST_CASE("stack analysis: a comet crosses a star without doubling the star",
          "[app][stack_analysis]") {
    Lights frames;
    for (std::size_t k = 0; k < 5; ++k) {
        Image image(11, 9, 1);
        std::ranges::fill(image.samples(), 0.125F);
        image.at(5, 4) = 0.5F;
        image.at(1 + 2 * k, 6 - k) += 0.25F;
        if (k == 1) {
            image.at(3, 5) = std::numeric_limits<float>::quiet_NaN();
        }
        frames.add(std::move(image));
    }
    const auto stack = analyse_stack(frames.paths, CometTrack{1, 6, 9, 2}, {}, frames.io);
    CHECK(stack.first.at(5, 4) == 0.5F);
    CHECK(stack.second.at(5, 4) == 0.25F);
    CHECK(stack.result.at(5, 4) == 0.75F);
    CHECK(stack.result.at(1, 6) == 0.125F);
    CHECK(stack.result.at(10, 8) == 0.125F);
}

TEST_CASE("stack analysis: subpixel motion uses the mid-track grid", "[app][stack_analysis]") {
    Lights frames;
    for (std::size_t k = 0; k < 4; ++k) {
        Image image(10, 5, 1);
        image.at(2 + k, 1) = 1.0F;
        frames.add(std::move(image));
    }
    const auto stack = analyse_stack(frames.paths, CometTrack{2, 1, 5, 1}, {}, frames.io);
    CHECK(stack.second.at(3, 1) == 0.5F);
    CHECK(stack.second.at(4, 1) == 0.5F);
    CHECK(stack.second.at(2, 1) == 0.0F);
}

TEST_CASE("stack analysis: positions half a pixel further on both ends give the same images",
          "[app][stack_analysis]") {
    Lights frames;
    for (std::size_t k = 0; k < 4; ++k) {
        Image image(12, 9, 1);
        image.at(6, 4) = 0.5F;
        image.at(2 + 2 * k, 6 - k) += 0.25F;
        frames.add(std::move(image));
    }
    const auto from_centre = analyse_stack(frames.paths, CometTrack{2, 6, 8, 3}, {}, frames.io);
    const auto from_edge =
        analyse_stack(frames.paths, CometTrack{2.5, 6.5, 8.5, 3.5}, {}, frames.io);
    CHECK(starbench::test::identical(from_centre.first, from_edge.first));
    CHECK(starbench::test::identical(from_centre.second, from_edge.second));
    CHECK(starbench::test::identical(from_centre.result, from_edge.result));
}

TEST_CASE("stack analysis: integral comet shifts ignore missing neighbours",
          "[app][stack_analysis]") {
    Lights frames;
    for (std::size_t k = 0; k < 7; ++k) {
        Image image(7, 3, 1);
        image.at(k, 1) = k < 3 ? 0.1F : 0.5F;
        if (k == 4) {
            image.at(3, 1) = std::numeric_limits<float>::quiet_NaN();
        }
        frames.add(std::move(image));
    }
    const auto stack = analyse_stack(frames.paths, CometTrack{0, 1, 6, 1}, {}, frames.io);
    CHECK(stack.second.at(3, 1) == 0.5F);
}

TEST_CASE("stack analysis: invalid inputs and cancelled stacks", "[app][stack_analysis]") {
    Lights frames;
    frames.add(Image(5, 5, 1));
    CHECK_THROWS_AS(analyse_stack(frames.paths, {}, {}, frames.io), ProcessError);
    frames.add(Image(5, 5, 1));
    const CometTrack track{0, 0, 2, 2};
    CHECK_THROWS_AS(analyse_stack(frames.paths, track, {}, frames.io), ProcessError);
    frames.add(Image(5, 5, 1));
    CHECK_THROWS_AS(analyse_stack(frames.paths, CometTrack{0, 0, 5, 0}, {}, frames.io),
                    ProcessError);
    std::atomic<bool> stop = false;
    ExecutionContext context;
    context.cancel = &stop;
    context.progress = [&](double value) { stop.store(value >= 0.45); };
    CHECK_THROWS_AS(analyse_stack(frames.paths, track, context, frames.io),
                    starbench::ProcessCancelled);
    frames.add(Image(5, 4, 1));
    CHECK_THROWS_AS(analyse_stack(frames.paths, {}, {}, frames.io), ProcessError);
}

TEST_CASE("stack analysis: the tools publish three new images without replacing the lights",
          "[app][stack_analysis]") {
    using namespace starbench::app::test;
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    FileRequests picker;
    for (int i = 0; i < 3; ++i) {
        const auto path = directory.filePath(QStringLiteral("%1.fits").arg(i));
        Image image(5, 5, 1);
        image.at(static_cast<std::size_t>(i), 0) = 0.5F;
        starbench::save_image(image, starbench::app::to_path(path));
        picker.answer.paths.push_back(path);
    }
    picker.answer.paths.push_back(picker.answer.paths.front());
    QThreadPool pool;
    for (bool comet : {false, true}) {
        std::vector<std::shared_ptr<Image>> results;
        StackAnalysis window(comet, pool, [&](std::shared_ptr<Image> image, QString) {
            results.push_back(std::move(image));
        });
        auto* add = window.findChild<QPushButton*>(QStringLiteral("add_files"));
        auto* run = window.findChild<QPushButton*>(QStringLiteral("stack"));
        auto* list = window.findChild<QListWidget*>(QStringLiteral("frames"));
        REQUIRE(add);
        REQUIRE(run);
        REQUIRE(list);
        CHECK_FALSE(run->isEnabled());
        add->click();
        REQUIRE(list->count() == 3);
        if (comet) {
            CHECK_FALSE(run->isEnabled());
            auto* x = window.findChild<QDoubleSpinBox*>(QStringLiteral("endpoint_2"));
            REQUIRE(x);
            x->setValue(2);
        }
        REQUIRE(run->isEnabled());
        run->click();
        REQUIRE(wait_until([&] { return run->isEnabled(); }));
        REQUIRE(results.size() == 3);
        CHECK(results.back()->at(1, 0) == (comet ? 0.5F : -0.5F));
    }
}

TEST_CASE("stack analysis: reject different sky fields on the same pixel grid",
          "[app][stack_analysis]") {
    Lights frames;
    for (const double ra : {148.0, 149.0}) {
        frames.add(Image(32, 32, 1));
        starbench::write_world_coordinates(
            frames.io.images.at(frames.paths.back()).metadata,
            starbench::WorldCoordinates::from_pointing({ra, 69.1}, 32, 32, 2.0, 0.0, false));
    }
    CHECK_THROWS_AS(analyse_stack(frames.paths, {}, {}, frames.io), ProcessError);
}

TEST_CASE("stack analysis: reject two names for one registered light", "[app][stack_analysis]") {
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto first = starbench::app::to_path(directory.filePath(QStringLiteral("a.fits")));
    const auto second = starbench::app::to_path(directory.filePath(QStringLiteral("b.fits")));
    starbench::save_image(Image(8, 8, 1), first);
    std::error_code error;
    std::filesystem::create_hard_link(first, second, error);
    if (error)
        SKIP("Temporary directory does not support hard links");
    const std::vector<std::filesystem::path> pair{first, second};
    CHECK_THROWS_AS(analyse_stack(pair, {}), ProcessError);
}
