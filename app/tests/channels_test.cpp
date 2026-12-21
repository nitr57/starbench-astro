// SPDX-License-Identifier: GPL-3.0-or-later

// File › Channels: the Combine Channels window (the images it offers, presets, the mix, the
// lightness, refusals, the result as a new image) and Split Channels and the extractions on the
// active image; and the same commands run from the tool panel and the Process menu.

#include "app_test_support.h"
#include "channel_commands.h"
#include "channel_dialog.h"
#include "channel_split_window.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "style.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/channels.h>
#include <starbench/image_io.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSlider>
#include <QStatusBar>
#include <QThreadPool>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using starbench::ChannelFilter;
using starbench::Image;
using starbench::app::CatalogueEntry;
using starbench::app::ChannelCombineWindow;
using starbench::app::ChannelCommands;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ToolPanel;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

/// A one-channel image with FILTER in its header (none for an empty filter).
Image mono(std::size_t width, std::size_t height, unsigned seed, const std::string& filter) {
    Image full = starbench::app::test::linear_image(width, height, 3, seed);
    Image image(width, height, 1);
    const auto plane = full.plane(seed % 3);
    std::copy(plane.begin(), plane.end(), image.plane(0).begin());
    if (!filter.empty()) {
        image.metadata().keywords.push_back({"FILTER", filter, ""});
    }
    return image;
}

/// The window of the image with that name, or null.
ImageWindow* window_named(const MainWindow& window, const QString& name) {
    for (ImageWindow* image_window : window.image_windows()) {
        if (image_window->session().name() == name) {
            return image_window;
        }
    }
    return nullptr;
}

QString key_of(const ChannelCombineWindow& combine, const QString& name) {
    for (const auto& candidate : combine.candidates()) {
        if (candidate.name == name) {
            return candidate.key;
        }
    }
    return {};
}

bool same_plane(const Image& image, std::size_t channel, const Image& source) {
    const auto a = image.plane(channel);
    const auto b = source.plane(0);
    return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

struct Workspace {
    explicit Workspace(const char* name)
        : directory(starbench::test::fresh_directory(name)), settings(QString::fromLatin1(name)),
          window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
    }

    void open(const QStringList& files) {
        window.open_files(files);
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    }

    [[nodiscard]] ChannelCommands& commands() const {
        auto* commands = window.findChild<ChannelCommands*>(QStringLiteral("channel_commands"));
        REQUIRE(commands != nullptr);
        return *commands;
    }

    /// The entry of File › Channels with the object name; the Process menu has entries of the
    /// same names.
    [[nodiscard]] QAction* file_entry(const char* name) const {
        auto* menu = window.findChild<QMenu*>(QStringLiteral("channels_menu"));
        REQUIRE(menu != nullptr);
        auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        return action;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

} // namespace

TEST_CASE("channels: names of filters and images", "[app][channels]") {
    using starbench::app::filter_in_name;
    CHECK(filter_in_name(QStringLiteral("M42_Ha_300s.fits")) == ChannelFilter::h_alpha);
    CHECK(filter_in_name(QStringLiteral("masterLight-OIII")) == ChannelFilter::o_iii);
    CHECK(filter_in_name(QStringLiteral("Red stack")) == ChannelFilter::red);
    // A single letter only as the last word; nothing from names with two filters.
    CHECK(filter_in_name(QStringLiteral("M42_R")) == ChannelFilter::red);
    CHECK(filter_in_name(QStringLiteral("M42_B.fits")) == ChannelFilter::blue);
    CHECK_FALSE(filter_in_name(QStringLiteral("R_M42")).has_value());
    CHECK_FALSE(filter_in_name(QStringLiteral("R")).has_value());
    CHECK_FALSE(filter_in_name(QStringLiteral("Ha and OIII")).has_value());
    // The components of a colour space by the suffixes Split Channels gives, case and all.
    using starbench::ColourSpace;
    using starbench::app::component_in_name;
    CHECK(component_in_name(QStringLiteral("M42_H"), ColourSpace::hsv) == 0U);
    CHECK(component_in_name(QStringLiteral("M42_V.fits"), ColourSpace::hsv) == 2U);
    CHECK(component_in_name(QStringLiteral("M42_I"), ColourSpace::hsi) == 2U);
    CHECK(component_in_name(QStringLiteral("M42 Y"), ColourSpace::xyz) == 1U);
    CHECK(component_in_name(QStringLiteral("M42_b"), ColourSpace::lab) == 2U);
    CHECK(component_in_name(QStringLiteral("M42_h"), ColourSpace::lch) == 2U);
    CHECK_FALSE(component_in_name(QStringLiteral("M42_B"), ColourSpace::lab).has_value());
    CHECK_FALSE(component_in_name(QStringLiteral("M42_H"), ColourSpace::lch).has_value());
    CHECK_FALSE(component_in_name(QStringLiteral("M42_V"), ColourSpace::hsi).has_value());
    CHECK_FALSE(component_in_name(QStringLiteral("H"), ColourSpace::hsv).has_value());
    CHECK_FALSE(component_in_name(QStringLiteral("H_M42"), ColourSpace::hsv).has_value());
    CHECK_FALSE(component_in_name(QStringLiteral("M42_R"), ColourSpace::rgb).has_value());
    CHECK(starbench::app::name_without_extension(QStringLiteral("M42.fits")) ==
          QStringLiteral("M42"));
    CHECK(starbench::app::name_without_extension(QStringLiteral("M42 copy")) ==
          QStringLiteral("M42 copy"));

    const Image image = mono(50, 30, 1, "");
    const Image reduced = starbench::app::reduced_image(image, 20);
    CHECK(reduced.width() == 17);
    CHECK(reduced.height() == 10);
    // The middle pixel of each block of 3 x 3; the last, cut, blocks take their last pixel.
    CHECK(reduced.at(0, 0) == image.at(1, 1));
    CHECK(reduced.at(16, 9) == image.at(49, 28));
    const Image means = starbench::app::block_mean_image(image, 20);
    CHECK(means.width() == 17);
    double sum = 0.0;
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 3; ++x) {
            sum += static_cast<double>(image.at(x, y));
        }
    }
    CHECK(means.at(0, 0) == static_cast<float>(sum / 9.0));
}

