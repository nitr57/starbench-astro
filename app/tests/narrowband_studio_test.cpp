// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "channel_dialog.h"
#include "image_window.h"
#include "narrowband_studio.h"

#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <algorithm>
#include <memory>

using starbench::Image;
using starbench::app::ChannelResult;
using starbench::app::ImageWindow;
using starbench::app::NarrowbandStudio;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

Image flat(float level, std::size_t channels = 1) {
    Image result(16, 12, channels);
    for (std::size_t c = 0; c < channels; ++c)
        std::ranges::fill(result.plane(c), level);
    return result;
}

template <typename T> T& child(QWidget& widget, const char* name) {
    auto* found = widget.findChild<T*>(QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return *found;
}

} // namespace

TEST_CASE("Narrowband Studio compares registered lines and keeps stars editable",
          "[app][narrowband-studio]") {
    SessionEnvironment env;
    Image hydrogen = flat(0.5F);
    hydrogen.metadata().keywords.push_back({"FILTER", "Ha", ""});
    ImageWindow ha(env.session(std::move(hydrogen), QStringLiteral("stack.fits")).release());
    ImageWindow oxygen(env.session(flat(0.25F), QStringLiteral("stack_OIII.fits")).release());
    ImageWindow sulphur(env.session(flat(0.375F), QStringLiteral("stack_SII.fits")).release());
    Image solved = flat(0.125F, 3);
    starbench::write_world_coordinates(
        solved.metadata(),
        starbench::WorldCoordinates::from_pointing({148.9, 69.1}, 16, 12, 2.0, 15.0, false));
    ImageWindow stars(env.session(std::move(solved), QStringLiteral("stars.fits")).release());
    ChannelResult made;
    NarrowbandStudio studio(env.pool, [&](ChannelResult value) { made = std::move(value); });
    studio.set_open_images({&ha, &oxygen, &sulphur, &stars});
    REQUIRE(wait_until([&] { return !studio.preview_image(4).isNull(); }));
    CHECK(studio.preview_image(0) == studio.preview_image(1));
    CHECK(studio.preview_image(0) != studio.preview_image(2));
    REQUIRE(studio.apply());
    CHECK_FALSE(studio.apply());
    REQUIRE(wait_until([&] { return made.document != nullptr; }));
    CHECK(made.name == QStringLiteral("SHO"));
    const auto& image = *made.document->rendition.image;
    CHECK(image.plane(0)[0] == 0.375F);
    CHECK(image.plane(1)[0] == 0.5F);
    CHECK(image.plane(2)[0] == 0.25F);

    // HOO does not require sulphur. A missing line must clear the old SHO thumbnail.
    studio.set_open_images({&oxygen, &stars, &ha});
    CHECK_FALSE(studio.apply());
    CHECK(studio.preview_image(1).isNull());
    child<QAbstractButton>(studio, "preset_3").click();
    child<QCheckBox>(studio, "normalise_lines").setChecked(true);
    child<QComboBox>(studio, "line_image_3").setCurrentIndex(1);
    child<QDoubleSpinBox>(studio, "line_strength_0").setValue(0.5);
    made = {};
    REQUIRE(studio.apply());
    REQUIRE(wait_until([&] { return made.document != nullptr; }));
    const auto& document = *made.document->document;
    REQUIRE(document.layer_count() == 2);
    CHECK(starbench::read_world_coordinates(document.metadata()).solution.has_value());
    CHECK(document.layer_at(1).blend_mode() == starbench::BlendMode::add);
    CHECK(document.history_position() == 0);
    CHECK(made.document->rendition.image->plane(0)[0] == 0.25F);
    CHECK(made.document->rendition.image->plane(1)[0] == 0.375F);
    CHECK(ha.session().image()->plane(0)[0] == 0.5F);

    auto coarse = flat(0.25F);
    starbench::write_world_coordinates(
        coarse.metadata(),
        starbench::WorldCoordinates::from_pointing({148.9, 69.1}, 16, 12, 8.0, 15.0, false));
    ImageWindow coarse_line(
        env.session(std::move(coarse), QStringLiteral("second.fits")).release());
    studio.set_open_images({&ha, &oxygen, &stars, &coarse_line});
    child<QComboBox>(studio, "line_image_0").setCurrentIndex(3);
    CHECK_FALSE(studio.apply());
    CHECK(studio.preview_image(0).isNull());
    child<QComboBox>(studio, "line_image_0").setCurrentIndex(1);

    ImageWindow wrong(env.session(Image(17, 12, 3)).release());
    studio.set_open_images({&ha, &oxygen, &wrong});
    child<QComboBox>(studio, "line_image_3").setCurrentIndex(1);
    CHECK_FALSE(studio.apply());
    CHECK(studio.preview_image(0).isNull());
}

