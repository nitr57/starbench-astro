// SPDX-License-Identifier: GPL-3.0-or-later

// New Layer from Another Image: the submenu of the other open images in the Layer menu, the New
// Layer button of the layers panel and its context menu, which images fit, the layer it makes
// (the other image's composite bit for bit, named after it, above the active layer, one step
// that undo and redo take back, independent of its source afterwards), images of another size
// or another pixel scale refused on every path, a grey image into colour and a colour one into
// grey by its luminance, stars over a starless image with Add and Screen, and the MCP tool
// add_layer_from_image.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QMenu>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::BlendMode;
using starbench::Document;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::LayerId;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::LayerActions;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::StepResult;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 40;
constexpr std::size_t height = 30;

/// A smooth starless sky, from plain formulas: no random numbers.
Image starless_image(std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = 0.05F + 0.002F * static_cast<float>(x) +
                                    0.003F * static_cast<float>(y) + 0.01F * static_cast<float>(c);
            }
        }
    }
    return image;
}

/// A few stars on black, of other brightness in each channel.
Image stars_image(std::size_t channels, std::size_t w = width, std::size_t h = height) {
    Image image(w, h, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < h; ++y) {
            for (std::size_t x = 0; x < w; ++x) {
                if ((7 * x + 3 * y) % 11 == 0) {
                    image.at(x, y, c) = 0.6F - 0.1F * static_cast<float>(c);
                }
            }
        }
    }
    return image;
}

/// The image with these header keywords.
Image with_keywords(Image image, std::vector<HeaderKeyword> keywords) {
    image.metadata().keywords = std::move(keywords);
    return image;
}

/// Header keywords of a camera with pixels of size micrometres behind a focal length in
/// millimetres, binned or not: 206.265 * size / focal length arcseconds per pixel.
std::vector<HeaderKeyword> camera(double focal_length, double size, std::int64_t binning = 1) {
    std::vector<HeaderKeyword> keywords{{"FOCALLEN", focal_length, ""}, {"XPIXSZ", size, ""}};
    if (binning != 1) {
        keywords.push_back({"XBINNING", binning, ""});
    }
    return keywords;
}

/// Whether two images have bit-identical samples, whatever their metadata.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

/// Starts one change of the session with an owner of its own and waits until it has ended.
StepResult run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> outcome;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const StepResult& result) {
                         if (from == &owner) {
                             outcome = result;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return outcome.has_value() && !session.busy(); }));
    return *outcome;
}

/// Starts a change that the session must refuse; returns its reason.
QString refused(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    QString reason;
    QObject::connect(&session, &ImageSession::step_refused, &owner,
                     [&](QObject* from, const QString& text) {
                         if (from == &owner) {
                             reason = text;
                         }
                     });
    const auto steps = session.document().history().size();
    CHECK_FALSE(start(&owner));
    CHECK(session.document().history().size() == steps);
    CHECK_FALSE(reason.isEmpty());
    return reason;
}

/// A main window shown offscreen, with images opened from files of the given names.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_layer_from_image_") + name)),
          settings(QStringLiteral("layer-from-image-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Saves the image as name.fits, opens it and returns its window.
    ImageWindow& open(const char* name, const Image& image) {
        const auto file = directory / (std::string(name) + ".fits");
        starbench::save_image(image, file);
        const std::size_t count = window.image_windows().size();
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == count + 1;
        }));
        return *window.image_windows().back();
    }

    LayersPanel& panel() const { return window.layers_panel(); }
    LayerActions& actions() const { return window.layers_panel().actions(); }

    /// The entries of the submenu of other images, as it lists them when it shows.
    QList<QAction*> entries() const {
        actions().fill_image_menu();
        return actions().image_menu()->actions();
    }

    QAction* entry(const QString& text) const {
        for (QAction* action : entries()) {
            if (action->text() == text) {
                return action;
            }
        }
        return nullptr;
    }

    /// Triggers the entry of the submenu and waits until its step has ended.
    void choose(ImageSession& session, const QString& text) const {
        QAction* action = entry(text);
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        const auto steps = session.document().history().size();
        action->trigger();
        REQUIRE(wait_until(
            [&] { return !session.busy() && session.document().history().size() == steps + 1; }));
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
};

} // namespace