TEST_CASE("channels: the window offers the open one-channel images and fills the mix",
          "[app][channels]") {
    Workspace workspace("app_channels_offer");
    const std::filesystem::path& directory = workspace.directory;
    starbench::save_image(mono(80, 60, 1, "Ha"), directory / "Ha.fits");
    starbench::save_image(mono(80, 60, 2, "OIII"), directory / "OIII.fits");
    starbench::save_image(mono(80, 60, 3, "SII 3nm"), directory / "SII.fits");
    starbench::save_image(starbench::app::test::linear_image(80, 60, 3), directory / "rgb.fits");
    workspace.open({file_name(directory / "Ha.fits"), file_name(directory / "OIII.fits"),
                    file_name(directory / "SII.fits"), file_name(directory / "rgb.fits")});
    REQUIRE(workspace.window.image_windows().size() == 4);

    workspace.file_entry("combine_channels")->trigger();
    ChannelCombineWindow* combine = workspace.commands().combine_window();
    REQUIRE(combine != nullptr);
    // The colour image is not offered.
    QStringList names;
    for (const auto& candidate : combine->candidates()) {
        names << candidate.name;
    }
    // In the order of the windows, which open as their files are read.
    names.sort();
    CHECK(names ==
          QStringList{QStringLiteral("Ha"), QStringLiteral("OIII"), QStringLiteral("SII")});

    // Red, green and blue at first: no image says so, and the message asks for one.
    CHECK(combine->preset() == QStringLiteral("rgb"));
    CHECK(combine->chosen_keys() == QStringList{QString(), QString(), QString()});
    CHECK(combine->message().contains(QStringLiteral("Choose an image for Red")));
    CHECK_FALSE(combine->findChild<QPushButton*>(QStringLiteral("combine"))->isEnabled());

    // A preset finds its images by the filters of their headers and fills the table.
    combine->choose_preset(QStringLiteral("sho"));
    CHECK(combine->filters() ==
          std::vector{ChannelFilter::s_ii, ChannelFilter::h_alpha, ChannelFilter::o_iii});
    CHECK(combine->chosen_keys() == QStringList{key_of(*combine, QStringLiteral("SII")),
                                                key_of(*combine, QStringLiteral("Ha")),
                                                key_of(*combine, QStringLiteral("OIII"))});
    starbench::ChannelMix mix = combine->mix();
    CHECK(mix.weights[0] == std::vector{1.0, 0.0, 0.0});
    CHECK(mix.weights[1] == std::vector{0.0, 1.0, 0.0});
    CHECK(mix.weights[2] == std::vector{0.0, 0.0, 1.0});
    CHECK(combine->message().isEmpty());
    REQUIRE(wait_until([&] { return !combine->preview().isNull(); }));
    CHECK(combine->preview().width() == 80);

    combine->choose_preset(QStringLiteral("h_ho_o"));
    CHECK(combine->filters() == std::vector{ChannelFilter::h_alpha, ChannelFilter::o_iii});
    mix = combine->mix();
    CHECK(mix.weights[1] == std::vector{0.5, 0.5});
    CHECK(mix.weights[2] == std::vector{0.0, 1.0});
    // Editing a weight makes the mix custom; the weights stay.
    combine->set_weight(0, 1, 0.25);
    CHECK(combine->preset().isEmpty());
    CHECK(combine->mix().weights[0] == std::vector{1.0, 0.25});
    // A source added in a custom mix has a column of its own.
    combine->add_source(ChannelFilter::s_ii);
    CHECK(combine->mix().weights[0] == std::vector{1.0, 0.25, 0.0});
    combine->remove_source(2);
    CHECK(combine->filters().size() == 2);
}

TEST_CASE("channels: Combine opens the result as a new unsaved image", "[app][channels]") {
    Workspace workspace("app_channels_combine");
    const std::filesystem::path& directory = workspace.directory;
    const Image ha = mono(64, 48, 1, "Ha");
    const Image oiii = mono(64, 48, 2, "OIII");
    const Image sii = mono(64, 48, 3, "SII");
    starbench::save_image(ha, directory / "Ha.fits");
    starbench::save_image(oiii, directory / "OIII.fits");
    starbench::save_image(sii, directory / "SII.fits");
    workspace.open({file_name(directory / "Ha.fits"), file_name(directory / "OIII.fits"),
                    file_name(directory / "SII.fits")});
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    combine->choose_preset(QStringLiteral("sho"));
    REQUIRE(combine->message().isEmpty());
    const auto before = workspace.window.image_windows().size();
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* result = workspace.window.active_image_window();
    REQUIRE(result != nullptr);
    CHECK(result->session().name() == QStringLiteral("SHO"));
    CHECK(result->session().modified());
    CHECK(result->session().file_path().isEmpty());
    CHECK(result->session().start_text() ==
          QStringLiteral("Copy of the combination of SII, Ha and OIII"));
    const Image& image = *result->session().image();
    REQUIRE(image.channels() == 3);
    CHECK(same_plane(image, 0, sii));
    CHECK(same_plane(image, 1, ha));
    CHECK(same_plane(image, 2, oiii));
    const auto& keywords = result->session().document().metadata().keywords;
    CHECK(std::any_of(keywords.begin(), keywords.end(), [](const auto& keyword) {
        return keyword.name == "HISTORY" && keyword.comment == "red = 1 x SII";
    }));
    CHECK(workspace.window.log().entries().back().text.startsWith(
        QStringLiteral("Combined channels as SHO: red 1 × SII")));

    // With the lightness of another image: its name starts with L.
    combine->set_lightness(true, key_of(*combine, QStringLiteral("Ha")), 1.0);
    REQUIRE(combine->message().isEmpty());
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 2; }));
    CHECK(workspace.window.active_image_window()->session().name() == QStringLiteral("LSHO"));
    CHECK(workspace.window.active_image_window()->session().start_text().endsWith(
        QStringLiteral("with the lightness of Ha")));
}

