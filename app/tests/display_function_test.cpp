// SPDX-License-Identifier: GPL-3.0-or-later

// The display function of XISF files in the program (display_stretch.h, "Display function of
// the file" and "Saving"): a window of a file saved with a screen stretch opens with the display
// stretch on and shows the stored function, range expansion included, while it shows the state
// the file holds; Save As records the display stretch applied to the document's state; the
// picture survives a save and a load; and the samples never change.

#include "app_test_support.h"
#include "display_stretch.h"
#include "file_io.h"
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
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::DisplayFunction;
using starbench::DisplayFunctionChannel;
using starbench::DisplayTransfer;
using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::StepResult;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// A linear image like a stacked one: a dim background with a little uniform noise, a level per
/// channel, and some stars; made with a fixed hash, so that it is the same everywhere.
Image linear_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    std::uint32_t state = 12345U;
    const auto next = [&state] {
        state = state * 1664525U + 1013904223U;
        return static_cast<float>(state >> 8U) / static_cast<float>(1U << 24U);
    };
    for (std::size_t c = 0; c < channels; ++c) {
        for (float& sample : image.plane(c)) {
            sample = 0.002F + 0.0004F * static_cast<float>(c) + 0.0006F * next();
        }
    }
    for (std::size_t star = 0; star < 12; ++star) {
        const auto x = static_cast<std::size_t>(next() * static_cast<float>(width - 1));
        const auto y = static_cast<std::size_t>(next() * static_cast<float>(height - 1));
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, y, c) = 0.8F;
        }
    }
    return image;
}

/// A display function as other programs write it: the same stretch for red, green and blue,
/// the identity for the lightness.
DisplayFunction screen_stretch() {
    DisplayFunction function;
    for (std::size_t c = 0; c < 3; ++c) {
        function.channels[c] =
            DisplayFunctionChannel{.midtones = 0.0123 + 0.001 * static_cast<double>(c),
                                   .shadows = 0.0015,
                                   .highlights = 1.0};
    }
    function.name = "AutoStretch";
    return function;
}

/// The screen stretch with a range expansion in each shown component: a lifted black, a lowered
/// white, both, and a lightness that is not the identity.
DisplayFunction expanded_stretch() {
    DisplayFunction function = screen_stretch();
    function.channels[0].low = -0.1;
    function.channels[0].high = 1.2;
    function.channels[1].low = -0.05;
    function.channels[2].high = 1.5;
    function.channels[3] = DisplayFunctionChannel{0.3, 0.01, 0.95, -0.1, 1.1};
    return function;
}

/// The value a component of a display function shows for a sample, as the XISF Version 1.0
/// Specification defines it (section 8.5.6, equations 5 to 8): clipping, midtones transfer and
/// expansion in this order, in double precision, rounded once to float as the display rounds.
float specified_value(float sample, const DisplayFunctionChannel& f) {
    const auto v = static_cast<double>(sample);
    double x = 0.0;
    if (f.shadows == f.highlights) {
        x = f.shadows;
    } else if (v < f.shadows) {
        x = 0.0;
    } else if (v > f.highlights) {
        x = 1.0;
    } else {
        x = (v - f.shadows) / (f.highlights - f.shadows);
    }
    const double m = f.midtones;
    double y = 0.0;
    if (x == 0.0) {
        y = 0.0;
    } else if (x == m) {
        y = 0.5;
    } else if (x == 1.0) {
        y = 1.0;
    } else {
        y = ((m - 1.0) * x) / ((2.0 * m - 1.0) * x - m);
    }
    return static_cast<float>((y - f.low) / (f.high - f.low));
}

/// The 8-bit level of a shown value, as starbench/display.h defines it.
int level_of(float value) {
    return static_cast<int>(std::floor(static_cast<double>(value) * 255.0 + 0.5));
}