TEST_CASE("layer from image: the command is in the Layer menu, the New Layer button and the "
          "context menu, and lists the other open images",
          "[app][layers][layer_from_image]") {
    Fixture fixture("menus");
    ImageWindow& starless = fixture.open("M42", starless_image(3));
    QMenu* images = fixture.actions().image_menu();
    REQUIRE(images != nullptr);
    QAction* submenu = images->menuAction();
    CHECK(images->title() == QStringLiteral("New Layer from Ano&ther Image"));

    // One action, reached from the three places, next to New Pixel Layer from Image.
    const QList<QAction*> menu = fixture.window.layer_menu()->actions();
    const auto at = menu.indexOf(submenu);
    REQUIRE(at > 0);
    CHECK(menu[at - 1] == fixture.actions().action(QStringLiteral("new_pixel_layer")));
    auto* new_button = fixture.panel().findChild<QToolButton*>(QStringLiteral("layers_new"));
    REQUIRE(new_button != nullptr);
    const QList<QAction*> news = new_button->menu()->actions();
    const auto button_at = news.indexOf(submenu);
    REQUIRE(button_at > 0);
    CHECK(news[button_at - 1] == fixture.actions().action(QStringLiteral("new_pixel_layer")));
    const std::unique_ptr<QMenu> context = fixture.panel().context_menu(0);
    REQUIRE(context != nullptr);
    CHECK(context->actions().contains(submenu));

    // Alone, the image has nothing to take a layer from: disabled, with the reason as its tip.
    CHECK_FALSE(submenu->isEnabled());
    CHECK(submenu->toolTip().contains(QStringLiteral("No other image is open")));
    CHECK(fixture.entries().isEmpty());

    // Another image of two channels only, which has no rule: disabled, saying why.
    fixture.open("pair", stars_image(2));
    fixture.window.activate(&starless);
    CHECK_FALSE(submenu->isEnabled());
    CHECK(submenu->toolTip() ==
          QStringLiteral("pair has 2 channels and M42 has 3; a layer from another image needs "
                         "the same number of channels, or a single one."));
    QAction* pair = fixture.entry(QStringLiteral("pair (2 channels)"));
    REQUIRE(pair != nullptr);
    CHECK_FALSE(pair->isEnabled());

    // An image of another size does not fit either: disabled, saying both sizes; with two
    // misfits the submenu says what fits.
    fixture.open("small", stars_image(3, 20, 15));
    fixture.window.activate(&starless);
    CHECK_FALSE(submenu->isEnabled());
    CHECK(submenu->toolTip() ==
          QStringLiteral("None of the other open images fits: a layer from another image needs "
                         "the size of M42, 40 × 30 pixels, its pixel scale where both images give "
                         "one, and its channels or a single one."));
    QAction* small = fixture.entry(QStringLiteral("small (20 × 15: another size)"));
    REQUIRE(small != nullptr);
    CHECK_FALSE(small->isEnabled());
    CHECK(small->toolTip() == QStringLiteral("small is 20 × 15 pixels and M42 is 40 × 30; a layer "
                                             "from another image needs the same size."));

    // An image that fits enables it; the misfits stay listed, disabled.
    fixture.open("M42_stars", stars_image(3));
    fixture.window.activate(&starless);
    CHECK(submenu->isEnabled());
    CHECK(submenu->toolTip() == submenu->statusTip());
    CHECK(submenu->statusTip().contains(QStringLiteral("Add for a linear image")));
    CHECK(submenu->statusTip().contains(QStringLiteral("of the same size and pixel scale")));
    QStringList texts;
    for (QAction* entry : fixture.entries()) {
        texts << entry->text();
    }
    CHECK(texts == QStringList{QStringLiteral("pair (2 channels)"),
                               QStringLiteral("small (20 × 15: another size)"),
                               QStringLiteral("M42_stars")});
    CHECK_FALSE(fixture.entry(QStringLiteral("small (20 × 15: another size)"))->isEnabled());
    CHECK(fixture.entry(QStringLiteral("M42_stars"))->isEnabled());
    CHECK(fixture.entry(QStringLiteral("M42_stars"))->toolTip() ==
          QStringLiteral("Adds what M42_stars shows as a layer above the active one."));

    // Closing the image that fits disables it again.
    fixture.window.close_image_window(fixture.window.image_windows().back());
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 3; }));
    fixture.window.activate(&starless);
    REQUIRE(wait_until([&] { return !submenu->isEnabled(); }));
}