TEST_CASE("channels: images that do not fit are refused with a message", "[app][channels]") {
    Workspace workspace("app_channels_refuse");
    const std::filesystem::path& directory = workspace.directory;
    starbench::save_image(mono(64, 48, 1, "R"), directory / "red.fits");
    starbench::save_image(mono(64, 48, 2, "G"), directory / "green.fits");
    starbench::save_image(mono(60, 48, 3, "B"), directory / "blue.fits");
    starbench::save_image(mono(64, 48, 4, "B"), directory / "blue_file.fits");
    workspace.open({file_name(directory / "red.fits"), file_name(directory / "green.fits"),
                    file_name(directory / "blue.fits")});
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    combine->choose_preset(QStringLiteral("rgb"));
    CHECK(combine->chosen_keys().size() == 3);
    const QString message = combine->message();
    CHECK(message.contains(QStringLiteral("'blue' is 60 x 48 pixels")));
    CHECK(message.contains(QStringLiteral("register the frames onto each other first")));
    CHECK_FALSE(combine->findChild<QPushButton*>(QStringLiteral("combine"))->isEnabled());
    CHECK_FALSE(combine->combine());
    CHECK(combine->preview().isNull());

    // A file that is not open takes the place of the image that does not fit.
    combine->add_files({file_name(directory / "blue_file.fits")});
    REQUIRE(wait_until([&] { return !combine->reading(); }));
    const QString key = key_of(*combine, QStringLiteral("blue_file.fits"));
    REQUIRE_FALSE(key.isEmpty());
    combine->choose_image(2, key);
    CHECK(combine->message().isEmpty());
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == 4; }));
    CHECK(workspace.window.active_image_window()->session().name() == QStringLiteral("RGB"));

    // A preset whose filters are not there says which.
    combine->choose_preset(QStringLiteral("hoo"));
    CHECK(combine->message().contains(QStringLiteral("Choose an image for H-alpha")));
    combine->set_filter(0, ChannelFilter::red);
    CHECK(combine->message().contains(QStringLiteral("needs one row each for H-alpha")));
}

