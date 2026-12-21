// SPDX-License-Identifier: GPL-3.0-or-later

// The window of LRGB Combination: the rows of its form that name the channel images among the
// open images, the preview and the step with them, the problems of images that do not fit, a new
// image made from the channels, and the place of the process in the catalogue.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/image_io.h>
#include <starbench/lrgb_combine.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>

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

double largest_difference(const Image& a, const Image& b) {
    double largest = 0.0;
    for (std::size_t i = 0; i < a.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

/// The row of the form for the image parameter.
QComboBox& chooser(const ProcessWindow& process_window, const char* parameter) {
    auto* box = process_window.findChild<QComboBox*>(QString::fromLatin1(parameter));
    REQUIRE(box != nullptr);
    return *box;
}

/// Chooses the open image of that name ("" for none) in the row of the parameter.
void choose(const ProcessWindow& process_window, const char* parameter, const QString& name) {
    QComboBox& box = chooser(process_window, parameter);
    box.showPopup();
    box.hidePopup();
    const int index = box.findData(name);
    REQUIRE(index >= 0);
    box.setCurrentIndex(index);
}

QStringList items(const QComboBox& box) {
    QStringList texts;
    for (int i = 0; i < box.count(); ++i) {
        texts << box.itemText(i);
    }
    return texts;
}

struct Workspace {
    explicit Workspace(const char* name)
        : directory(starbench::test::fresh_directory(name)), settings(QString::fromLatin1(name)),
          window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        // A stretched colour image and its channels; a luminance of its own and one of another
        // size.
        Image colour = starbench::app::test::linear_image(64, 48, 3, 5);
        for (float& sample : colour.samples()) {
            sample = std::sqrt(std::clamp(sample, 0.0F, 1.0F));
        }
        const auto channels = starbench::split_channels(colour, "M42");
        starbench::save_image(colour, directory / "M42.fits");
        starbench::save_image(channels[0], directory / "M42_R.fits");
        starbench::save_image(channels[1], directory / "M42_G.fits");
        starbench::save_image(channels[2], directory / "M42_B.fits");
        luminance = mono(64, 48, 7);
        starbench::save_image(luminance, directory / "M42_L.fits");
        starbench::save_image(mono(40, 30, 8), directory / "small.fits");
        window.open_files({file_name(directory / "M42_R.fits"), file_name(directory / "M42_G.fits"),
                           file_name(directory / "M42_B.fits"), file_name(directory / "M42_L.fits"),
                           file_name(directory / "small.fits"), file_name(directory / "M42.fits")});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        original = starbench::load_image(directory / "M42.fits");
    }

    [[nodiscard]] ImageWindow& colour() const {
        ImageWindow* found = window_named(window, QStringLiteral("M42"));
        REQUIRE(found != nullptr);
        return *found;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
    Image luminance;
    Image original;
};

} // namespace

TEST_CASE("lrgb: the window chooses the channel images among the open images", "[app][lrgb]") {
    Workspace workspace("app_lrgb_window");
    workspace.window.activate(&workspace.colour());
    ProcessWindow* process_window = workspace.window.open_process_window(
        *starbench::find_process(starbench::lrgb_process_identifier));
    REQUIRE(process_window != nullptr);
    REQUIRE(process_window->result_box() != nullptr);
    CHECK_FALSE(starbench::app::suits_adjustment_layer(
        starbench::find_process(starbench::lrgb_process_identifier)->declaration()));

    // Each image is a row of the form with the open images, and "None" stays offered after one
    // is chosen.
    QComboBox& luminance = chooser(*process_window, "luminance");
    const QStringList open{QStringLiteral("None"),  QStringLiteral("M42"),
                           QStringLiteral("M42_B"), QStringLiteral("M42_G"),
                           QStringLiteral("M42_L"), QStringLiteral("M42_R"),
                           QStringLiteral("small")};
    CHECK(items(luminance) == open);
    choose(*process_window, "luminance", QStringLiteral("M42_L"));
    CHECK(items(luminance) == open);
    CHECK(process_window->form().parameters().text("luminance") == "M42_L");

    // An image of another size, or with more than one channel, is named in the problem line.
    choose(*process_window, "luminance", QStringLiteral("small"));
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(
        QStringLiteral("the image small is 40 x 30 pixels")));
    choose(*process_window, "luminance", QStringLiteral("M42_L"));
    choose(*process_window, "red", QStringLiteral("M42"));
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(
        QStringLiteral("the image M42 has 3 channels")));
    choose(*process_window, "red", QString());
    REQUIRE(wait_until([&] { return process_window->apply_button()->isEnabled(); }));

    // The preview reads the chosen luminance.
    starbench::app::ImageSession& session = workspace.colour().session();
    REQUIRE(process_window->preview_box()->isEnabled());
    process_window->set_preview(true);
    REQUIRE(wait_until([&] {
        const auto shown = session.shown();
        return shown.preview_result || shown.preview_failed;
    }));
    CHECK_FALSE(session.shown().preview_failed);
    process_window->set_preview(false);

    // Apply: one step whose parameters keep the name; the result has its lightness.
    REQUIRE(process_window->apply_button()->isEnabled());
    process_window->apply_button()->click();
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 1; }));
    const auto& history = session.document().history();
    REQUIRE(history.back().process);
    CHECK(history.back()
              .process->parameter_set(*starbench::find_process(starbench::lrgb_process_identifier))
              .text("luminance") == "M42_L");
    const Image lightness = starbench::extract_luminance(*session.image(), "M42");
    CHECK(largest_difference(lightness, workspace.luminance) < 1e-5);

    // A one-channel target cannot take the images.
    workspace.window.activate(window_named(workspace.window, QStringLiteral("M42_R")));
    REQUIRE(process_window->target() != &session);
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(QStringLiteral("one channel")));
    choose(*process_window, "luminance", QString());
    REQUIRE(wait_until([&] { return process_window->apply_button()->isEnabled(); }));
}