TEST_CASE("layer from image: the composite of the other image becomes a layer above the active "
          "one, as one step, independent of its source",
          "[app][layers][layer_from_image]") {
    Fixture fixture("layer");
    ImageWindow& stars_window = fixture.open("M42_stars", stars_image(3));
    ImageWindow& starless_window = fixture.open("M42", starless_image(3));
    ImageSession& stars = stars_window.session();
    ImageSession& starless = starless_window.session();

    // The source's composite is not its first layer: a black layer at half opacity above it
    // halves the stars, so the layer must hold what the window shows, all layers flattened.
    run(stars, [&](QObject* owner) { return stars.add_pixel_layer(owner, false); });
    const LayerId black = stars.document().active_layer();
    run(stars, [&](QObject* owner) { return stars.set_layer_opacity(owner, black, 0.5); });
    const std::shared_ptr<const Image> composite = stars.image();
    REQUIRE_FALSE(same_samples(*composite, *stars.document().layer_at(0).pixels()));

    // The active layer of the starless image is its bottom one, with a layer above it.
    const LayerId base = starless.document().active_layer();
    run(starless, [&](QObject* owner) { return starless.add_pixel_layer(owner, true); });
    const LayerId top = starless.document().active_layer();
    QObject chooser;
    REQUIRE(starless.set_active_layer(&chooser, base));
    fixture.window.activate(&starless_window);
    const auto position = starless.document().history_position();

    fixture.choose(starless, QStringLiteral("M42_stars"));
    const Document& document = starless.document();
    REQUIRE(document.layer_count() == 3);
    const LayerId added = document.active_layer();
    CHECK(document.position_of(added) == document.position_of(base) + 1);
    CHECK(document.position_of(top) == 2);
    const starbench::Layer& layer = document.layer(added);
    CHECK(layer.name() == "M42_stars");
    CHECK(layer.kind() == starbench::LayerKind::pixel);
    CHECK(layer.blend_mode() == BlendMode::normal);
    CHECK(layer.opacity() == 1.0);
    CHECK(layer.mask() == nullptr);
    CHECK(same_samples(*layer.pixels(), *composite));
    CHECK(document.history().back().description ==
          "Add the pixel layer 'M42_stars' from 'M42_stars'");
    CHECK(document.history_position() == position + 1);
    // The panel lists it, active, and the menu says what undo undoes.
    CHECK(fixture.panel().model().rowCount() == 3);
    CHECK(fixture.panel().model().active_row() == 1);
    CHECK(starless.undo_description() == std::optional<QString>(QStringLiteral(
                                             "Add the pixel layer 'M42_stars' from 'M42_stars'")));

    // Undo and redo, one step.
    run(starless, [&](QObject* owner) { return starless.undo(owner); });
    CHECK(document.layer_count() == 2);
    CHECK(document.active_layer() == base);
    run(starless, [&](QObject* owner) { return starless.redo(owner); });
    REQUIRE(document.layer_count() == 3);
    CHECK(same_samples(*document.layer(added).pixels(), *composite));

    // Taken a second time, the name gets a number.
    fixture.choose(starless, QStringLiteral("M42_stars"));
    CHECK(document.layer(document.active_layer()).name() == "M42_stars 2");
    run(starless, [&](QObject* owner) { return starless.undo(owner); });

    // Changing the source, and closing it, leaves the layer as it is.
    run(stars, [&](QObject* owner) { return stars.remove_layer(owner, black); });
    REQUIRE_FALSE(same_samples(*stars.image(), *composite));
    CHECK(same_samples(*document.layer(added).pixels(), *composite));
    fixture.window.close_image_window(&stars_window);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 1; }));
    CHECK(same_samples(*document.layer(added).pixels(), *composite));
    run(starless, [&](QObject* owner) { return starless.undo(owner); });
    run(starless, [&](QObject* owner) { return starless.redo(owner); });
    CHECK(same_samples(*document.layer(added).pixels(), *composite));
}

