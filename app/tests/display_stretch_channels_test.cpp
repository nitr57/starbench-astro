// SPDX-License-Identifier: GPL-3.0-or-later

// How the display stretch takes the channels of a colour image (display_stretch.h, "Channels"):
// together by default, or each by its own statistics with View > Stretch Channels Together
// unchecked, which shows the background of an image with a colour cast neutral. The choice is
// a switch of each image window: the menu entry follows the active window and is disabled where
// the choice does nothing, a copy takes it, a file saved with the channels apart opens so again
// while older files open linked, and what shows the image as its window does follows it.

#include "app_test_support.h"
#include "display_stretch.h"
#include "file_io.h"
#include "image_drops.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "test_support.h"

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/statistics.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QImage>
#include <QJsonObject>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::DisplayFunction;
using starbench::DisplayStretchSettings;
using starbench::DisplayTransfer;
using starbench::Image;
using starbench::app::DisplayStretch;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// A linear image with a strong colour cast: a background of a level per channel (red about
/// six times blue) with noise in proportion, and some white stars; made with a fixed hash.
Image cast_image(std::size_t width, std::size_t height, std::size_t channels = 3) {
    constexpr std::array<float, 3> levels{0.03F, 0.012F, 0.005F};
    Image image(width, height, channels);
    std::uint32_t state = 4242U;
    const auto next = [&state] {
        state = state * 1664525U + 1013904223U;
        return static_cast<float>(state >> 8U) / static_cast<float>(1U << 24U);
    };
    for (std::size_t c = 0; c < channels; ++c) {
        const float level = levels[c % levels.size()];
        for (float& sample : image.plane(c)) {
            sample = level * (0.8F + 0.4F * next());
        }
    }
    for (std::size_t star = 0; star < 10; ++star) {
        const auto x = static_cast<std::size_t>(next() * static_cast<float>(width - 1));
        const auto y = static_cast<std::size_t>(next() * static_cast<float>(height - 1));
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, y, c) = 0.9F;
        }
    }
    return image;
}

/// The median of each colour (red, green, blue) of a picture, in 8-bit levels.
std::array<int, 3> median_levels(const QImage& picture) {
    std::array<std::vector<int>, 3> levels;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const QRgb pixel = picture.pixel(x, y);
            levels[0].push_back(qRed(pixel));
            levels[1].push_back(qGreen(pixel));
            levels[2].push_back(qBlue(pixel));
        }
    }
    std::array<int, 3> medians{};
    for (std::size_t c = 0; c < 3; ++c) {
        auto middle = levels[c].begin() + static_cast<std::ptrdiff_t>(levels[c].size() / 2);
        std::nth_element(levels[c].begin(), middle, levels[c].end());
        medians[c] = *middle;
    }
    return medians;
}

/// The picture of the whole image as the view converts it, one screen pixel per image pixel.
QImage picture(const ImageView& view, int longest) { return view.thumbnail(longest).render(); }

/// Whether the background of a picture is neutral: the medians of its colours within a level.
bool neutral(const std::array<int, 3>& medians) {
    return std::abs(medians[0] - medians[1]) <= 1 && std::abs(medians[1] - medians[2]) <= 1;
}

