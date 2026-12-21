// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "channel_matching.h"
#include "image_window.h"
#include "star_field_support.h"

#include <starbench/channel_matching.h>
#include <starbench/star_field.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPushButton>

#include <algorithm>
#include <limits>

using starbench::Image;
using starbench::app::ChannelMatching;
using starbench::app::ImageWindow;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

Image exposure(float gain) {
    Image image(32, 16, 3);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        auto samples = image.plane(channel);
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = gain * static_cast<float>(1 + i % 16) / 32.0F;
    }
    return image;
}

} // namespace

TEST_CASE("HDR Composition fits exposures, blends colours together and retains core detail",
          "[app][channel-matching]") {
    Image longer = exposure(1.0F);
    Image shorter = exposure(0.25F);
    longer.plane(0)[0] = 1.0F;
    longer.plane(0)[1] = 1.0F;
    longer.plane(0)[2] = 0.75F;
    shorter.plane(0)[0] = 0.75F;
    shorter.plane(0)[1] = 0.625F;
    for (std::size_t i = 0; i < 3; ++i) {
        longer.plane(1)[i] = 0.625F;
        shorter.plane(1)[i] = 0.25F;
    }
    shorter.plane(2)[3] = std::numeric_limits<float>::quiet_NaN();
    longer.plane(2)[4] = std::numeric_limits<float>::quiet_NaN();
    const auto combined =
        starbench::compose_hdr({longer, "long"}, {shorter, "short"}, 0.625, 0.875);
    CHECK(combined.fit.channels[0].scale == Catch::Approx(0.25));
    CHECK(combined.image.plane(0)[0] == 0.75F);
    CHECK(combined.image.plane(0)[1] == 0.625F);
    CHECK(combined.image.plane(1)[0] == 0.25F);
    CHECK(combined.image.plane(1)[2] == Catch::Approx(0.5 * (0.25 * 0.625 + 0.25)));
    CHECK(combined.image.plane(2)[3] == Catch::Approx(0.25 * longer.plane(2)[3]));
    CHECK(combined.image.plane(2)[4] == shorter.plane(2)[4]);
    CHECK_THROWS_AS(starbench::compose_hdr({longer, "A"}, {shorter, "B"}, 0.9, 0.8),
                    starbench::ProcessError);

    SessionEnvironment env;
    ImageWindow first(env.session(std::move(longer), QStringLiteral("long.fits")).release());
    ImageWindow second(env.session(std::move(shorter), QStringLiteral("short.fits")).release());
    std::shared_ptr<Image> result;
    ChannelMatching window(true, env.pool, [&](auto image, const QString&) { result = image; });
    window.set_windows({&first, &second}, &first);
    auto* box = window.findChild<QComboBox*>(QStringLiteral("short_image"));
    auto* make = window.findChild<QPushButton*>(QStringLiteral("create_image"));
    auto* start = window.findChild<QDoubleSpinBox*>(QStringLiteral("blend_start"));
    REQUIRE(box);
    REQUIRE(make);
    REQUIRE(start);
    box->setCurrentIndex(1);
    CHECK_FALSE(make->isEnabled());
    box->setCurrentIndex(2);
    start->setValue(0.98);
    CHECK_FALSE(make->isEnabled());
    start->setValue(0.7);
    REQUIRE(make->isEnabled());
    make->click();
    REQUIRE(wait_until([&] { return result != nullptr; }));
    CHECK(result->plane(0)[0] == 0.75F);
    CHECK(first.session().image()->plane(0)[0] == 1.0F);
}