TEST_CASE("layer from image: stars over the starless image add up with Add and screen with Screen",
          "[app][layers][layer_from_image]") {
    Fixture fixture("blend");
    ImageWindow& stars_window = fixture.open("M42_stars", stars_image(3));
    ImageWindow& starless_window = fixture.open("M42", starless_image(3));
    ImageSession& starless = starless_window.session();
    const std::shared_ptr<const Image> below = starless.image();
    const std::shared_ptr<const Image> above = stars_window.session().image();

    fixture.choose(starless, QStringLiteral("M42_stars"));
    const LayerId layer = starless.document().active_layer();
    // As a normal layer it shows the stars alone, which says that the mode is still to be set.
    CHECK(same_samples(*starless.image(), *above));

    // The blend mode control of the panel, whose tips say which mode suits what.
    QComboBox* blend = fixture.panel().blend_box();
    REQUIRE(blend->isEnabled());
    CHECK(blend->toolTip().contains(QStringLiteral("Add for a linear image")));
    CHECK(blend->toolTip().contains(QStringLiteral("Screen for a stretched one")));
    const int add = blend->findData(static_cast<int>(BlendMode::add));
    const int screen = blend->findData(static_cast<int>(BlendMode::screen));
    REQUIRE(add >= 0);
    REQUIRE(screen >= 0);
    CHECK(blend->itemData(add, Qt::ToolTipRole).toString().contains(QStringLiteral("linear")));
    CHECK(
        blend->itemData(screen, Qt::ToolTipRole).toString().contains(QStringLiteral("stretched")));

    // The second action: Add, as the panel's choice sets it.
    blend->setCurrentIndex(add);
    emit blend->activated(add);
    REQUIRE(wait_until([&] {
        return !starless.busy() && starless.document().layer(layer).blend_mode() == BlendMode::add;
    }));
    const Image& added = *starless.image();
    for (std::size_t i = 0; i < added.samples().size(); ++i) {
        const double sum =
            static_cast<double>(below->samples()[i]) + static_cast<double>(above->samples()[i]);
        INFO(i);
        REQUIRE(std::abs(static_cast<double>(added.samples()[i]) - sum) <= 1e-7 * (1.0 + sum));
    }

    blend->setCurrentIndex(screen);
    emit blend->activated(screen);
    REQUIRE(wait_until([&] {
        return !starless.busy() &&
               starless.document().layer(layer).blend_mode() == BlendMode::screen;
    }));
    const Image& screened = *starless.image();
    for (std::size_t i = 0; i < screened.samples().size(); ++i) {
        const double b = below->samples()[i];
        const double s = above->samples()[i];
        INFO(i);
        REQUIRE(std::abs(static_cast<double>(screened.samples()[i]) - (b + s - b * s)) <= 1e-7);
    }
}