/// A main window of 1366 by 768 on the offscreen platform and a directory for its files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_stretch_channels_") + name)),
          settings(QStringLiteral("stretch-channels-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Opens a file of the directory as File > Open does.
    ImageWindow& open(const std::string& file) {
        window.open_files({text_of(directory / file)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
    }

    /// Writes the image into the directory and opens it.
    ImageWindow& open(const Image& image, const std::string& file) {
        starbench::save_image(image, directory / file);
        return open(file);
    }

    /// Saves the image of the window as File > Save As does, as 32-bit XISF.
    void save(ImageWindow& image_window, const std::string& file) {
        const auto formats = starbench::app::save_formats();
        const auto format = std::find_if(formats.begin(), formats.end(), [](const auto& each) {
            return each.format == starbench::FileFormat::xisf &&
                   each.samples == starbench::SampleFormat::float32;
        });
        REQUIRE(format != formats.end());
        window.activate(&image_window);
        window.save_active_image(text_of(directory / file), *format);
        REQUIRE(wait_until([&] { return !image_window.session().busy(); }));
        settle();
    }

    /// The display function of a file of the directory.
    [[nodiscard]] std::optional<DisplayFunction> stored(const std::string& file) const {
        return starbench::load_image(directory / file).metadata().display_function;
    }

    /// View > Stretch Channels Together.
    [[nodiscard]] QAction& linked_action() const {
        auto* action = window.findChild<QAction*>(QStringLiteral("display_stretch_linked"));
        REQUIRE(action != nullptr);
        return *action;
    }

    static void settle() {
        for (int i = 0; i < 3; ++i) {
            QApplication::processEvents();
        }
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// The words of the display stretch's cell in the window's bar.
QString stretch_cell(const ImageWindow& window) {
    return window.title_bar_contents().cells.at(window.stretch_cell()).text;
}

} // namespace

TEST_CASE("stretch channels: the rule, the words and the name of a saved function",
          "[app][display][stretch_channels]") {
    using starbench::app::choose_display_stretch;
    using starbench::app::starts_with_linked_channels;
    const Image image = cast_image(64, 48);
    const auto statistics = starbench::image_statistics(image);

    const DisplayStretch linked = choose_display_stretch(true, statistics, 3);
    CHECK_FALSE(linked.per_channel);
    CHECK(linked.transfers == starbench::suggest_display_transfers(statistics));
    CHECK(linked.transfers[0] == linked.transfers[2]);
    const DisplayStretch apart = choose_display_stretch(true, statistics, 3, {}, false);
    CHECK(apart.on);
    CHECK(apart.per_channel);
    CHECK(apart.transfers == starbench::suggest_display_transfers(
                                 statistics, DisplayStretchSettings{.link_channels = false}));
    CHECK(apart.transfers[0] != apart.transfers[2]);
    // Off, nothing is stretched, so nothing is stretched apart either.
    CHECK_FALSE(choose_display_stretch(false, statistics, 3, {}, false).per_channel);
    // A grey image has one channel: the choice changes nothing.
    const auto grey = starbench::image_statistics(cast_image(64, 48, 1));
    const DisplayStretch grey_apart = choose_display_stretch(true, grey, 1, {}, false);
    CHECK_FALSE(grey_apart.per_channel);
    CHECK(grey_apart.transfers == choose_display_stretch(true, grey, 1).transfers);
    // The file's function applies whatever the choice (the view decides when to pass it).
    const std::vector<DisplayTransfer> stored(3, DisplayTransfer{0.01, 0.2, 0.9});
    const DisplayStretch from_file = choose_display_stretch(true, statistics, 3, stored, false);
    CHECK(from_file.from_file);
    CHECK(from_file.per_channel);

    // The cell and its tip.
    using starbench::app::display_stretch_explanation;
    using starbench::app::display_stretch_text;
    CHECK(display_stretch_text(apart) == QStringLiteral("display stretch auto, per channel"));
    CHECK(display_stretch_text(linked) == QStringLiteral("display stretch auto"));
    CHECK(display_stretch_text(DisplayStretch{}) == QStringLiteral("display stretch off"));
    const QString hidden = QStringLiteral("Each colour channel is stretched by itself, so a "
                                          "colour cast is hidden");
    CHECK(display_stretch_explanation(apart, false).contains(hidden));
    CHECK(display_stretch_explanation(apart, false)
              .endsWith(QStringLiteral("switch it off. (Ctrl+A)")));
    CHECK_FALSE(display_stretch_explanation(linked, false).contains(hidden));
    CHECK_FALSE(display_stretch_explanation(grey_apart, false).contains(hidden));

    // Saved: the transfers, named when the channels are apart.
    using starbench::app::display_function_to_save;
    const auto saved_apart = display_function_to_save(apart, std::nullopt);
    REQUIRE(saved_apart.has_value());
    CHECK(saved_apart->name == starbench::app::per_channel_function_name);
    CHECK(saved_apart->channels == starbench::display_function_of(apart.transfers).channels);
    const auto saved_linked = display_function_to_save(linked, std::nullopt);
    REQUIRE(saved_linked.has_value());
    CHECK(saved_linked->name.empty());
    const auto saved_grey = display_function_to_save(grey_apart, std::nullopt);
    REQUIRE(saved_grey.has_value());
    CHECK(saved_grey->name.empty());

    // Which windows start with the channels apart: only a colour image of a file so named.
    CHECK(starts_with_linked_channels(std::nullopt, 3));
    CHECK(starts_with_linked_channels(DisplayFunction{}, 3));
    DisplayFunction other = *saved_apart;
    other.name = "AutoStretch";
    CHECK(starts_with_linked_channels(other, 3));
    CHECK_FALSE(starts_with_linked_channels(saved_apart, 3));
    CHECK(starts_with_linked_channels(saved_apart, 1));
}

TEST_CASE("stretch channels: a colour cast shows linked and is neutral apart",
          "[app][display][stretch_channels]") {
    Fixture fixture("cast");
    ImageWindow& window = fixture.open(cast_image(160, 120), "cast.fits");
    ImageView& view = window.view();
    CHECK(view.link_channels());
    view.set_display_stretch(true);
    Fixture::settle();

    // Linked: one transfer, the background keeps its cast (red far above blue).
    const std::array<int, 3> linked = median_levels(picture(view, 160));
    INFO("linked " << linked[0] << " " << linked[1] << " " << linked[2]);
    CHECK(linked[0] > linked[2] + 40);
    CHECK(linked[0] > linked[1]);
    CHECK(linked[1] > linked[2]);
    CHECK(stretch_cell(window) == QStringLiteral("display stretch auto"));

    // Apart: each channel's median brought to the same target, a grey background, and the cell
    // says so.
    view.set_link_channels(false);
    Fixture::settle();
    const DisplayStretch stretch = view.shown_display_stretch();
    CHECK(stretch.per_channel);
    CHECK(stretch.transfers ==
          starbench::suggest_display_transfers(*window.session().statistics(),
                                               DisplayStretchSettings{.link_channels = false}));
    const std::array<int, 3> apart = median_levels(picture(view, 160));
    INFO("apart " << apart[0] << " " << apart[1] << " " << apart[2]);
    CHECK(neutral(apart));
    CHECK(std::abs(apart[1] - 64) <= 1);
    CHECK(stretch_cell(window) == QStringLiteral("display stretch auto, per channel"));
    // The view itself shows the same: its converted picture has a neutral background too.
    CHECK(neutral(median_levels(view.converted())));
    // The colour a paint tool shows for the background follows as well.
    const std::array<double, 3> background{0.03, 0.012, 0.005};
    const QColor colour = view.display_colour(background);
    CHECK(std::abs(colour.red() - colour.blue()) <= 2);

    // Off: the samples as they are; the choice is kept and returns with the stretch.
    view.set_display_stretch(false);
    CHECK(stretch_cell(window) == QStringLiteral("display stretch off"));
    CHECK_FALSE(view.link_channels());
    view.set_display_stretch(true);
    CHECK(neutral(median_levels(picture(view, 160))));
    view.set_link_channels(true);
    CHECK(median_levels(picture(view, 160)) == linked);
}

TEST_CASE("stretch channels: the menu entry follows the active window",
          "[app][display][stretch_channels]") {
    Fixture fixture("menu");
    QAction& action = fixture.linked_action();
    CHECK(action.isCheckable());
    CHECK(action.text() == QStringLiteral("Str&etch Channels Together"));
    CHECK(action.shortcuts().isEmpty());
    // No image: disabled, checked as a new window starts.
    CHECK_FALSE(action.isEnabled());
    CHECK(action.isChecked());

    ImageWindow& first = fixture.open(cast_image(120, 90), "first.fits");
    // The display stretch is off: nothing to choose, the choice shown.
    CHECK_FALSE(action.isEnabled());
    CHECK(action.isChecked());
    CHECK(
        action.statusTip().contains(QStringLiteral("display stretch of the image window is off")));
    // On: enabled, and unchecking it unlinks the active window only.
    first.view().set_display_stretch(true);
    Fixture::settle();
    CHECK(action.isEnabled());
    CHECK(action.statusTip().startsWith(QStringLiteral("Checked, the display stretch brightens")));
    action.trigger();
    Fixture::settle();
    CHECK_FALSE(action.isChecked());
    CHECK_FALSE(first.view().link_channels());
    CHECK(stretch_cell(first) == QStringLiteral("display stretch auto, per channel"));

    // A second colour window has its own choice, linked; the entry follows the active window.
    ImageWindow& second = fixture.open(cast_image(100, 80), "second.fits");
    CHECK(fixture.window.active_image_window() == &second);
    CHECK(second.view().link_channels());
    CHECK(action.isChecked());
    CHECK_FALSE(action.isEnabled());
    fixture.window.activate(&first);
    Fixture::settle();
    CHECK_FALSE(action.isChecked());
    CHECK(action.isEnabled());
    CHECK(second.view().link_channels());
    // The view changed elsewhere (as a copy or a test does): the entry follows.
    first.view().set_link_channels(true);
    Fixture::settle();
    CHECK(action.isChecked());
    first.view().set_link_channels(false);
    Fixture::settle();
    CHECK_FALSE(action.isChecked());
    // Switching the display stretch off in the window's cell disables the entry, keeping the
    // choice.
    first.view().set_display_stretch(false);
    Fixture::settle();
    CHECK_FALSE(action.isEnabled());
    CHECK_FALSE(action.isChecked());

    // A grey image: disabled with the reason, and the choice does nothing to its picture.
    ImageWindow& grey = fixture.open(cast_image(100, 80, 1), "grey.fits");
    grey.view().set_display_stretch(true);
    Fixture::settle();
    CHECK_FALSE(action.isEnabled());
    CHECK(action.statusTip().contains(QStringLiteral("The image is grey")));
    const QImage linked_grey = picture(grey.view(), 100);
    grey.view().set_link_channels(false);
    CHECK(picture(grey.view(), 100) == linked_grey);
    CHECK_FALSE(grey.view().shown_display_stretch().per_channel);
    CHECK(stretch_cell(grey) == QStringLiteral("display stretch auto"));
    // Two channels are shown as grey too.
    ImageWindow& two = fixture.open(cast_image(100, 80, 2), "two.fits");
    two.view().set_display_stretch(true);
    Fixture::settle();
    CHECK_FALSE(action.isEnabled());
}

TEST_CASE("stretch channels: a copy takes the choice, Match View does not",
          "[app][display][stretch_channels]") {
    Fixture fixture("copy");
    ImageWindow& source = fixture.open(cast_image(120, 90), "source.fits");
    source.view().set_display_stretch(true);
    source.view().set_link_channels(false);
    Fixture::settle();

    ImageWindow* copy = fixture.window.duplicate_image(&source);
    REQUIRE(copy != nullptr);
    Fixture::settle();
    CHECK(copy->view().display_stretch());
    CHECK_FALSE(copy->view().link_channels());
    CHECK(picture(copy->view(), 120) == picture(source.view(), 120));
    CHECK_FALSE(fixture.linked_action().isChecked());
    // Independent afterwards.
    copy->view().set_link_channels(true);
    CHECK_FALSE(source.view().link_channels());

    // Match View takes the zoom and the position only (image_drops.h): the display settings of
    // the window shown stay its own.
    ImageWindow& other = fixture.open(cast_image(120, 90), "other.fits");
    other.view().set_display_stretch(true);
    starbench::app::match_view(other, source);
    CHECK(other.view().link_channels());
    CHECK(other.view().display_stretch());
}

TEST_CASE("stretch channels: kept in the saved file; older files open linked",
          "[app][display][stretch_channels][display_function]") {
    Fixture fixture("files");
    const Image image = cast_image(96, 64);

    // Saved with the channels apart: the per-channel transfers, named so; opened, the window
    // has them apart and shows the stored function, the same picture.
    ImageWindow& window = fixture.open(image, "cast.xisf");
    window.view().set_display_stretch(true);
    window.view().set_link_channels(false);
    Fixture::settle();
    const QImage shown = picture(window.view(), 96);
    fixture.save(window, "apart.xisf");
    const auto written = fixture.stored("apart.xisf");
    REQUIRE(written.has_value());
    CHECK(written->name == starbench::app::per_channel_function_name);
    CHECK(written->channels ==
          starbench::display_function_of(window.view().shown_display_stretch().transfers).channels);
    ImageWindow& apart = fixture.open("apart.xisf");
    CHECK(apart.view().display_stretch());
    CHECK_FALSE(apart.view().link_channels());
    CHECK(apart.view().shown_display_stretch().from_file);
    CHECK(apart.view().shown_display_stretch().per_channel);
    CHECK(picture(apart.view(), 96) == shown);
    CHECK_FALSE(fixture.linked_action().isChecked());
    // Saved again unchanged: the file's own function, name and all.
    fixture.save(apart, "apart_again.xisf");
    CHECK(fixture.stored("apart_again.xisf") == written);

    // The user links the channels of that window: the rule decides, linked, and Save As records
    // the transfers applied, without the name.
    apart.view().set_link_channels(true);
    Fixture::settle();
    CHECK_FALSE(apart.view().shown_display_stretch().from_file);
    CHECK(apart.view().shown_display_stretch().transfers ==
          starbench::suggest_display_transfers(*apart.session().statistics()));
    fixture.save(apart, "linked_again.xisf");
    const auto relinked = fixture.stored("linked_again.xisf");
    REQUIRE(relinked.has_value());
    CHECK(relinked->name.empty());
    CHECK(fixture.open("linked_again.xisf").view().link_channels());

    // Saved linked: no name, and it opens linked.
    ImageWindow& linked = fixture.open(image, "plain.xisf");
    linked.view().set_display_stretch(true);
    fixture.save(linked, "linked.xisf");
    REQUIRE(fixture.stored("linked.xisf").has_value());
    CHECK(fixture.stored("linked.xisf")->name.empty());
    CHECK(fixture.open("linked.xisf").view().link_channels());

    // Older files: without a function, with an unnamed one, or with one of another program
    // whose components differ a little, all open linked.
    CHECK(fixture.open(image, "none.xisf").view().link_channels());
    CHECK(fixture.open(image, "none.fits").view().link_channels());
    Image older = image;
    DisplayFunction function;
    for (std::size_t c = 0; c < 3; ++c) {
        function.channels[c] = starbench::DisplayFunctionChannel{
            .midtones = 0.02 + 0.003 * static_cast<double>(c), .shadows = 0.002, .highlights = 1.0};
    }
    older.metadata().display_function = function;
    ImageWindow& unnamed = fixture.open(older, "unnamed.xisf");
    CHECK(unnamed.view().link_channels());
    CHECK(unnamed.view().shown_display_stretch().from_file);
    CHECK(fixture.linked_action().isChecked());
    function.name = "AutoStretch";
    older.metadata().display_function = function;
    CHECK(fixture.open(older, "named.xisf").view().link_channels());
}

TEST_CASE("stretch channels: what shows the image as its window does follows",
          "[app][display][stretch_channels][mcp]") {
    Fixture fixture("follow");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    view.set_display_stretch(true);
    view.set_link_channels(false);
    Fixture::settle();

    // The picture of a minimised window and the document's display transformation (what an
    // export as shown takes).
    CHECK(neutral(median_levels(picture(view, 120))));
    CHECK(view.document_display_stretch().per_channel);
    CHECK(view.document_display_stretch().transfers == view.shown_display_stretch().transfers);

    // A preview in the window keeps the transfers of the state it starts from, per channel.
    QObject owner;
    const starbench::Process& blur = starbench::app::test::process("gaussian_blur");
    window.session().show_preview(&owner, blur, blur.default_parameters(),
                                  starbench::app::ComputeDevices::cpu());
    REQUIRE(wait_until([&] { return window.session().shown().preview_result; }));
    CHECK(view.shown_display_stretch().per_channel);
    CHECK(view.shown_display_stretch().transfers == view.document_display_stretch().transfers);
    window.session().end_preview(&owner);
    Fixture::settle();

    // render_view of the MCP server takes the channels as the window does.
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto render = [&] {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        const int id = workspace.images().front().id;
        tools.call(QStringLiteral("render_view"),
                   {{QStringLiteral("image"), id}, {QStringLiteral("max_size"), 120}}, client,
                   [result](auto value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        REQUIRE_FALSE((*result)->error);
        const QByteArray png = QByteArray::fromBase64(
            (*result)->content[0].toObject().value(QStringLiteral("data")).toString().toLatin1());
        return std::make_pair((*result)->structured.toObject(), QImage::fromData(png, "PNG"));
    };
    const auto [apart_described, apart_png] = render();
    CHECK(apart_described.value(QStringLiteral("linked_channels")) == false);
    CHECK(neutral(median_levels(apart_png)));
    view.set_link_channels(true);
    const auto [linked_described, linked_png] = render();
    CHECK(linked_described.value(QStringLiteral("linked_channels")) == true);
    CHECK_FALSE(neutral(median_levels(linked_png)));
}
