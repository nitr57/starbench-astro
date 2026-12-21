// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "astro_detective.h"
#include "frame_review_view.h"
#include "image_window.h"
#include "star_image_support.h"

#include <starbench/astro_detective.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QPushButton>
#include <QTableView>
#include <QTest>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>

using starbench::detect_changes;
using starbench::Image;
using starbench::app::AstroDetective;
using starbench::app::FrameReviewView;
using starbench::app::ImageWindow;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::star_image;
using starbench::app::test::wait_until;

namespace {

/// Place a new star between the stars on the jittered grid.
void star(Image& field, double x, double y, double fwhm) {
    for (std::size_t j = 0; j < field.height(); ++j) {
        for (std::size_t i = 0; i < field.width(); ++i) {
            const double dx = static_cast<double>(i) + 0.5 - x;
            const double dy = static_cast<double>(j) + 0.5 - y;
            field.at(i, j) += static_cast<float>(
                0.3 * std::exp(-4 * std::log(2.0) * (dx * dx + dy * dy) / (fwhm * fwhm)));
        }
    }
}

} // namespace

TEST_CASE("astro detective: align, match levels and star widths, find both signs",
          "[app][astro_detective]") {
    Image reference = star_image(240, 192, 3.0);
    Image other = star_image(240, 192, 4.0);
    star(reference, 48, 48, 3.0);
    star(other, 144, 120, 4.0);
    reference.at(84, 84) = std::numeric_limits<float>::quiet_NaN();

    Image shifted(240, 192, 1);
    for (std::size_t y = 2; y < shifted.height(); ++y) {
        for (std::size_t x = 3; x < shifted.width(); ++x) {
            shifted.at(x, y) = 0.8F * other.at(x - 3, y - 2) + 0.02F;
        }
    }
    const auto result = detect_changes(reference, shifted);
    CHECK(result.pairs > 30);
    CHECK(result.rms_residual < 0.2);
    CHECK(std::abs(result.fwhm - 4.0) < 0.2);
    // The wider Gaussian has (4/3)^2 times the flux before the gain of 0.8.
    CHECK(std::abs(result.gain - 9.0 / (16 * 0.8)) < 0.05);
    CHECK(std::abs(result.offset - (0.1 - result.gain * 0.1)) < 0.005);
    CHECK(std::isnan(result.difference.at(84, 84)));
    CHECK(std::isnan(result.difference.at(239, 100)));
    CHECK(result.difference.at(48, 48) < -0.1F);
    CHECK(result.difference.at(144, 120) > 0.1F);
    const auto found = [&](double x, double y, int sign) {
        return std::ranges::any_of(result.candidates, [&](const auto& candidate) {
            return std::hypot(candidate.x - x, candidate.y - y) < 0.5 &&
                   sign * candidate.change > 0 && candidate.significance >= 5;
        });
    };
    CHECK(found(48, 48, -1));
    CHECK(found(144, 120, 1));
    REQUIRE(result.candidates.size() == 2);
    // The two injected stars have equal peaks after matching. Neither direction should
    // be penalised for having the sharper point spread function before convolution.
    CHECK(result.candidates[1].significance > 0.8 * result.candidates[0].significance);
}

TEST_CASE("astro detective: unchanged stars, invalid input and cancellation",
          "[app][astro_detective]") {
    const auto field = star_image(240, 192);
    const auto result = detect_changes(field, field);
    CHECK(result.candidates.empty());
    CHECK(std::abs(result.gain - 1) < 1e-6);
    CHECK(std::abs(result.difference.at(110, 97)) < 1e-6F);
    CHECK_THROWS_AS(detect_changes(field, Image(240, 192, 1)), starbench::ProcessError);
    CHECK_THROWS_AS(detect_changes(field, field, -1), starbench::ParameterError);
    auto mosaic = field;
    mosaic.metadata().keywords.push_back({"BAYERPAT", "RGGB", {}});
    CHECK_THROWS_AS(detect_changes(field, mosaic), starbench::ProcessError);
    std::atomic<bool> stop{true};
    starbench::ExecutionContext context;
    context.cancel = &stop;
    CHECK_THROWS_AS(detect_changes(field, field, 5, context), starbench::ProcessCancelled);
}

TEST_CASE("astro detective: a marked result and a separate difference without marks",
          "[app][astro_detective]") {
    SessionEnvironment environment;
    Image original = star_image(240, 192);
    Image changed = original;
    star(changed, 48, 48, 3.0);
    ImageWindow reference(environment.session(original, QStringLiteral("ref")).release());
    auto comparison = std::make_unique<ImageWindow>(
        environment.session(std::move(changed), QStringLiteral("new")).release());
    std::shared_ptr<Image> published;
    AstroDetective window(environment.pool, [&](std::shared_ptr<Image> image, QString) {
        published = std::move(image);
    });
    window.resize(980, 660);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* search = window.findChild<QPushButton*>(QStringLiteral("search"));
    auto* open = window.findChild<QPushButton*>(QStringLiteral("open_difference"));
    auto* table = window.findChild<QTableView*>(QStringLiteral("candidates"));
    auto* view = window.findChild<FrameReviewView*>();
    REQUIRE(search);
    REQUIRE(open);
    REQUIRE(table);
    REQUIRE(view);
    CHECK_FALSE(search->isEnabled());
    window.set_windows({&reference, comparison.get()}, &reference);
    REQUIRE(search->isEnabled());
    search->click();
    REQUIRE(wait_until([&] { return !window.running(); }));
    REQUIRE(window.result());
    REQUIRE(table->model()->rowCount() == 1);
    table->setCurrentIndex(table->model()->index(0, 0));
    CHECK(std::abs(view->centre().x() - 48.0) < 0.5);
    auto header = reference.session().document().metadata();
    starbench::write_world_coordinates(header, starbench::WorldCoordinates::from_pointing(
                                                   {148.9, 69.1}, 240, 192, 2.0, 15.0, false));
    REQUIRE(reference.session().set_metadata(&window, header, QStringLiteral("Solve"),
                                             QStringLiteral("Solved")));
    REQUIRE(wait_until([&] { return !reference.session().busy(); }));
    open->click();
    REQUIRE(wait_until([&] { return published != nullptr; }));
    CHECK(starbench::read_world_coordinates(published->metadata()).solution.has_value());
    REQUIRE(reference.session().undo(&window));
    REQUIRE(wait_until([&] { return !reference.session().busy(); }));
    published.reset();
    open->click();
    REQUIRE(wait_until([&] { return published != nullptr; }));
    CHECK_FALSE(starbench::read_world_coordinates(published->metadata()).solution.has_value());
    CHECK(published->at(48, 48) > 0.2F);
    CHECK(published.get() != &window.result()->difference);
    CHECK(reference.session().image()->at(48, 48) == original.at(48, 48));
    comparison.reset();
    CHECK_FALSE(window.result());
    CHECK_FALSE(open->isEnabled());
    CHECK(view->picture().empty());
}