TEST_CASE("layer from image: a grey image goes into every channel, a colour one into a grey image "
          "as its luminance, and two channels are refused",
          "[app][layers][layer_from_image]") {
    Fixture fixture("channels");
    ImageWindow& grey_window = fixture.open("grey_stars", stars_image(1));
    ImageWindow& colour_window = fixture.open("M42", starless_image(3));
    fixture.open("pair", stars_image(2));
    fixture.window.activate(&colour_window);
    ImageSession& colour = colour_window.session();
    ImageSession& grey = grey_window.session();

    fixture.choose(colour, QStringLiteral("grey_stars"));
    const Image& pixels = *colour.document().layer(colour.document().active_layer()).pixels();
    REQUIRE(pixels.channels() == 3);
    const Image& source = *grey.image();
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::equal(pixels.plane(c).begin(), pixels.plane(c).end(), source.plane(0).begin()));
    }

    // Into the grey image, the colour one goes as its luminance, which the entry, the history
    // and the console say.
    fixture.window.activate(&grey_window);
    QAction* listed = fixture.entry(QStringLiteral("M42"));
    REQUIRE(listed != nullptr);
    CHECK(listed->isEnabled());
    CHECK(listed->toolTip() == QStringLiteral("Adds what M42 shows as a layer above the active "
                                              "one: as grey by its luminance."));
    const std::size_t logged = fixture.window.log().entries().size();
    fixture.choose(grey, QStringLiteral("M42"));
    const Image& luminance = *grey.document().layer(grey.document().active_layer()).pixels();
    REQUIRE(luminance.channels() == 1);
    const Image& rgb = *colour.image();
    for (std::size_t i = 0; i < luminance.plane_size(); ++i) {
        INFO(i);
        REQUIRE(luminance.plane(0)[i] ==
                static_cast<float>(0.2126 * static_cast<double>(rgb.plane(0)[i]) +
                                   0.7152 * static_cast<double>(rgb.plane(1)[i]) +
                                   0.0722 * static_cast<double>(rgb.plane(2)[i])));
    }
    CHECK(grey.document().history().back().description ==
          "Add the pixel layer 'M42' from 'M42', as grey by its luminance");
    bool said = false;
    for (std::size_t i = logged; i < fixture.window.log().entries().size(); ++i) {
        said = said || fixture.window.log().entries()[i].text.contains(
                           QStringLiteral("from 'M42', as grey by its luminance"));
    }
    CHECK(said);

    // Two channels have no rule; an opacity outside 0 to 1 is refused.
    const auto pair = std::make_shared<Image>(stars_image(2));
    CHECK(refused(colour,
                  [&](QObject* owner) {
                      return colour.add_layer_from_image(owner, pair, ImageMetadata{},
                                                         QStringLiteral("pair"));
                  }) ==
          QStringLiteral("No layer was added to M42. pair has 2 channels and M42 has 3; a "
                         "layer from another image needs the same number of channels, or "
                         "a single one."));
    CHECK(refused(grey,
                  [&](QObject* owner) {
                      return grey.add_layer_from_image(owner, pair, ImageMetadata{},
                                                       QStringLiteral("pair"));
                  }) == QStringLiteral("No layer was added to grey_stars. pair has 2 channels and "
                                       "grey_stars is a grey image: only a colour image of three "
                                       "channels has a luminance to take as grey."));
    CHECK(refused(colour, [&](QObject* owner) {
              return colour.add_layer_from_image(owner, std::make_shared<Image>(), ImageMetadata{},
                                                 QStringLiteral("void"));
          }).contains(QStringLiteral("void has no pixels to take as a layer.")));
    CHECK(refused(colour, [&](QObject* owner) {
              return colour.add_layer_from_image(owner, grey.image(), grey.document().metadata(),
                                                 grey.name(), {}, BlendMode::add, 1.5);
          }).contains(QStringLiteral("opacity")));
}

TEST_CASE("layer from image: an image of another size is refused, larger or smaller, in "
          "either direction",
          "[app][layers][layer_from_image]") {
    Fixture fixture("sizes");
    ImageWindow& target_window = fixture.open("M42", starless_image(3));
    ImageSession& target = target_window.session();
    // Larger and smaller in both directions, one direction only, and grey: the size decides
    // before the channels, so a grey image of another size says the size too.
    struct Case {
        const char* name;
        std::size_t width;
        std::size_t height;
        std::size_t channels;
    };
    const std::array<Case, 5> cases{{{"large", 47, 35, 3},
                                     {"tiny", 9, 6, 3},
                                     {"wide", 61, 30, 3},
                                     {"tall", 40, 31, 3},
                                     {"grey", 13, 40, 1}}};
    for (const Case& other : cases) {
        fixture.open(other.name, stars_image(other.channels, other.width, other.height));
    }
    fixture.window.activate(&target_window);
    QAction* submenu = fixture.actions().image_menu()->menuAction();
    CHECK_FALSE(submenu->isEnabled());
    for (const Case& other : cases) {
        CAPTURE(other.name);
        const QString name = QString::fromLatin1(other.name);
        const QString reason =
            QStringLiteral("%1 is %2 × %3 pixels and M42 is 40 × 30; a layer from another image "
                           "needs the same size.")
                .arg(name)
                .arg(other.width)
                .arg(other.height);
        // The menu lists it disabled, with the reason as its tip.
        QAction* entry = fixture.entry(QStringLiteral("%1 (%2 × %3: another size)")
                                           .arg(name)
                                           .arg(other.width)
                                           .arg(other.height));
        REQUIRE(entry != nullptr);
        CHECK_FALSE(entry->isEnabled());
        CHECK(entry->toolTip() == reason);
        // The session refuses it, also when asked directly, as the MCP tool asks.
        ImageWindow* source = nullptr;
        for (ImageWindow* window : fixture.window.image_windows()) {
            if (window->session().name() == name) {
                source = window;
            }
        }
        REQUIRE(source != nullptr);
        CHECK(refused(target, [&](QObject* owner) {
                  return target.add_layer_from_image(owner, source->session().image(),
                                                     source->session().document().metadata(), name);
              }) == QStringLiteral("No layer was added to M42. ") + reason);
    }
    CHECK(target.document().layer_count() == 1);
    CHECK(target.document().history().empty());
}

