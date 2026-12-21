// SPDX-License-Identifier: GPL-3.0-or-later

// The window of Add Narrowband: the source among the open images, the problems of images that do
// not fit, the preview and the step that keeps the source's name, undo, and the place of the
// process in the catalogue.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "process_window.h"
#include "style.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/narrowband_colour.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>

using starbench::Image;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

/// A one-channel image: one channel of a test image, kept within 0 to 1.
Image mono(std::size_t width, std::size_t height, unsigned seed) {
    const Image full = starbench::app::test::linear_image(width, height, 3, seed);
    Image image(width, height, 1);
    const auto plane = full.plane(seed % 3);
    std::transform(plane.begin(), plane.end(), image.plane(0).begin(),
                   [](float sample) { return std::clamp(sample, 0.0F, 1.0F); });
    return image;
}

ImageWindow* window_named(const MainWindow& window, const QString& name) {
    for (ImageWindow* image_window : window.image_windows()) {
        if (image_window->session().name() == name) {
            return image_window;
        }
    }
    return nullptr;
}

/// Chooses the open image of that name in the row of the source.
void choose_source(const ProcessWindow& process_window, const QString& name) {
    auto* box = process_window.findChild<QComboBox*>(
        QString::fromLatin1(starbench::add_narrowband_source_parameter));
    REQUIRE(box != nullptr);
    box->showPopup();
    box->hidePopup();
    const int index = box->findData(name);
    REQUIRE(index >= 0);
    box->setCurrentIndex(index);
}

} // namespace

TEST_CASE("add narrowband: the window reads its source among the open images",
          "[app][add_narrowband]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_add_narrowband_window");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("app_add_narrowband_window"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    Image colour = starbench::app::test::linear_image(64, 48, 3, 5);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const Image line = mono(64, 48, 7);
    starbench::save_image(colour, directory / "M42.fits");
    starbench::save_image(line, directory / "M42_Ha.fits");
    starbench::save_image(mono(40, 30, 8), directory / "small.fits");
    window.open_files({file_name(directory / "M42_Ha.fits"), file_name(directory / "small.fits"),
                       file_name(directory / "M42.fits")});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    const Image original = starbench::load_image(directory / "M42.fits");
    ImageWindow* target = window_named(window, QStringLiteral("M42"));
    REQUIRE(target != nullptr);
    window.activate(target);

    const starbench::Process& process =
        *starbench::find_process(starbench::add_narrowband_identifier);
    CHECK_FALSE(starbench::app::suits_adjustment_layer(process.declaration()));
    ProcessWindow* process_window = window.open_process_window(process);
    REQUIRE(process_window != nullptr);

    // A source of another size, or with three channels, is named in the problem line.
    choose_source(*process_window, QStringLiteral("small"));
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(
        QStringLiteral("the image small is 40 x 30 pixels")));
    choose_source(*process_window, QStringLiteral("M42"));
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(QStringLiteral("has 3 channels")));
    choose_source(*process_window, QStringLiteral("M42_Ha"));
    REQUIRE(wait_until([&] { return process_window->apply_button()->isEnabled(); }));

    // The preview reads the source.
    starbench::app::ImageSession& session = target->session();
    REQUIRE(process_window->preview_box()->isEnabled());
    process_window->set_preview(true);
    REQUIRE(wait_until([&] {
        const auto shown = session.shown();
        return shown.preview_result || shown.preview_failed;
    }));
    CHECK_FALSE(session.shown().preview_failed);
    process_window->set_preview(false);

    // Green (hue 120) at half strength, set as the form would hold them.
    starbench::ParameterSet parameters = process_window->form().parameters();
    parameters.set("hue", 120.0);
    parameters.set("strength", 0.5);
    process_window->form().set_parameters(parameters);
    CHECK(process_window->form().parameters().real("hue") == 120.0);

    // Apply: one step that keeps the name and the colour, and adds to green only.
    REQUIRE(wait_until([&] { return process_window->apply_button()->isEnabled(); }));
    process_window->apply_button()->click();
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 1; }));
    const auto& history = session.document().history();
    REQUIRE(history.back().process);
    const starbench::ParameterSet kept = history.back().process->parameter_set(process);
    CHECK(kept.text("source") == "M42_Ha");
    CHECK(kept.real("hue") == 120.0);
    CHECK(kept.real("strength") == 0.5);
    const Image& result = *session.image();
    CHECK(std::ranges::equal(result.plane(0), original.plane(0)));
    CHECK(std::ranges::equal(result.plane(2), original.plane(2)));
    CHECK_FALSE(std::ranges::equal(result.plane(1), original.plane(1)));

    // Undo gives the image back without the source.
    REQUIRE(session.undo(nullptr));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(std::ranges::equal(session.image()->samples(), original.samples()));
}

TEST_CASE("add narrowband: the process stands in the Channels group with a symbol",
          "[app][add_narrowband]") {
    bool found = false;
    for (const auto& group : starbench::app::catalogue_groups(
             starbench::all_processes(), starbench::app::catalogue_commands())) {
        for (const auto& entry : group.entries) {
            if (entry.identifier() == starbench::add_narrowband_identifier) {
                found = true;
                CHECK(group.title == QStringLiteral("Channels"));
                CHECK(entry.process() != nullptr);
            }
        }
    }
    CHECK(found);
    CHECK(starbench::app::has_process_symbol(starbench::add_narrowband_identifier));
    // The swatch of a hue is the colour of its weights: 30 degrees is orange, 1, 0.5, 0.
    const QColor orange = starbench::app::hue_swatch_colour(30.0, 1.0);
    CHECK(orange.redF() == 1.0F);
    CHECK(std::abs(orange.greenF() - 0.5F) < 0.01F);
    CHECK(orange.blueF() == 0.0F);
}