TEST_CASE("lrgb: the window makes a new image from the channels", "[app][lrgb]") {
    Workspace workspace("app_lrgb_new_image");
    workspace.window.activate(&workspace.colour());
    ProcessWindow* process_window = workspace.window.open_process_window(
        *starbench::find_process(starbench::lrgb_process_identifier));
    REQUIRE(process_window->result_box() != nullptr);
    process_window->result_box()->setCurrentIndex(1);
    REQUIRE(process_window->makes_new_image());
    CHECK_FALSE(process_window->preview_box()->isEnabled());
    // Without blue there is no new image.
    choose(*process_window, "red", QStringLiteral("M42_R"));
    choose(*process_window, "green", QStringLiteral("M42_G"));
    REQUIRE(wait_until([&] { return !process_window->apply_button()->isEnabled(); }));
    CHECK(process_window->problem_label()->text().contains(QStringLiteral("blue")));
    // An image of another size than the red one is named.
    choose(*process_window, "blue", QStringLiteral("small"));
    REQUIRE(wait_until([&] {
        return process_window->problem_label()->text().contains(QStringLiteral("same size"));
    }));
    CHECK_FALSE(process_window->apply_button()->isEnabled());
    choose(*process_window, "blue", QStringLiteral("M42_B"));
    REQUIRE(wait_until([&] { return process_window->apply_button()->isEnabled(); }));

    const auto before = workspace.window.image_windows().size();
    process_window->apply_button()->click();
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* result = workspace.window.active_image_window();
    REQUIRE(result != nullptr);
    CHECK(result->session().name() == QStringLiteral("LRGB"));
    CHECK(result->session().start_text().contains(
        QStringLiteral("the LRGB combination of M42_R, M42_G, M42_B")));
    // The channels of the image, without a luminance, give it back.
    CHECK(largest_difference(*result->session().image(), workspace.original) < 2e-5);
    CHECK(process_window->message_label()->text().startsWith(QStringLiteral("Made LRGB")));
}

TEST_CASE("lrgb: the process stands in the Channels group with a symbol", "[app][lrgb]") {
    bool found = false;
    for (const auto& group : starbench::app::catalogue_groups(
             starbench::all_processes(), starbench::app::catalogue_commands())) {
        for (const auto& entry : group.entries) {
            if (entry.identifier() == starbench::lrgb_process_identifier) {
                found = true;
                CHECK(group.title == QStringLiteral("Channels"));
                CHECK(entry.process() != nullptr);
            }
        }
    }
    CHECK(found);
    CHECK(starbench::app::has_process_symbol(starbench::lrgb_process_identifier));
}