TEST_CASE("layer from image: the pixel scale must match within 1 % where both headers give one",
          "[app][layers][layer_from_image]") {
    using starbench::app::image_pixel_scale;
    using starbench::app::layer_from_image_problem;
    // 206.265 * 3.76 / 500 = 1.551 arcseconds per pixel.
    const Document target(with_keywords(starless_image(3), camera(500.0, 3.76)));
    const Image source = stars_image(3);
    const auto problem = [&](const std::vector<HeaderKeyword>& keywords) {
        ImageMetadata metadata;
        metadata.keywords = keywords;
        return layer_from_image_problem(target, QStringLiteral("M42"), source, metadata,
                                        QStringLiteral("other"));
    };
    REQUIRE(image_pixel_scale(target.metadata()).has_value());
    CHECK(std::abs(*image_pixel_scale(target.metadata()) - 1.5511) < 1e-4);

    // Equal, and within 1 %: 3.78 micrometres is 0.53 % more.
    CHECK(problem(camera(500.0, 3.76)).isEmpty());
    CHECK(problem(camera(500.0, 3.78)).isEmpty());
    // Half the focal length: twice the scale, refused with both.
    CHECK(problem(camera(250.0, 3.76)) ==
          QStringLiteral("other has 3.102″ per pixel and M42 has 1.551″; a layer from another "
                         "image needs the same pixel scale: register the two images to each "
                         "other first."));
    // The tolerance, as a share of the smaller scale, from a scale the header gives directly.
    const double scale = *image_pixel_scale(target.metadata());
    CHECK(problem({{"PIXSCALE", scale * 1.0099, ""}}).isEmpty());
    CHECK(problem({{"PIXSCALE", scale / 1.0099, ""}}).isEmpty());
    CHECK_FALSE(problem({{"PIXSCALE", scale * 1.0101, ""}}).isEmpty());
    CHECK_FALSE(problem({{"PIXSCALE", scale / 1.0101, ""}}).isEmpty());

    // Without a scale on one side, or on both, the size alone decides.
    CHECK(problem({}).isEmpty());
    CHECK(problem({{"FOCALLEN", 250.0, ""}}).isEmpty());
    const Document plain(starless_image(3));
    ImageMetadata wide;
    wide.keywords = camera(250.0, 3.76);
    CHECK(layer_from_image_problem(plain, QStringLiteral("M42"), source, wide,
                                   QStringLiteral("other"))
              .isEmpty());
    CHECK(layer_from_image_problem(plain, QStringLiteral("M42"), source, ImageMetadata{},
                                   QStringLiteral("other"))
              .isEmpty());

    // Binned: XPIXSZ is the size of the binned pixel, so 2 x 2 binning of the same camera gives
    // 7.52 micrometres and twice the scale, which is refused; binning is not applied again.
    CHECK(problem(camera(500.0, 7.52, 2)).contains(QStringLiteral("3.102″ per pixel")));
    const Document binned(with_keywords(starless_image(3), camera(500.0, 7.52, 2)));
    ImageMetadata half_focal_length;
    half_focal_length.keywords = camera(250.0, 3.76);
    CHECK(layer_from_image_problem(binned, QStringLiteral("M42"), source, half_focal_length,
                                   QStringLiteral("other"))
              .isEmpty());

    // An astrometric solution comes first: it describes the pixels as they are, whatever the
    // acquisition keywords say.
    ImageMetadata solved;
    solved.keywords = camera(250.0, 3.76);
    starbench::write_world_coordinates(
        solved, starbench::WorldCoordinates::from_pointing({83.8, -5.4}, width, height,
                                                           scale * 1.002, 10.0, false));
    REQUIRE(image_pixel_scale(solved).has_value());
    CHECK(std::abs(*image_pixel_scale(solved) - scale * 1.002) < 1e-9);
    CHECK(layer_from_image_problem(target, QStringLiteral("M42"), source, solved,
                                   QStringLiteral("other"))
              .isEmpty());
    CHECK_FALSE(layer_from_image_problem(binned, QStringLiteral("M42"), source, solved,
                                         QStringLiteral("other"))
                    .isEmpty());

    // The size is said first, and the scale before the channels.
    CHECK(layer_from_image_problem(target, QStringLiteral("M42"), stars_image(3, 20, 15),
                                   half_focal_length, QStringLiteral("other"))
              .contains(QStringLiteral("needs the same size")));
    CHECK(layer_from_image_problem(target, QStringLiteral("M42"), stars_image(2), half_focal_length,
                                   QStringLiteral("other"))
              .contains(QStringLiteral("needs the same pixel scale")));
}