TEST_CASE("PSF Matching equalises the narrower star profiles and keeps the widest intact",
          "[app][channel-matching]") {
    Image rgb(320, 240, 3);
    const auto stars = starbench::test::star_field(320, 240, 90, 313, 0.0, 1.5, 6.0);
    for (std::size_t c = 0; c < 3; ++c) {
        starbench::test::FrameSettings settings;
        settings.fwhm = 2.6 + static_cast<double>(c);
        const auto channel = starbench::test::render_frame(stars, settings);
        std::ranges::copy(channel.plane(0), rgb.plane(c).begin());
    }
    rgb.metadata().display_function.emplace();
    rgb.metadata().keywords.push_back({"NOISE00", 0.02, {}});
    const Image blank(32, 32, 3);
    CHECK_THROWS_AS(starbench::match_channel_psfs({blank, "blank"}), starbench::ProcessError);
    SessionEnvironment env;
    ImageWindow source(env.session(std::move(rgb)).release());
    std::shared_ptr<Image> output;
    ChannelMatching window(false, env.pool, [&](auto image, const QString&) { output = image; });
    window.set_windows({&source}, &source);
    auto* make = window.findChild<QPushButton*>(QStringLiteral("create_image"));
    REQUIRE(make);
    REQUIRE(make->isEnabled());
    make->click();
    REQUIRE(wait_until([&] { return make->isEnabled(); }));
    REQUIRE(output);
    CHECK_FALSE(output->metadata().display_function);
    CHECK_FALSE(std::ranges::any_of(output->metadata().keywords,
                                    [](const auto& k) { return k.name == "NOISE00"; }));
    CHECK(std::ranges::equal(output->plane(2), source.session().image()->plane(2)));
    for (std::size_t c = 0; c < 3; ++c) {
        Image mono(320, 240, 1);
        std::ranges::copy(output->plane(c), mono.plane(0).begin());
        const auto field = starbench::summarise_star_field(starbench::measure_stars(mono));
        CHECK(field.fwhm.median == Catch::Approx(4.6).margin(0.15));
    }
}

TEST_CASE("HDR Composition drops a closed short exposure", "[app][channel-matching]") {
    SessionEnvironment env;
    ImageWindow first(env.session(exposure(1.0F)).release());
    ChannelMatching window(true, env.pool, [](auto, const QString&) {});
    auto* box = window.findChild<QComboBox*>(QStringLiteral("short_image"));
    auto* make = window.findChild<QPushButton*>(QStringLiteral("create_image"));
    REQUIRE(box);
    REQUIRE(make);
    {
        ImageWindow second(env.session(exposure(0.25F)).release());
        window.set_windows({&first, &second}, &first);
        box->setCurrentIndex(2);
        REQUIRE(make->isEnabled());
    }
    REQUIRE(wait_until([&] { return box->count() == 2; }));
    CHECK(box->currentIndex() == 0);
    CHECK_FALSE(make->isEnabled());
}

TEST_CASE("HDR Composition never replaces a closed or cleared source with the active image",
          "[app][channel-matching]") {
    SessionEnvironment env;
    ImageWindow short_frame(env.session(exposure(0.25F)).release());
    ImageWindow unrelated(env.session(exposure(0.5F)).release());
    ChannelMatching window(true, env.pool, [](auto, const QString&) {});
    auto* source = window.findChild<QComboBox*>(QStringLiteral("source_image"));
    auto* other = window.findChild<QComboBox*>(QStringLiteral("short_image"));
    auto* make = window.findChild<QPushButton*>(QStringLiteral("create_image"));
    REQUIRE(source);
    REQUIRE(other);
    REQUIRE(make);
    {
        ImageWindow first(env.session(exposure(1.0F)).release());
        window.set_windows({&first, &short_frame, &unrelated}, &first);
        other->setCurrentIndex(2);
        REQUIRE(make->isEnabled());
        source->setCurrentIndex(0);
        window.set_windows({&first, &short_frame, &unrelated}, &unrelated);
        CHECK_FALSE(make->isEnabled());
        source->setCurrentIndex(1);
    }
    window.set_windows({&short_frame, &unrelated}, &unrelated);
    CHECK(source->currentIndex() == 0);
    CHECK_FALSE(make->isEnabled());
}

TEST_CASE("HDR Composition refuses undeveloped mosaics and conflicting sky coordinates",
          "[app][channel-matching]") {
    Image raw(32, 16, 1);
    raw.metadata().keywords.push_back({"BAYERPAT", "RGGB", {}});
    CHECK_THROWS_AS(starbench::compose_hdr({raw, "A"}, {raw, "B"}, 0.7, 0.9),
                    starbench::ProcessError);
    auto a = exposure(1.0F);
    auto b = exposure(0.25F);
    starbench::write_world_coordinates(a.metadata(), starbench::WorldCoordinates::from_pointing(
                                                         {148.9, 69.1}, 32, 16, 2.0, 15.0, false));
    starbench::write_world_coordinates(b.metadata(), starbench::WorldCoordinates::from_pointing(
                                                         {149.9, 69.1}, 32, 16, 2.0, 15.0, false));
    CHECK_THROWS_AS(starbench::compose_hdr({a, "A"}, {b, "B"}, 0.7, 0.9), starbench::ProcessError);
}