TEST_CASE("channels: the window combines the components of a colour space", "[app][channels]") {
    using starbench::ColourSpace;
    Workspace workspace("app_channels_spaces");
    const std::filesystem::path& directory = workspace.directory;
    const Image colour = starbench::app::test::linear_image(64, 48, 3, 6);
    const std::vector<Image> parts = starbench::split_channels(colour, "M42", ColourSpace::hsv);
    QStringList files;
    for (std::size_t c = 0; c < 3; ++c) {
        const std::filesystem::path path =
            directory /
            ("M42_" +
             std::string(starbench::colour_space_info(ColourSpace::hsv).components[c].suffix) +
             ".fits");
        starbench::save_image(parts[c], path);
        files << file_name(path);
    }
    workspace.open(files);
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    const auto label = [&](int row) {
        return combine->findChild<QLabel*>(QStringLiteral("source_component_%1").arg(row));
    };
    const auto widget = [&](const QString& name) {
        QWidget* found = combine->findChild<QWidget*>(name);
        REQUIRE(found != nullptr);
        return found;
    };
    // RGB at first: the rows have no component labels, everything is enabled.
    CHECK(combine->space() == ColourSpace::rgb);
    REQUIRE(label(0) != nullptr);
    CHECK(label(0)->isHidden());
    CHECK(widget(QStringLiteral("palette"))->isEnabled());
    CHECK(widget(QStringLiteral("weight_0_0"))->isEnabled());

    // In RGB the split images are no red, green or blue: no row has one.
    CHECK(combine->chosen_keys() == QStringList{QString(), QString(), QString()});
    CHECK(widget(QStringLiteral("source_filter_0"))->isVisible());
    CHECK(qobject_cast<QLabel*>(widget(QStringLiteral("mix_channel_0")))->text() ==
          QStringLiteral("Red"));

    // HSV: three rows labelled with the components in the place of the filters; palette,
    // weights, adding and removing rows are disabled and keep their values.
    combine->choose_space(ColourSpace::hsv);
    CHECK(combine->findChild<QComboBox*>(QStringLiteral("colour_space"))->currentText() ==
          QStringLiteral("HSV"));
    REQUIRE(combine->filters().size() == 3);
    CHECK(label(0)->text() == QStringLiteral("Hue"));
    CHECK(label(1)->text() == QStringLiteral("Saturation"));
    CHECK(label(2)->text() == QStringLiteral("Value"));
    CHECK_FALSE(label(0)->isHidden());
    CHECK(combine->preset() == QStringLiteral("rgb"));
    CHECK_FALSE(widget(QStringLiteral("palette"))->isEnabled());
    CHECK_FALSE(widget(QStringLiteral("source_filter_0"))->isEnabled());
    CHECK_FALSE(widget(QStringLiteral("source_filter_0"))->isVisible());
    CHECK_FALSE(widget(QStringLiteral("remove_source_2"))->isEnabled());
    CHECK_FALSE(widget(QStringLiteral("add_source"))->isEnabled());
    CHECK_FALSE(widget(QStringLiteral("weight_1_1"))->isEnabled());
    CHECK(combine->mix() == starbench::plain_channel_mix());
    CHECK(widget(QStringLiteral("lightness"))->isEnabled());
    // The mix stays, disabled, with the components as its rows and its columns.
    const QStringList hsv{QStringLiteral("Hue"), QStringLiteral("Saturation"),
                          QStringLiteral("Value")};
    for (int c = 0; c < 3; ++c) {
        INFO("component " << c);
        const auto text = [&](const QString& name) {
            return qobject_cast<QLabel*>(widget(name.arg(c)))->text();
        };
        CHECK(text(QStringLiteral("mix_channel_%1")) == hsv[c]);
        CHECK(text(QStringLiteral("mix_source_%1")) == hsv[c]);
    }
    // Nothing the window shows names red, green or blue.
    for (QWidget* shown : combine->findChildren<QWidget*>()) {
        if (!shown->isVisibleTo(combine)) {
            continue;
        }
        QString text;
        if (const auto* label_widget = qobject_cast<QLabel*>(shown)) {
            text = label_widget->text();
        } else if (const auto* combo = qobject_cast<QComboBox*>(shown)) {
            text = combo->currentText();
        }
        INFO("widget " << shown->objectName().toStdString() << ": " << text.toStdString());
        CHECK_FALSE(
            QStringList({QStringLiteral("Red"), QStringLiteral("Green"), QStringLiteral("Blue")})
                .contains(text));
    }
    // The images named with the suffixes of the components, as Split Channels names them, are
    // found by their names.
    CHECK(combine->chosen_keys() == QStringList{key_of(*combine, QStringLiteral("M42_H")),
                                                key_of(*combine, QStringLiteral("M42_S")),
                                                key_of(*combine, QStringLiteral("M42_V"))});
    combine->choose_image(0, QString());
    CHECK(combine->message().contains(QStringLiteral("Choose an image for Hue (row 1)")));
    combine->choose_image(0, key_of(*combine, QStringLiteral("M42_H")));
    CHECK(combine->message().isEmpty());
    REQUIRE(wait_until([&] { return !combine->preview().isNull(); }));
    // A weight that is not 1 is refused with the engine's message.
    combine->set_weight(1, 1, 0.5);
    CHECK(combine->message().contains(
        QStringLiteral("in HSV each component takes one image with the weight 1")));
    combine->set_weight(1, 1, 1.0);
    CHECK(combine->message().isEmpty());

    const auto before = workspace.window.image_windows().size();
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* result = workspace.window.active_image_window();
    CHECK(result->session().name() == QStringLiteral("HSV"));
    CHECK(result->session().start_text() ==
          QStringLiteral("Copy of the combination of M42_H, M42_S and M42_V as HSV"));
    // The engine's result, bit for bit, and the image that was split within rounding.
    std::vector<Image> opened;
    for (const char* name : {"M42_H", "M42_S", "M42_V"}) {
        opened.push_back(
            *window_named(workspace.window, QString::fromLatin1(name))->session().image());
    }
    const std::vector<starbench::ChannelSource> sources{
        {&opened[0], "M42_H"}, {&opened[1], "M42_S"}, {&opened[2], "M42_V"}};
    const Image expected =
        starbench::combine_channels(sources, starbench::plain_channel_mix(), ColourSpace::hsv);
    const Image& image = *result->session().image();
    REQUIRE(image.channels() == 3);
    CHECK(std::equal(image.samples().begin(), image.samples().end(), expected.samples().begin(),
                     expected.samples().end()));
    CHECK(workspace.window.log().entries().back().text.startsWith(
        QStringLiteral("Combined channels as HSV: Hue 1 × M42_H")));

    // CIE L*a*b*: relabelled; the lightness is its first component, so Lightness from is off.
    combine->set_lightness(true, key_of(*combine, QStringLiteral("M42_V")), 1.0);
    CHECK(widget(QStringLiteral("lightness_image"))->isEnabled());
    combine->choose_space(ColourSpace::lab);
    CHECK(label(0)->text() == QStringLiteral("L*"));
    CHECK(label(1)->text() == QStringLiteral("a*"));
    CHECK(label(2)->text() == QStringLiteral("b*"));
    CHECK_FALSE(widget(QStringLiteral("lightness"))->isEnabled());
    CHECK_FALSE(widget(QStringLiteral("lightness_image"))->isEnabled());
    CHECK(combine->findChild<QCheckBox*>(QStringLiteral("lightness"))->isChecked());
    CHECK(combine->message().isEmpty());
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 2; }));
    CHECK(workspace.window.active_image_window()->session().name() == QStringLiteral("Lab"));
    combine->set_lightness(false);

    // A preset chosen outside RGB is kept for RGB and changes nothing until then.
    combine->choose_preset(QStringLiteral("hoo"));
    CHECK(combine->preset() == QStringLiteral("hoo"));
    CHECK(combine->filters().size() == 3);
    CHECK(combine->mix() == starbench::plain_channel_mix());
    // Back to RGB: the preset makes its rows.
    combine->choose_space(ColourSpace::rgb);
    CHECK(combine->preset() == QStringLiteral("hoo"));
    REQUIRE(combine->filters() == std::vector{ChannelFilter::h_alpha, ChannelFilter::o_iii});
    CHECK(label(0)->isHidden());
    CHECK(widget(QStringLiteral("palette"))->isEnabled());
    CHECK(widget(QStringLiteral("source_filter_0"))->isEnabled());
    CHECK(widget(QStringLiteral("weight_0_0"))->isEnabled());
    // And another space and back gives them again.
    combine->choose_space(ColourSpace::hsi);
    CHECK(combine->filters().size() == 3);
    CHECK(label(2)->text() == QStringLiteral("Intensity"));
    combine->choose_space(ColourSpace::rgb);
    CHECK(combine->preset() == QStringLiteral("hoo"));
    CHECK(combine->filters() == std::vector{ChannelFilter::h_alpha, ChannelFilter::o_iii});
}