TEST_CASE("layer from image: an image of another pixel scale is refused in the menu, the session "
          "and the MCP tool",
          "[app][layers][layer_from_image][mcp]") {
    Fixture fixture("scales");
    fixture.open("wide", with_keywords(stars_image(3), camera(250.0, 3.76)));
    fixture.open("plain", stars_image(3));
    fixture.open("same", with_keywords(stars_image(3), camera(500.0, 3.78)));
    ImageWindow& target_window =
        fixture.open("M42", with_keywords(starless_image(3), camera(500.0, 3.76)));
    ImageSession& target = target_window.session();
    fixture.window.activate(&target_window);
    const QString reason =
        QStringLiteral("wide has 3.102″ per pixel and M42 has 1.551″; a layer from another image "
                       "needs the same pixel scale: register the two images to each other first.");

    // The menu: the other scale disabled with the reason; no scale, and nearly the same, fit.
    QStringList texts;
    for (QAction* entry : fixture.entries()) {
        texts << entry->text();
    }
    CHECK(texts == QStringList{QStringLiteral("wide (3.102″ per pixel: another scale)"),
                               QStringLiteral("plain"), QStringLiteral("same")});
    QAction* wide = fixture.entry(QStringLiteral("wide (3.102″ per pixel: another scale)"));
    CHECK_FALSE(wide->isEnabled());
    CHECK(wide->toolTip() == reason);
    CHECK(fixture.entry(QStringLiteral("plain"))->isEnabled());
    CHECK(fixture.entry(QStringLiteral("same"))->isEnabled());

    // The session.
    const ImageSession& wide_session = fixture.window.image_windows().front()->session();
    REQUIRE(wide_session.name() == QStringLiteral("wide"));
    CHECK(refused(target, [&](QObject* owner) {
              return target.add_layer_from_image(owner, wide_session.image(),
                                                 wide_session.document().metadata(),
                                                 wide_session.name());
          }) == QStringLiteral("No layer was added to M42. ") + reason);

    // The MCP tool.
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& source) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(
            QStringLiteral("add_layer_from_image"),
            {{QStringLiteral("image"), QStringLiteral("M42")}, {QStringLiteral("source"), source}},
            client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const McpToolResult refusal = call(QStringLiteral("wide"));
    CHECK(refusal.error);
    CHECK(refusal.content.last()
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .contains(reason));
    CHECK(target.document().history().empty());
    CHECK_FALSE(call(QStringLiteral("plain")).error);
    CHECK_FALSE(call(QStringLiteral("same")).error);
    CHECK(target.document().layer_count() == 3);
}