/// A main window of 1366 by 768 on the offscreen platform, the MCP tools over it, and a
/// directory for its files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_display_function_") + name)),
          settings(QStringLiteral("display-function-") + QString::fromLatin1(name)) {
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

    /// Saves the image of the window as File > Save As does, as XISF of the sample format.
    void save(ImageWindow& image_window, const std::string& file,
              starbench::SampleFormat samples = starbench::SampleFormat::float32) {
        const auto formats = starbench::app::save_formats();
        const auto format = std::find_if(formats.begin(), formats.end(), [&](const auto& each) {
            return each.format == starbench::FileFormat::xisf && each.samples == samples;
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

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

/// Applies a process to the image of the window and waits for the step.
void apply(ImageWindow& window, const char* process, starbench::ParameterSet parameters) {
    ImageSession& session = window.session();
    QObject owner;
    REQUIRE(session.apply(&owner, starbench::app::test::process(process), parameters, cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    Fixture::settle();
}

void undo(ImageWindow& window) {
    QObject owner;
    REQUIRE(window.session().undo(&owner));
    REQUIRE(wait_until([&] { return !window.session().busy(); }));
    Fixture::settle();
}

starbench::ParameterSet blur() {
    starbench::ParameterSet parameters =
        starbench::app::test::process("gaussian_blur").default_parameters();
    parameters.set("radius", 1.0);
    return parameters;
}

/// The tooltip of the cell of the display stretch in the window's bar.
QString stretch_tip(const ImageWindow& window) {
    return window.title_bar_contents().cells.at(window.stretch_cell()).tip;
}

/// Whether the view brightens what it shows: the display stretch on, with transfers.
bool brightened(const ImageView& view) {
    const starbench::app::DisplayStretch stretch = view.shown_display_stretch();
    return stretch.on && !stretch.transfers.empty();
}

/// The picture of the whole image as the view converts it, independent of the window's size.
QImage picture(const ImageView& view) { return view.thumbnail(160).render(); }

/// The largest difference of a colour channel between two pictures of one size.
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

} // namespace

TEST_CASE("display function: the switch after loading", "[app][display_function]") {
    Fixture fixture("switch");
    const Image image = linear_image(96, 64, 3);

    // Without one, and from FITS: off, as for any image.
    ImageWindow& plain = fixture.open(image, "plain.xisf");
    CHECK_FALSE(plain.view().display_stretch());
    CHECK_FALSE(plain.session().file_display_function().has_value());
    ImageWindow& fits = fixture.open(image, "plain.fits");
    CHECK_FALSE(fits.view().display_stretch());

    // The identity: off.
    Image identity = image;
    identity.metadata().display_function = DisplayFunction{};
    ImageWindow& identity_window = fixture.open(identity, "identity.xisf");
    CHECK_FALSE(identity_window.view().display_stretch());

    // A screen stretch: on, showing the stored function, and the tooltip says where it comes
    // from.
    Image stretched = image;
    stretched.metadata().display_function = screen_stretch();
    ImageWindow& window = fixture.open(stretched, "stretched.xisf");
    ImageView& view = window.view();
    CHECK(view.display_stretch());
    CHECK(brightened(view));
    CHECK(view.shown_display_stretch().from_file);
    CHECK(stretch_tip(window).contains(QStringLiteral("display function saved in its file")));
    CHECK(window.session().file_display_function() == screen_stretch());

    // The picture is the image with the stored transfers.
    ImageView::Thumbnail expected = view.thumbnail(160);
    CHECK(expected.transfers == starbench::display_transfers_of(screen_stretch(), 3));
    const auto suggested = starbench::suggest_display_transfers(starbench::image_statistics(image));
    CHECK(expected.transfers != suggested);

    // A step changes the state: the program's own rule; undo brings the stored function back.
    apply(window, "gaussian_blur", blur());
    CHECK(brightened(view));
    CHECK_FALSE(view.shown_display_stretch().from_file);
    CHECK_FALSE(stretch_tip(window).contains(QStringLiteral("saved in its file")));
    CHECK(view.thumbnail(160).transfers ==
          starbench::suggest_display_transfers(*window.session().statistics()));
    undo(window);
    CHECK(view.shown_display_stretch().from_file);
    CHECK(picture(view) == expected.render());

    // A stretch switches the display stretch off; its undo brings it back, with the stored
    // function for the state the file holds.
    apply(window, "auto_stretch",
          starbench::app::test::process("auto_stretch").default_parameters());
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(view.shown_display_stretch().on);
    undo(window);
    CHECK(view.display_stretch());
    CHECK(view.shown_display_stretch().from_file);
    CHECK(picture(view) == expected.render());

    // A preview is shown with the display stretch of the state it starts from: here the
    // stored function.
    QObject owner;
    window.session().show_preview(&owner, starbench::app::test::process("gaussian_blur"), blur(),
                                  cpu());
    REQUIRE(wait_until([&] { return window.session().shown().preview_result; }));
    CHECK(view.shown_display_stretch().from_file);
    CHECK(view.thumbnail(160).transfers == expected.transfers);
    window.session().end_preview(&owner);
    Fixture::settle();
    CHECK(view.shown_display_stretch().from_file);

    // Hiding the layer is no step, but what is shown is not the state the file holds.
    CHECK(window.session().at_opened_state());
    const starbench::LayerId layer = window.session().document().active_layer();
    REQUIRE(window.session().set_layer_visible(&owner, layer, false));
    REQUIRE(wait_until([&] { return !window.session().busy(); }));
    CHECK_FALSE(window.session().at_opened_state());
    CHECK_FALSE(view.shown_display_stretch().from_file);
    REQUIRE(window.session().set_layer_visible(&owner, layer, true));
    REQUIRE(wait_until([&] { return !window.session().busy(); }));
    CHECK(window.session().at_opened_state());

    // Switched off and on again by the user: the stored function again.
    view.set_display_stretch(false);
    CHECK_FALSE(view.shown_display_stretch().on);
    view.set_display_stretch(true);
    CHECK(view.shown_display_stretch().from_file);

    // A copy of the state the file holds is the same picture; a copy of another state is not.
    ImageWindow* copy = fixture.window.duplicate_image(&window);
    REQUIRE(copy != nullptr);
    Fixture::settle();
    CHECK(copy->view().display_stretch());
    CHECK(copy->view().shown_display_stretch().from_file);
    apply(window, "gaussian_blur", blur());
    ImageWindow* other_state = fixture.window.duplicate_image(&window);
    REQUIRE(other_state != nullptr);
    Fixture::settle();
    CHECK_FALSE(other_state->session().file_display_function().has_value());
    CHECK(brightened(other_state->view()));
    CHECK_FALSE(other_state->view().shown_display_stretch().from_file);
}

TEST_CASE("display function: a range expansion is shown as the specification's formula says",
          "[app][display_function]") {
    Fixture fixture("expansion");
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    CAPTURE(channels);
    // 96 by 64 pixels shown in a picture of 96 by 64 at scale 1: one image pixel per picture
    // pixel, so that each picture pixel is the formula applied to one sample.
    const Image image = linear_image(96, 64, channels);
    Image file = image;
    file.metadata().display_function = expanded_stretch();
    ImageWindow& window = fixture.open(file, "expanded.xisf");
    ImageView& view = window.view();
    REQUIRE(view.shown_display_stretch().from_file);
    const ImageView::Thumbnail thumbnail = view.thumbnail(96);
    REQUIRE(thumbnail.size == QSize(96, 64));
    REQUIRE(thumbnail.scale == 1.0);
    const QImage shown = thumbnail.render();

    const DisplayFunction function = expanded_stretch();
    const std::size_t shown_channels = channels >= 3 ? 3 : 1;
    int lowest_background = 255;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 96; ++x) {
            const QRgb pixel = shown.pixel(x, y);
            const int levels[3] = {qRed(pixel), qGreen(pixel), qBlue(pixel)};
            for (std::size_t c = 0; c < 3; ++c) {
                const std::size_t source = shown_channels == 1 ? 0 : c;
                const float sample =
                    image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), source);
                const int expected = level_of(specified_value(sample, function.channels[source]));
                INFO("pixel " << x << ", " << y << ", channel " << c << ", sample " << sample);
                REQUIRE(levels[c] == expected);
            }
            lowest_background = std::min(lowest_background, levels[0]);
        }
    }
    // The expansion is visible: in red, the darkest pixel is no darker than the black the
    // function lifts to, 0.1 / 1.3 (20 in 8 bits), and the picture is not the one without it.
    CHECK(lowest_background >= 20);
    DisplayFunction without = function;
    for (DisplayFunctionChannel& component : without.channels) {
        component.low = 0.0;
        component.high = 1.0;
    }
    ImageView::Thumbnail unexpanded = thumbnail;
    unexpanded.transfers = starbench::display_transfers_of(without, shown_channels);
    CHECK(largest_difference(unexpanded.render(), shown) >= 20);

    // The colour of a paint tool is shown as the picture shows it: 0 is the lifted black.
    const QColor black = view.display_colour(std::vector<double>(channels, 0.0));
    CHECK(black.red() == level_of(specified_value(0.0F, function.channels[0])));
    if (shown_channels == 3) {
        CHECK(black.green() == level_of(specified_value(0.0F, function.channels[1])));
        CHECK(black.blue() == 0);
    }

    // Saved unchanged, the file keeps l and r bit for bit and opens with the same picture.
    fixture.save(window, "expanded_again.xisf");
    const auto written = fixture.stored("expanded_again.xisf");
    REQUIRE(written.has_value());
    CHECK(*written == function);
    for (std::size_t c = 0; c < 4; ++c) {
        CHECK(std::bit_cast<std::uint64_t>(written->channels[c].low) ==
              std::bit_cast<std::uint64_t>(function.channels[c].low));
        CHECK(std::bit_cast<std::uint64_t>(written->channels[c].high) ==
              std::bit_cast<std::uint64_t>(function.channels[c].high));
    }
    ImageWindow& again = fixture.open("expanded_again.xisf");
    CHECK(again.view().shown_display_stretch().from_file);
    CHECK(again.view().thumbnail(96).render() == shown);
    CHECK(identical(*again.session().image(), image));
}

TEST_CASE("display function: a function a transfer cannot show leaves the rule to decide",
          "[app][display_function]") {
    Fixture fixture("unshowable");
    const Image image = linear_image(96, 64, 1);
    Image flat = image;
    DisplayFunction function;
    function.channels[0].shadows = 0.3;
    function.channels[0].highlights = 0.3;
    flat.metadata().display_function = function;
    ImageWindow& window = fixture.open(flat, "flat.xisf");
    CHECK(window.view().display_stretch());
    CHECK(brightened(window.view()));
    CHECK_FALSE(window.view().shown_display_stretch().from_file);
    // Only the lightness differs from the identity: on, by the rule as well.
    Image lightness = image;
    DisplayFunction lightness_only;
    lightness_only.channels[3].midtones = 0.2;
    lightness.metadata().display_function = lightness_only;
    ImageWindow& other = fixture.open(lightness, "lightness.xisf");
    CHECK(other.view().display_stretch());
    CHECK_FALSE(other.view().shown_display_stretch().from_file);

    // Saved unchanged, both keep the function of their file; after a step, the transfers
    // applied.
    fixture.save(window, "flat_again.xisf");
    CHECK(fixture.stored("flat_again.xisf") == function);
    fixture.save(other, "lightness_again.xisf");
    CHECK(fixture.stored("lightness_again.xisf") == lightness_only);
    apply(window, "gaussian_blur", blur());
    const std::vector<DisplayTransfer> shown = window.view().thumbnail(160).transfers;
    REQUIRE(shown.size() == 1);
    fixture.save(window, "flat_blurred.xisf");
    CHECK(fixture.stored("flat_blurred.xisf") == starbench::display_function_of(shown));
}

TEST_CASE("display function: what Save As writes", "[app][display_function]") {
    Fixture fixture("save");
    const Image image = linear_image(96, 64, 3);
    Image stretched = image;
    stretched.metadata().display_function = screen_stretch();
    starbench::save_image(stretched, fixture.directory / "stretched.xisf");

    SECTION("loaded and saved without touching the switch: what the file had") {
        ImageWindow& window = fixture.open("stretched.xisf");
        fixture.save(window, "again.xisf");
        CHECK(fixture.stored("again.xisf") == screen_stretch());
        // Also with range expansion, which the view shows, and a lightness, which it does not.
        const DisplayFunction expanded = expanded_stretch();
        Image with_expansion = image;
        with_expansion.metadata().display_function = expanded;
        ImageWindow& other = fixture.open(with_expansion, "expanded.xisf");
        CHECK(other.view().shown_display_stretch().from_file);
        fixture.save(other, "expanded_again.xisf");
        CHECK(fixture.stored("expanded_again.xisf") == expanded);
    }

    SECTION("on and applied by the program's rule: the transfers in use") {
        ImageWindow& window = fixture.open("stretched.xisf");
        apply(window, "gaussian_blur", blur());
        const std::vector<DisplayTransfer> shown = window.view().thumbnail(160).transfers;
        REQUIRE(shown.size() == 3);
        fixture.save(window, "blurred.xisf");
        const auto written = fixture.stored("blurred.xisf");
        REQUIRE(written.has_value());
        CHECK(*written == starbench::display_function_of(shown));
        CHECK(written->channels[3].identity());
        CHECK(written->name.empty());

        // A preview is not saved, and neither is its display stretch: the preview of a
        // stretch is shown as it is, and the file gets the display stretch of the image.
        QObject owner;
        window.session().show_preview(
            &owner, starbench::app::test::process("midtone_stretch"),
            starbench::app::test::process("midtone_stretch").default_parameters(), cpu());
        REQUIRE(wait_until([&] { return window.session().shown().preview_result; }));
        CHECK(window.view().shown_display_stretch().aside);
        CHECK(window.view().shown_display_stretch().transfers.empty());
        CHECK(window.view().document_display_stretch().transfers == shown);
        fixture.save(window, "during_preview.xisf");
        CHECK(fixture.stored("during_preview.xisf") == written);
        window.session().end_preview(&owner);
    }

    SECTION("off: none") {
        ImageWindow& window = fixture.open("stretched.xisf");
        window.view().set_display_stretch(false);
        fixture.save(window, "off.xisf");
        CHECK_FALSE(fixture.stored("off.xisf").has_value());
    }

    SECTION("on, but the rule gives the identity: none") {
        ImageWindow& window = fixture.open("stretched.xisf");
        // A strong stretch takes the background far above the rule's target.
        starbench::ParameterSet strong =
            starbench::app::test::process("midtone_stretch").default_parameters();
        strong.set("midtone", 0.001);
        apply(window, "midtone_stretch", strong);
        // The stretch switched the display stretch off; the user switches it on again.
        REQUIRE_FALSE(window.view().display_stretch());
        window.view().set_display_stretch(true);
        REQUIRE(window.view().shown_display_stretch().on);
        REQUIRE(window.view().shown_display_stretch().transfers.empty());
        fixture.save(window, "bright.xisf");
        CHECK_FALSE(fixture.stored("bright.xisf").has_value());
    }

    SECTION("an image without one, switched on: its transfers; FITS has no place for it") {
        ImageWindow& window = fixture.open(image, "plain.xisf");
        window.view().set_display_stretch(true);
        const auto shown = window.view().thumbnail(160).transfers;
        fixture.save(window, "switched_on.xisf");
        CHECK(fixture.stored("switched_on.xisf") == starbench::display_function_of(shown));
        const auto formats = starbench::app::save_formats();
        fixture.window.activate(&window);
        fixture.window.save_active_image(text_of(fixture.directory / "switched_on.fits"),
                                         formats.front());
        REQUIRE(wait_until([&] { return !window.session().busy(); }));
        CHECK_FALSE(fixture.stored("switched_on.fits").has_value());
    }
}

TEST_CASE("display function: the picture survives saving and loading, the samples never change",
          "[app][display_function]") {
    Fixture fixture("round_trip");
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    CAPTURE(channels);
    const Image image = linear_image(96, 64, channels);
    ImageWindow& window = fixture.open(image, "linear.xisf");

    // On, save, load: on, with the same picture.
    window.view().set_display_stretch(true);
    REQUIRE(brightened(window.view()));
    const QImage shown = picture(window.view());
    fixture.save(window, "on.xisf");
    ImageWindow& loaded = fixture.open("on.xisf");
    CHECK(loaded.view().display_stretch());
    CHECK(loaded.view().shown_display_stretch().from_file);
    CHECK(picture(loaded.view()) == shown);
    CHECK(identical(*loaded.session().image(), *window.session().image()));
    // With 16-bit samples the picture differs only by the rounding of the samples.
    fixture.save(window, "on16.xisf", starbench::SampleFormat::uint16);
    ImageWindow& loaded16 = fixture.open("on16.xisf");
    CHECK(loaded16.view().shown_display_stretch().from_file);
    CHECK(largest_difference(picture(loaded16.view()), shown) <= 2);

    // Saved again unchanged: the same function, exactly.
    fixture.save(loaded, "on_again.xisf");
    CHECK(fixture.stored("on_again.xisf") == fixture.stored("on.xisf"));

    // Off, save, load: off.
    window.view().set_display_stretch(false);
    fixture.save(window, "off.xisf");
    ImageWindow& off = fixture.open("off.xisf");
    CHECK_FALSE(off.view().display_stretch());

    // Whatever was shown and saved, the samples are those of the image.
    for (const char* file : {"on.xisf", "on_again.xisf", "off.xisf"}) {
        INFO(file);
        Image read = starbench::load_image(fixture.directory / file);
        read.metadata() = {};
        CHECK(identical(read, image));
    }
    for (ImageWindow* each : {&window, &loaded, &off}) {
        CHECK(identical(*each->session().image(), image));
    }
}

TEST_CASE("display function: the MCP tools", "[app][display_function][mcp]") {
    Fixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& tool, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        tools.call(tool, arguments, client, [result](auto value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        REQUIRE_FALSE((*result)->error);
        return (*result)->structured.toObject();
    };
    const Image image = linear_image(96, 64, 3);
    Image stretched = image;
    stretched.metadata().display_function = screen_stretch();
    fixture.open(image, "plain.xisf");
    ImageWindow& window = fixture.open(stretched, "stretched.xisf");

    const QJsonArray images =
        call(QStringLiteral("list_images"), {}).value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 2);
    CHECK_FALSE(images[0].toObject().contains(QStringLiteral("file_display_function")));
    CHECK(images[1].toObject().value(QStringLiteral("file_display_function")) == true);

    // save_image writes what Save As writes from the window.
    const int id = images[1].toObject().value(QStringLiteral("id")).toInt();
    call(QStringLiteral("save_image"),
         {{QStringLiteral("image"), id},
          {QStringLiteral("path"), text_of(fixture.directory / "by_tool.xisf")}});
    CHECK(fixture.stored("by_tool.xisf") == screen_stretch());
    window.view().set_display_stretch(false);
    call(QStringLiteral("save_image"),
         {{QStringLiteral("image"), id},
          {QStringLiteral("path"), text_of(fixture.directory / "by_tool_off.xisf")}});
    CHECK_FALSE(fixture.stored("by_tool_off.xisf").has_value());
}