TEST_CASE("channels: the Split Channels window splits by colour space, component and name",
          "[app][channels]") {
    using starbench::app::ChannelSplitWindow;
    Workspace workspace("app_channels_split_window");
    const Image colour = starbench::app::test::linear_image(70, 50, 3, 5);
    starbench::save_image(colour, workspace.directory / "M42.fits");
    workspace.open({file_name(workspace.directory / "M42.fits")});
    workspace.file_entry("split_channels")->trigger();
    ChannelSplitWindow* split = workspace.commands().split_window();
    REQUIRE(split != nullptr);
    // The same window again, not a second one.
    CHECK(workspace.commands().open_split_window() == split);
    CHECK(split->space() == starbench::ColourSpace::rgb);
    CHECK(split->default_name(1) == QStringLiteral("M42_G"));
    CHECK(split->can_split());
    // Another space, the first component left out, the last with a name of its own.
    split->choose_space(starbench::ColourSpace::lab);
    CHECK(split->default_name(1) == QStringLiteral("M42_a"));
    CHECK(split->findChild<QCheckBox*>(QStringLiteral("split_component_1"))->text() ==
          QStringLiteral("a*"));
    split->set_wanted(0, false);
    split->set_name(2, QStringLiteral("blue-yellow"));
    split->split_button()->click();
    REQUIRE(wait_until([&] {
        return workspace.window.image_windows().size() == 3 && workspace.commands().running() == 0;
    }));
    const std::vector<Image> parts =
        starbench::split_channels(colour, "M42", starbench::ColourSpace::lab);
    CHECK(window_named(workspace.window, QStringLiteral("M42_L")) == nullptr);
    const std::array<QString, 3> names{QString(), QStringLiteral("M42_a"),
                                       QStringLiteral("blue-yellow")};
    for (std::size_t c = 1; c < 3; ++c) {
        ImageWindow* component = window_named(workspace.window, names[c]);
        REQUIRE(component != nullptr);
        const auto expected = parts[c].plane(0);
        const auto samples = component->session().image()->plane(0);
        CHECK(std::equal(expected.begin(), expected.end(), samples.begin(), samples.end()));
    }
    CHECK(window_named(workspace.window, QStringLiteral("M42_a"))->session().start_text() ==
          QStringLiteral("Copy of a* of M42 in CIE L*a*b*"));
    // A one-channel image active: nothing to split. No component chosen: nothing either.
    CHECK_FALSE(split->can_split());
    CHECK_FALSE(split->split_button()->isEnabled());
    CHECK(split->message().contains(QStringLiteral("not a colour image")));
    workspace.window.activate(window_named(workspace.window, QStringLiteral("M42")));
    CHECK(split->can_split());
    split->set_wanted(1, false);
    split->set_wanted(2, false);
    CHECK_FALSE(split->can_split());
    CHECK_FALSE(split->split());
}

TEST_CASE("channels: the components of a split go into the rows of the window in their space",
          "[app][channels]") {
    using starbench::ColourSpace;
    using starbench::app::ChannelSplitWindow;
    Workspace workspace("app_channels_split_space");
    const Image colour = starbench::app::test::linear_image(60, 40, 3, 7);
    starbench::save_image(colour, workspace.directory / "M42.fits");
    workspace.open({file_name(workspace.directory / "M42.fits")});
    // The window open in HSI before the split: its rows wait for images.
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    combine->choose_space(ColourSpace::hsi);
    CHECK(combine->chosen_keys() == QStringList{QString(), QString(), QString()});
    // An image of no component of HSI is left for the user to choose.
    starbench::save_image(mono(60, 40, 2, ""), workspace.directory / "M42_V.fits");
    workspace.open({file_name(workspace.directory / "M42_V.fits")});

    workspace.window.activate(window_named(workspace.window, QStringLiteral("M42")));
    ChannelSplitWindow* split = workspace.commands().open_split_window();
    REQUIRE(split != nullptr);
    split->choose_space(ColourSpace::hsi);
    REQUIRE(split->split());
    REQUIRE(wait_until([&] {
        return workspace.window.image_windows().size() == 5 && workspace.commands().running() == 0;
    }));
    // Brought to the front again, the window has found the three components by their names.
    REQUIRE(workspace.commands().open_combine_window() == combine);
    const QStringList components{key_of(*combine, QStringLiteral("M42_H")),
                                 key_of(*combine, QStringLiteral("M42_S")),
                                 key_of(*combine, QStringLiteral("M42_I"))};
    CHECK(wait_until([&] { return combine->chosen_keys() == components; }));
    CHECK(combine->message().isEmpty());

    const auto before = workspace.window.image_windows().size();
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* result = workspace.window.active_image_window();
    CHECK(result->session().name() == QStringLiteral("HSI"));
    const Image& image = *result->session().image();
    REQUIRE(image.channels() == 3);
    // The image that was split, within the rounding the engine states for HSI.
    float largest = 0.0F;
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        largest = std::max(largest, std::abs(image.samples()[i] - colour.samples()[i]));
    }
    CHECK(largest < 5e-6F);

    // A window opened after a split in a space finds the components once the space is chosen;
    // in RGB the components are no channels.
    QPointer<QWidget> floating(workspace.window.floating_window_of(combine));
    REQUIRE(floating != nullptr);
    floating->close();
    REQUIRE(wait_until([&] { return workspace.commands().combine_window() == nullptr; }));
    ChannelCombineWindow* again = workspace.commands().open_combine_window();
    REQUIRE(again != nullptr);
    CHECK(again->space() == ColourSpace::rgb);
    CHECK(again->chosen_keys() == QStringList{QString(), QString(), QString()});
    again->choose_space(ColourSpace::hsi);
    CHECK(again->chosen_keys() == QStringList{key_of(*again, QStringLiteral("M42_H")),
                                              key_of(*again, QStringLiteral("M42_S")),
                                              key_of(*again, QStringLiteral("M42_I"))});
    // Back in RGB the rows of RGB have nothing of the components.
    again->choose_space(ColourSpace::rgb);
    CHECK(again->chosen_keys() == QStringList{QString(), QString(), QString()});
}