TEST_CASE("layer from image: the MCP tool adds the composite of another image as a layer",
          "[app][layers][layer_from_image][mcp]") {
    Fixture fixture("mcp");
    ImageWindow& stars_window = fixture.open("M42_stars", stars_image(3));
    ImageWindow& starless_window = fixture.open("M42", starless_image(3));
    fixture.open("small", stars_image(3, 20, 15));
    fixture.open("pair", stars_image(2));
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(QStringLiteral("add_layer_from_image"), arguments, client,
                   [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto text = [](const McpToolResult& result) {
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };

    const McpToolResult added = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                      {QStringLiteral("source"), QStringLiteral("M42_stars")},
                                      {QStringLiteral("blend_mode"), QStringLiteral("screen")},
                                      {QStringLiteral("opacity"), 0.75}});
    INFO(text(added).toStdString());
    REQUIRE_FALSE(added.error);
    const QJsonObject result = added.structured.toObject();
    CHECK(result.value(QStringLiteral("action")) == QStringLiteral("add_layer_from_image"));
    const QJsonArray layers = result.value(QStringLiteral("layers")).toArray();
    REQUIRE(layers.size() == 2);
    const QJsonObject top = layers[0].toObject();
    CHECK(top.value(QStringLiteral("id")) == result.value(QStringLiteral("layer")));
    CHECK(top.value(QStringLiteral("name")) == QStringLiteral("M42_stars"));
    CHECK(top.value(QStringLiteral("blend_mode")) == QStringLiteral("screen"));
    CHECK(top.value(QStringLiteral("opacity")) == 0.75);
    const ImageSession& starless = starless_window.session();
    CHECK(starless.document().history().back().description ==
          "Add the pixel layer 'M42_stars' from 'M42_stars', blend mode Screen, opacity 0.75");
    CHECK(same_samples(*starless.document().layer(starless.document().active_layer()).pixels(),
                       *stars_window.session().image()));
    CHECK(starless.document().history().size() == 1);

    // A name of its own; refusals with the reason.
    const McpToolResult named = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                      {QStringLiteral("source"), QStringLiteral("M42_stars")},
                                      {QStringLiteral("name"), QStringLiteral("Stars")}});
    REQUIRE_FALSE(named.error);
    CHECK(starless.document().layer(starless.document().active_layer()).name() == "Stars");
    // Another size: refused with both sizes.
    const McpToolResult small = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                      {QStringLiteral("source"), QStringLiteral("small")}});
    CHECK(small.error);
    CHECK(text(small) ==
          QStringLiteral("No layer was added to M42. small is 20 × 15 pixels and M42 is 40 × 30; "
                         "a layer from another image needs the same size."));
    const McpToolResult pair = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                     {QStringLiteral("source"), QStringLiteral("pair")}});
    CHECK(pair.error);
    CHECK(text(pair).contains(QStringLiteral("needs the same number of channels")));
    const McpToolResult unknown = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                        {QStringLiteral("source"), QStringLiteral("nowhere")}});
    CHECK(unknown.error);
    CHECK(text(unknown).contains(QStringLiteral("No layer can be taken from it")));
    const McpToolResult glow = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                     {QStringLiteral("source"), QStringLiteral("M42_stars")},
                                     {QStringLiteral("blend_mode"), QStringLiteral("glow")}});
    CHECK(glow.error);
    CHECK(text(glow).contains(QStringLiteral("blend_mode must be one of")));
    CHECK(starless.document().history().size() == 2);
    // No placement to report: the source has the image's size. Colour stays colour here.
    CHECK_FALSE(result.contains(QStringLiteral("placement")));
    CHECK(result.value(QStringLiteral("as_grey")) == false);

    // A colour source into a grey image becomes its luminance, which as_grey says.
    fixture.open("grey", stars_image(1));
    const McpToolResult luminance = call({{QStringLiteral("image"), QStringLiteral("grey")},
                                          {QStringLiteral("source"), QStringLiteral("M42_stars")}});
    INFO(text(luminance).toStdString());
    REQUIRE_FALSE(luminance.error);
    CHECK(luminance.structured.toObject().value(QStringLiteral("as_grey")) == true);
}