TEST_CASE("Narrowband Studio wheel, palette exchange and atomic rejection",
          "[app][narrowband-studio]") {
    QThreadPool pool;
    NarrowbandStudio studio(pool, [](ChannelResult) {});
    const auto original = studio.palette_json();
    auto& wheel = child<QWidget>(studio, "line_wheel_0");
    QTest::mouseClick(&wheel, Qt::LeftButton, {}, QPoint(wheel.width() / 2, wheel.height() / 2));
    CHECK(studio.colours()[0].saturation == 0.0);
    QTest::mouseClick(&wheel, Qt::LeftButton, {}, QPoint(wheel.width() / 2, 1));
    CHECK(studio.colours()[0].hue == 90.0);
    CHECK(studio.colours()[0].saturation == 1.0);
    child<QCheckBox>(studio, "normalise_lines").setChecked(true);
    const auto changed = studio.palette_json();
    REQUIRE(changed != original);
    REQUIRE(studio.load_palette(original));
    CHECK(studio.palette_json() == original);
    REQUIRE(studio.load_palette(changed));
    CHECK(studio.palette_json() == changed);
    auto malformed = QJsonDocument::fromJson(original).object();
    malformed.remove(QStringLiteral("sii"));
    CHECK_FALSE(studio.load_palette(QJsonDocument(malformed).toJson()));
    CHECK_FALSE(studio.load_palette(QByteArray(20000, 'x')));
    CHECK(studio.palette_json() == changed);
}

TEST_CASE("Narrowband Studio clears a closed line while its preview is pending",
          "[app][narrowband-studio]") {
    SessionEnvironment env;
    ImageWindow ha(env.session(flat(0.5F), QStringLiteral("stack_Ha.fits")).release());
    NarrowbandStudio studio(env.pool, [](ChannelResult) {});
    child<QAbstractButton>(studio, "preset_3").click();
    auto& box = child<QComboBox>(studio, "line_image_1");
    {
        ImageWindow oxygen(env.session(flat(0.25F), QStringLiteral("stack_OIII.fits")).release());
        studio.set_open_images({&ha, &oxygen});
        REQUIRE(box.currentIndex() > 0);
    }
    REQUIRE(wait_until([&] { return box.count() == 2; }));
    CHECK(box.currentIndex() == 0);
    CHECK_FALSE(studio.apply());
    CHECK(studio.preview_image(0).isNull());
}

TEST_CASE("Narrowband Studio removes absolute calibration from a rescaled line",
          "[app][narrowband-studio]") {
    SessionEnvironment env;
    Image hydrogen = flat(0.5F);
    hydrogen.metadata().keywords.push_back({"FILTER", "Ha", {}});
    hydrogen.metadata().keywords.push_back({"FLUXCAL", "ABSOLUTE", {}});
    hydrogen.metadata().keywords.push_back({"BUNIT", "Jy/arcsec**2", {}});
    ImageWindow ha(env.session(std::move(hydrogen), QStringLiteral("Ha.fits")).release());
    ChannelResult made;
    NarrowbandStudio studio(env.pool, [&](ChannelResult value) { made = std::move(value); });
    studio.set_open_images({&ha});
    child<QDoubleSpinBox>(studio, "line_strength_1").setValue(0);
    child<QDoubleSpinBox>(studio, "line_strength_2").setValue(0);
    child<QDoubleSpinBox>(studio, "line_saturation_0").setValue(0);
    child<QDoubleSpinBox>(studio, "line_strength_0").setValue(0.5);
    REQUIRE(studio.apply());
    REQUIRE(wait_until([&] { return made.document != nullptr; }));
    CHECK(made.document->rendition.image->plane(0)[0] == 0.25F);
    CHECK_FALSE(
        std::ranges::any_of(made.document->document->metadata().keywords, [](const auto& k) {
            return k.name == "FLUXCAL" || k.name == "BUNIT";
        }));
}