TEST_CASE("channels: Split Channels and the extractions open new images", "[app][channels]") {
    Workspace workspace("app_channels_split");
    const Image colour = starbench::app::test::linear_image(70, 50, 3, 5);
    starbench::save_image(colour, workspace.directory / "M42.fits");
    workspace.open({file_name(workspace.directory / "M42.fits")});
    QAction* split = workspace.file_entry("split_channels");
    CHECK(split->isEnabled());
    split->trigger();
    REQUIRE(workspace.commands().split_window() != nullptr);
    REQUIRE(workspace.commands().split_window()->split());
    REQUIRE(wait_until([&] {
        return workspace.window.image_windows().size() == 4 && workspace.commands().running() == 0;
    }));
    for (std::size_t c = 0; c < 3; ++c) {
        const QString name =
            QStringLiteral("M42_%1").arg(QString::fromLatin1(starbench::colour_channel_suffix(c)));
        ImageWindow* channel = window_named(workspace.window, name);
        REQUIRE(channel != nullptr);
        CHECK(channel->session().modified());
        CHECK(channel->session().image()->channels() == 1);
        const auto plane = colour.plane(c);
        const auto samples = channel->session().image()->plane(0);
        CHECK(std::equal(plane.begin(), plane.end(), samples.begin(), samples.end()));
    }
    CHECK(window_named(workspace.window, QStringLiteral("M42_G"))->session().start_text() ==
          QStringLiteral("Copy of the green channel of M42"));
    // The channels go back together by their names, bit for bit: the window opens with them.
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    CHECK(combine->chosen_keys() == QStringList{key_of(*combine, QStringLiteral("M42_R")),
                                                key_of(*combine, QStringLiteral("M42_G")),
                                                key_of(*combine, QStringLiteral("M42_B"))});
    combine->choose_preset(QStringLiteral("rgb"));
    REQUIRE(combine->message().isEmpty());
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == 5; }));
    ImageWindow* again = workspace.window.active_image_window();
    CHECK(again->session().name() == QStringLiteral("RGB"));
    CHECK(std::equal(colour.samples().begin(), colour.samples().end(),
                     again->session().image()->samples().begin(),
                     again->session().image()->samples().end()));
    workspace.window.close_image_window(again);
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == 4; }));

    // A one-channel image is not split: the action is off, and the command says why.
    workspace.window.activate(window_named(workspace.window, QStringLiteral("M42_R")));
    CHECK_FALSE(workspace.commands().split_active());
    CHECK_FALSE(workspace.file_entry("split_channels")->isEnabled());

    workspace.window.activate(window_named(workspace.window, QStringLiteral("M42")));
    REQUIRE(workspace.commands().extract_active(true));
    REQUIRE(workspace.commands().extract_active(false));
    REQUIRE(wait_until([&] { return workspace.commands().running() == 0; }));
    ImageWindow* lightness = window_named(workspace.window, QStringLiteral("M42_lightness"));
    ImageWindow* luminance = window_named(workspace.window, QStringLiteral("M42_luminance"));
    REQUIRE(lightness != nullptr);
    REQUIRE(luminance != nullptr);
    const Image expected =
        starbench::extract_luminance(colour, "M42", starbench::LuminanceKind::luminance);
    CHECK(same_plane(*luminance->session().image(), 0, expected));
}

namespace {

/// The solution of the document of the window, or nothing.
std::optional<starbench::WorldCoordinates> solution_of(const ImageWindow& window) {
    return starbench::read_world_coordinates(window.session().document().metadata()).solution;
}

bool has_keyword(const ImageWindow& window, std::string_view name) {
    const auto& keywords = window.session().document().metadata().keywords;
    return std::any_of(keywords.begin(), keywords.end(),
                       [&](const auto& keyword) { return keyword.name == name; });
}

} // namespace

TEST_CASE("channels: new images keep the header and the astrometric solution of their sources",
          "[app][channels]") {
    Workspace workspace("app_channels_solution");
    const std::filesystem::path& directory = workspace.directory;
    const starbench::WorldCoordinates sky =
        starbench::WorldCoordinates::from_pointing({148.9, 69.1}, 64, 48, 2.0, 15.0, false);
    // Registered channels, solved one by one; blue was not registered and lies 8 pixels away.
    QStringList files;
    for (const char* filter : {"R", "G", "B", "Bshifted"}) {
        Image image =
            mono(64, 48, static_cast<unsigned>(files.size() + 1), std::string(filter).substr(0, 1));
        image.metadata().keywords.push_back({"OBJECT", std::string("M 82"), ""});
        starbench::WorldCoordinates own = sky;
        own.reference_pixel.x +=
            std::string(filter) == "Bshifted" ? 8.0 : 0.01 * static_cast<double>(files.size());
        starbench::write_world_coordinates(image.metadata(), own);
        const auto file = directory / (std::string("M82_") + filter + ".fits");
        starbench::save_image(image, file);
        files << file_name(file);
    }
    workspace.open(files);
    ChannelCombineWindow* combine = workspace.commands().open_combine_window();
    combine->choose_preset(QStringLiteral("rgb"));
    combine->choose_image(2, key_of(*combine, QStringLiteral("M82_B")));
    REQUIRE(combine->message().isEmpty());
    const auto before = workspace.window.image_windows().size();
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* rgb = workspace.window.active_image_window();
    REQUIRE(rgb != nullptr);
    REQUIRE(solution_of(*rgb));
    CHECK(*solution_of(*rgb) ==
          *solution_of(*window_named(workspace.window, QStringLiteral("M82_R"))));
    CHECK(has_keyword(*rgb, "OBJECT"));
    CHECK_FALSE(has_keyword(*rgb, "FILTER"));

    // With the blue channel that was not registered: no solution, and the console says why.
    combine->choose_image(2, key_of(*combine, QStringLiteral("M82_Bshifted")));
    REQUIRE(combine->message().isEmpty());
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 2; }));
    ImageWindow* unregistered = workspace.window.active_image_window();
    CHECK_FALSE(solution_of(*unregistered));
    CHECK(has_keyword(*unregistered, "OBJECT"));
    const auto& entries = workspace.window.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.level == starbench::app::LogLevel::warning &&
               entry.text.contains(
                   QStringLiteral("'M82_Bshifted' from 'M82_R' by up to 8.00 pixels"));
    }));
    workspace.window.close_image_window(unregistered);
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));

    // Split Channels and the extractions keep the header of the image they come from.
    workspace.window.activate(rgb);
    REQUIRE(workspace.commands().split_active());
    REQUIRE(workspace.commands().extract_active(false));
    REQUIRE(wait_until([&] {
        return workspace.commands().running() == 0 &&
               workspace.window.image_windows().size() == before + 5;
    }));
    for (const char* name : {"RGB_R", "RGB_G", "RGB_B", "RGB_luminance"}) {
        CAPTURE(name);
        const ImageWindow* part = window_named(workspace.window, QString::fromLatin1(name));
        REQUIRE(part != nullptr);
        CHECK(solution_of(*part) == solution_of(*rgb));
        CHECK(has_keyword(*part, "OBJECT"));
    }
}

TEST_CASE("channels: the tool panel and the Process menu run the commands as File › Channels does",
          "[app][channels][tool_panel]") {
    Workspace workspace("app_channels_from_list");
    MainWindow& window = workspace.window;
    ToolPanel& panel = window.tool_panel();
    const auto process_entry = [&window](const char* name) {
        auto* action = window.process_menu()->findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        return action;
    };
    const auto panel_row = [&panel](const char* name) {
        const CatalogueEntry entry = starbench::app::find_entry(name);
        REQUIRE(entry.command() != nullptr);
        QTreeWidgetItem* found = nullptr;
        for (QTreeWidgetItemIterator it(panel.tree()); *it != nullptr && found == nullptr; ++it) {
            if ((*it)->parent() != nullptr &&
                (*it)->parent()->text(0) == QStringLiteral("Channels") &&
                (*it)->text(0) == entry.label()) {
                found = *it;
            }
        }
        REQUIRE(found != nullptr);
        return found;
    };
    // The three places a command is run from: File › Channels, the Process menu, and a row of
    // the list activated (Enter or a double-click).
    const std::vector<std::function<void(const char*)>> places{
        [&workspace](const char* name) { workspace.file_entry(name)->trigger(); },
        [&process_entry](const char* name) { process_entry(name)->trigger(); },
        [&panel, &panel_row](const char* name) {
            emit panel.tree()->itemActivated(panel_row(name), 0);
        }};
    const auto message = [&window] { return window.statusBar()->currentMessage(); };

    // With no image, the entries of the Process menu stay enabled, as the processes do, and the
    // commands on the active image say why they do nothing, as File › Channels does.
    for (const char* name : {"split_channels", "extract_luminance"}) {
        CAPTURE(name);
        CHECK(process_entry(name)->isEnabled());
        window.statusBar()->clearMessage();
        process_entry(name)->trigger();
        CHECK(message() == QStringLiteral("There is no image to take apart."));
        window.statusBar()->clearMessage();
        emit panel.tree()->itemActivated(panel_row(name), 0);
        CHECK(message() == QStringLiteral("There is no image to take apart."));
    }
    CHECK(window.image_windows().empty());
    // A command that did nothing is not listed as used.
    CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Recently used")));

    // Combine Channels opens its window from each place, and is listed as used.
    for (std::size_t place = 0; place < places.size(); ++place) {
        CAPTURE(place);
        places[place]("combine_channels");
        ChannelCombineWindow* combine = workspace.commands().combine_window();
        REQUIRE(combine != nullptr);
        // Floating above the main window.
        QWidget* floating = window.floating_window_of(combine);
        REQUIRE(floating != nullptr);
        CHECK(floating->isVisible());
        CHECK(panel.listed().front() == starbench::app::find_entry("combine_channels"));
        floating->close();
        REQUIRE(wait_until([&] { return workspace.commands().combine_window() == nullptr; }));
    }

    const Image colour = starbench::app::test::linear_image(40, 30, 3, 7);
    starbench::save_image(colour, workspace.directory / "M42.fits");
    workspace.open({file_name(workspace.directory / "M42.fits")});
    ImageWindow* source = window_named(window, QStringLiteral("M42"));
    REQUIRE(source != nullptr);
    const Image lightness =
        starbench::extract_luminance(colour, "M42", starbench::LuminanceKind::lightness);
    const Image luminance =
        starbench::extract_luminance(colour, "M42", starbench::LuminanceKind::luminance);

    // Each command on the active image from each place: the same new images, listed as used.
    struct Expected {
        const char* name;
        std::size_t images;
        const Image* only;
    };
    for (const Expected& expected :
         {Expected{"split_channels", 3, nullptr}, Expected{"extract_luminance", 1, &luminance}}) {
        for (std::size_t place = 0; place < places.size(); ++place) {
            CAPTURE(expected.name, place);
            window.activate(source);
            const std::size_t before = window.image_windows().size();
            places[place](expected.name);
            if (QLatin1String(expected.name) == QLatin1String("split_channels")) {
                // The command opens its window, in which Split splits.
                REQUIRE(workspace.commands().split_window() != nullptr);
                window.activate(source);
                REQUIRE(workspace.commands().split_window()->split());
            }
            REQUIRE(wait_until([&] {
                return workspace.commands().running() == 0 &&
                       window.image_windows().size() == before + expected.images;
            }));
            CHECK(panel.listed().front() == starbench::app::find_entry(expected.name));
            const std::vector<ImageWindow*> windows = window.image_windows();
            const auto made = static_cast<std::ptrdiff_t>(expected.images);
            for (std::ptrdiff_t n = 0; n < made; ++n) {
                const ImageWindow& opened = **(windows.end() - made + n);
                const Image& image = *opened.session().image();
                REQUIRE(image.channels() == 1);
                CHECK(opened.session().file_path().isEmpty());
                if (expected.only != nullptr) {
                    CHECK(same_plane(image, 0, *expected.only));
                } else {
                    const auto plane = colour.plane(static_cast<std::size_t>(n));
                    const auto samples = image.plane(0);
                    CHECK(std::equal(plane.begin(), plane.end(), samples.begin(), samples.end()));
                }
            }
        }
    }

    // A one-channel image active: the Process menu's entries stay enabled while File ›
    // Channels has them off, and running them says why in the status line, from every place.
    window.activate(window.image_windows().back());
    const QString name = window.active_image_window()->session().name();
    const std::size_t count = window.image_windows().size();
    for (const char* command : {"split_channels", "extract_luminance"}) {
        CAPTURE(command);
        CHECK_FALSE(workspace.file_entry(command)->isEnabled());
        CHECK(process_entry(command)->isEnabled());
        window.statusBar()->clearMessage();
        CHECK_FALSE(workspace.commands().run(command));
        const QString refused = message();
        CHECK(refused.startsWith(QStringLiteral("%1 is not a colour image").arg(name)));
        for (std::size_t place = 1; place < places.size(); ++place) {
            window.statusBar()->clearMessage();
            places[place](command);
            CHECK(message() == refused);
        }
    }
    CHECK(window.image_windows().size() == count);
}

TEST_CASE("channels: each source has a colour by hue and strength, the weights on demand",
          "[app][channels]") {
    using starbench::ColourSpace;
    Workspace workspace("app_channels_colours");
    const std::filesystem::path& directory = workspace.directory;
    starbench::save_image(mono(48, 32, 1, "Ha"), directory / "Ha.fits");
    starbench::save_image(mono(48, 32, 2, "OIII"), directory / "OIII.fits");
    starbench::save_image(mono(48, 32, 3, "SII"), directory / "SII.fits");
    workspace.open({file_name(directory / "Ha.fits"), file_name(directory / "OIII.fits"),
                    file_name(directory / "SII.fits")});
    workspace.file_entry("combine_channels")->trigger();
    ChannelCombineWindow* combine = workspace.commands().combine_window();
    REQUIRE(combine != nullptr);
    const auto widget = [&](const QString& name) {
        QWidget* found = combine->findChild<QWidget*>(name);
        REQUIRE(found != nullptr);
        return found;
    };
    const auto hue_box = [&](int row) {
        auto* box = qobject_cast<QDoubleSpinBox*>(widget(QStringLiteral("source_hue_%1").arg(row)));
        REQUIRE(box != nullptr);
        return box;
    };
    const auto strength_box = [&](int row) {
        auto* box =
            qobject_cast<QDoubleSpinBox*>(widget(QStringLiteral("source_strength_%1").arg(row)));
        REQUIRE(box != nullptr);
        return box;
    };

    // The weights are hidden at first and shown on demand; the colours are there.
    CHECK_FALSE(combine->weights_shown());
    CHECK_FALSE(widget(QStringLiteral("weight_0_0"))->isVisibleTo(combine));
    CHECK(widget(QStringLiteral("source_hue_0"))->isVisibleTo(combine));
    CHECK(widget(QStringLiteral("source_swatch_0"))->isVisibleTo(combine));
    combine->show_weights(true);
    CHECK(widget(QStringLiteral("weight_0_0"))->isVisibleTo(combine));

    // A preset fills the colours: SHO is S II red, H-alpha green, O III blue, each of strength 1.
    combine->choose_preset(QStringLiteral("sho"));
    auto colours = combine->colours();
    REQUIRE(colours.size() == 3);
    CHECK(colours[0] == starbench::ChannelColour{.hue = 0.0});
    CHECK(colours[1] == starbench::ChannelColour{.hue = 120.0});
    CHECK(colours[2] == starbench::ChannelColour{.hue = 240.0});
    CHECK(hue_box(1)->value() == 120.0);
    CHECK(strength_box(2)->value() == 1.0);
    // h_ho_o: H-alpha orange at 30, O III at 210; its weights are the preset's.
    combine->choose_preset(QStringLiteral("h_ho_o"));
    colours = combine->colours();
    REQUIRE(colours.size() == 2);
    CHECK(colours[0] == starbench::ChannelColour{.hue = 30.0});
    CHECK(colours[1] == starbench::ChannelColour{.hue = 210.0});
    CHECK(widget(QStringLiteral("source_swatch_0"))->palette().color(QPalette::Window) ==
          starbench::app::hue_swatch_colour(30.0, 1.0));

    // A colour typed into the row writes its weights and makes the mix custom: O III at 180
    // with the strength 0.8 is 0, 0.8, 0.8.
    hue_box(1)->setValue(180.0);
    strength_box(1)->setValue(0.8);
    CHECK(combine->preset().isEmpty());
    starbench::ChannelMix mix = combine->mix();
    CHECK(mix.weights[0] == std::vector{1.0, 0.0});
    CHECK(mix.weights[1] == std::vector{0.5, 0.8});
    CHECK(mix.weights[2] == std::vector{0.0, 0.8});
    // The slider follows the number, and the number the slider.
    auto* slider = qobject_cast<QSlider*>(widget(QStringLiteral("source_hue_slider_1")));
    REQUIRE(slider != nullptr);
    CHECK(slider->value() == 180);
    slider->setValue(240);
    CHECK(hue_box(1)->value() == 240.0);
    CHECK(combine->mix().weights[2] == std::vector{0.0, 0.8});
    CHECK(combine->mix().weights[1] == std::vector{0.5, 0.0});

    // set_colour does the same, with the saturation.
    combine->set_colour(0,
                        starbench::ChannelColour{.hue = 0.0, .strength = 1.0, .saturation = 0.5});
    CHECK(combine->mix().weights[0][0] == 1.0);
    CHECK(combine->mix().weights[1][0] == 0.5);
    CHECK(combine->mix().weights[2][0] == 0.5);
    // A hue change keeps the saturation.
    hue_box(0)->setValue(120.0);
    CHECK(combine->mix().weights[0][0] == 0.5);
    CHECK(combine->mix().weights[1][0] == 1.0);

    // A weight edited gives the row the colour of its weights; a negative one leaves it without
    // a colour, its controls off, until the weights are a colour again.
    combine->set_weight(0, 1, 0.0);
    combine->set_weight(1, 1, 0.0);
    combine->set_weight(2, 1, 0.5);
    REQUIRE(combine->colours()[1].has_value());
    CHECK(combine->colours()[1]->hue == 240.0);
    CHECK(strength_box(1)->value() == 0.5);
    combine->set_weight(0, 1, -0.2);
    CHECK_FALSE(combine->colours()[1].has_value());
    CHECK_FALSE(hue_box(1)->isEnabled());
    CHECK(combine->mix().weights[0][1] == -0.2);
    combine->set_weight(0, 1, 0.0);
    CHECK(combine->colours()[1].has_value());
    CHECK(hue_box(1)->isEnabled());

    // A strength of 0 leaves the source out but keeps its hue, which a strength brings back.
    strength_box(1)->setValue(0.0);
    CHECK(combine->mix().weights[2][1] == 0.0);
    CHECK(hue_box(1)->value() == 240.0);
    strength_box(1)->setValue(1.0);
    CHECK(combine->mix().weights[2][1] == 1.0);

    // Outside RGB the colours are hidden with the filters, and the components' weights shown.
    combine->show_weights(false);
    combine->choose_space(ColourSpace::hsv);
    CHECK_FALSE(widget(QStringLiteral("source_hue_0"))->isVisibleTo(combine));
    CHECK_FALSE(widget(QStringLiteral("source_swatch_0"))->isVisibleTo(combine));
    CHECK(widget(QStringLiteral("weight_0_0"))->isVisibleTo(combine));
    CHECK_FALSE(widget(QStringLiteral("show_weights"))->isEnabled());
}
