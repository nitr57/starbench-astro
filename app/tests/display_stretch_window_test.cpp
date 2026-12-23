// SPDX-License-Identifier: GPL-3.0-or-later

// The display stretch automatic with other settings or set by hand, and the window Display
// Stretch that adjusts it (display_stretch.h, display_stretch_window.h): the defaults show what
// they showed before; every control reaches the picture; an automatic stretch follows the image
// while one set by hand stays; the stronger settings; channels each by themselves; Copy To;
// Apply to the Image gives the picture shown as a step and switches the display stretch off;
// previews, saved files, process icons and render_view follow; it is no process; the cell of the
// window's bar says it; and the window keeps its size.

#include "app_test_support.h"
#include "command_icons.h"
#include "display_stretch.h"
#include "display_stretch_window.h"
#include "file_io.h"
#include "histogram_plot.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "numbers.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "process_symbols.h"
#include "steady_text.h"
#include "test_support.h"

#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/statistics.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QMdiSubWindow>
#include <QMenu>
#include <QPushButton>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::DisplayFunction;
using starbench::DisplayStretchSettings;
using starbench::DisplayTransfer;
using starbench::Image;
using starbench::app::DisplayStretch;
using starbench::app::DisplayStretchChoice;
using starbench::app::DisplayStretchKind;
using starbench::app::DisplayStretchWindow;
using starbench::app::IconMissing;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::StepResult;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using Point = starbench::app::DisplayStretchWindow::Point;

namespace {

QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// A linear image with a colour cast and noise, and some white stars; made with a fixed hash.
Image cast_image(std::size_t width, std::size_t height, std::size_t channels = 3) {
    constexpr std::array<float, 3> levels{0.03F, 0.012F, 0.005F};
    Image image(width, height, channels);
    std::uint32_t state = 7171U;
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

/// The picture of the whole image as the view converts it, one screen pixel per image pixel.
QImage picture(const ImageView& view) { return view.thumbnail(120).render(); }

/// The largest difference of two pictures of one size in any colour, in 8-bit levels.
int largest_difference(const QImage& first, const QImage& second) {
    REQUIRE(first.size() == second.size());
    int largest = 0;
    for (int y = 0; y < first.height(); ++y) {
        for (int x = 0; x < first.width(); ++x) {
            const QRgb a = first.pixel(x, y);
            const QRgb b = second.pixel(x, y);
            largest = std::max({largest, std::abs(qRed(a) - qRed(b)),
                                std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b))});
        }
    }
    return largest;
}

/// The mean grey of a picture.
double mean_grey(const QImage& image) {
    double sum = 0.0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            sum += qGray(image.pixel(x, y));
        }
    }
    return sum / (image.width() * image.height());
}

/// A main window of 1366 by 768 on the offscreen platform and a directory for its files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(
              starbench::test::fresh_directory(std::string("app_display_stretch_window_") + name)),
          settings(QStringLiteral("display-stretch-window-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    ImageWindow& open(const std::string& file) {
        window.open_files({text_of(directory / file)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
    }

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

    [[nodiscard]] std::optional<DisplayFunction> stored(const std::string& file) const {
        return starbench::load_image(directory / file).metadata().display_function;
    }

    /// The window Display Stretch, opened as the tool panel opens it.
    DisplayStretchWindow& stretch_window() {
        DisplayStretchWindow* opened = window.open_display_stretch_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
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

/// Runs a step of a session and waits for it to end as kind says.
void run_step(ImageSession& session, StepResult::Kind kind,
              const std::function<bool(QObject*)>& start) {
    std::optional<StepResult> last;
    QObject context;
    QObject::connect(&session, &ImageSession::step_finished, &context,
                     [&](QObject* /*owner*/, const StepResult& result) { last = result; });
    QObject owner;
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return last.has_value() && !session.busy(); }));
    REQUIRE(last->kind == kind);
}

/// Waits until the window's step of Apply to the Image has ended.
void wait_for_apply(ImageSession& session, std::size_t steps) {
    REQUIRE(wait_until(
        [&] { return !session.busy() && session.document().history().size() == steps; }));
    Fixture::settle();
}

/// The words of the display stretch's cell in the window's bar.
QString stretch_cell(ImageWindow& window) {
    return window.title_bar_contents().cells.at(window.stretch_cell()).text;
}

/// The parameters of the last step of the session, which a process made.
starbench::ParameterSet last_step(const ImageSession& session, const char* process) {
    const auto history = session.document().history();
    REQUIRE_FALSE(history.empty());
    REQUIRE(history.back().process.has_value());
    REQUIRE(history.back().process->process == process);
    return history.back().process->parameter_set(starbench::app::test::process(process));
}

std::vector<DisplayTransfer> shown(const ImageView& view) {
    return view.document_display_stretch().transfers;
}

} // namespace

TEST_CASE("display stretch window: the defaults show what they showed before",
          "[app][display][display_stretch_window]") {
    using starbench::app::choose_display_stretch;
    const Image image = cast_image(120, 90);
    const auto statistics = starbench::image_statistics(image);
    // The choice with its defaults gives the transfers of the switch alone, linked and apart.
    DisplayStretchChoice choice;
    choice.on = true;
    CHECK(choice.automatic_defaults());
    CHECK(choose_display_stretch(choice, statistics, 3).transfers ==
          choose_display_stretch(true, statistics, 3).transfers);
    CHECK(choose_display_stretch(choice, statistics, 3).transfers ==
          starbench::suggest_display_transfers(statistics));
    choice.automatic.link_channels = false;
    CHECK(choose_display_stretch(choice, statistics, 3).transfers ==
          choose_display_stretch(true, statistics, 3, {}, false).transfers);

    Fixture fixture("defaults");
    ImageWindow& window = fixture.open(image, "cast.fits");
    ImageView& view = window.view();
    CHECK_FALSE(view.display_stretch());
    CHECK(view.display_stretch_choice() == DisplayStretchChoice{});
    view.set_display_stretch(true);
    Fixture::settle();
    const QImage before = picture(view);
    CHECK(shown(view) == starbench::suggest_display_transfers(*window.session().statistics()));
    // Opening the window changes nothing of the picture, to the bit.
    DisplayStretchWindow& stretch = fixture.stretch_window();
    CHECK(stretch.target() == &window);
    CHECK(picture(view) == before);
    CHECK(view.display_stretch_choice().automatic_defaults());
    // Nor does setting the defaults explicitly.
    DisplayStretchChoice defaults;
    defaults.on = true;
    view.set_display_stretch_choice(defaults);
    CHECK(picture(view) == before);
}

TEST_CASE("display stretch window: every control reaches the picture",
          "[app][display][display_stretch_window]") {
    Fixture fixture("controls");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    const auto& statistics = *window.session().statistics();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    REQUIRE(stretch.target() == &window);
    QImage last = picture(view);
    const auto changed = [&] {
        Fixture::settle();
        const QImage now = picture(view);
        const bool different = now != last;
        last = now;
        return different;
    };

    // On.
    stretch.on_box()->setChecked(true);
    CHECK(view.display_stretch());
    CHECK(changed());
    CHECK(stretch_cell(window) == QStringLiteral("display stretch auto"));
    // The automatic settings, each by itself.
    stretch.target_field()->setValue(0.4);
    CHECK(view.display_stretch_choice().automatic.background_target == 0.4);
    CHECK(shown(view) == starbench::suggest_display_transfers(
                             statistics, DisplayStretchSettings{.background_target = 0.4}));
    CHECK(changed());
    stretch.clipping_field()->setValue(1.5);
    CHECK(shown(view) == starbench::suggest_display_transfers(
                             statistics, DisplayStretchSettings{.background_target = 0.4,
                                                                .shadow_clipping = 1.5}));
    CHECK(changed());
    // Stronger, which says its numbers.
    CHECK(stretch.stronger_button()->toolTip().contains(QStringLiteral("0.40")));
    CHECK(stretch.stronger_button()->toolTip().contains(QStringLiteral("2.0")));
    stretch.stronger_button()->click();
    CHECK(view.display_stretch_choice().automatic == starbench::strong_display_stretch);
    CHECK(changed());
    // Channels together.
    CHECK_FALSE(stretch.channel_box()->isEnabled());
    stretch.together_box()->setChecked(false);
    CHECK_FALSE(view.link_channels());
    CHECK(view.document_display_stretch().per_channel);
    CHECK(stretch.channel_box()->isEnabled());
    CHECK(changed());
    CHECK(stretch_cell(window) == QStringLiteral("display stretch auto, per channel"));
    stretch.together_box()->setChecked(true);
    CHECK(changed());

    // A point moved: set by hand, from the automatic values, only the point changed.
    const DisplayTransfer automatic = shown(view).front();
    // A value the field shows exactly, with its seven decimals.
    const double black = std::round(automatic.black / 2.0 * 1e7) / 1e7;
    stretch.point_field(Point::black)->setValue(black);
    REQUIRE(view.display_stretch_choice().kind == DisplayStretchKind::by_hand);
    CHECK(stretch.mode_box()->currentIndex() == 1);
    REQUIRE(shown(view).size() == 3);
    CHECK(shown(view).front().black == black);
    CHECK(std::abs(shown(view).front().midtone - automatic.midtone) < 1e-9);
    CHECK(shown(view).front().white == automatic.white);
    CHECK(changed());
    CHECK(stretch_cell(window) == QStringLiteral("display stretch set by hand"));
    stretch.point_field(Point::midtone)->setValue(0.2);
    CHECK(std::abs(shown(view).front().midtone - 0.2) < 1e-6);
    CHECK(changed());
    stretch.point_field(Point::white)->setValue(0.5);
    CHECK(shown(view).front().white == 0.5);
    CHECK(changed());
    // The handles of the plot move the same points.
    const auto& handles = stretch.plot()->handles();
    REQUIRE(handles.size() == 3);
    CHECK(handles[0].value == black);
    CHECK(handles[2].value == 0.5);
    emit stretch.plot()->handle_moved(2, 0.6);
    CHECK(shown(view).front().white == 0.6);
    CHECK(stretch.point_field(Point::white)->value() == 0.6);
    CHECK(changed());
    // Back to automatic, with its settings as they were.
    stretch.mode_box()->setCurrentIndex(0);
    CHECK(view.display_stretch_choice().kind == DisplayStretchKind::automatic);
    CHECK(shown(view) ==
          starbench::suggest_display_transfers(statistics, starbench::strong_display_stretch));
    CHECK(changed());
    // Reset: automatic with the defaults.
    stretch.reset_button()->click();
    CHECK(view.display_stretch_choice().automatic_defaults());
    CHECK(shown(view) == starbench::suggest_display_transfers(statistics));
    CHECK(changed());
    // Off.
    stretch.on_box()->setChecked(false);
    CHECK_FALSE(view.display_stretch());
    CHECK(changed());
    CHECK(stretch_cell(window) == QStringLiteral("display stretch off"));
    // Nothing of it is a step.
    CHECK(window.session().document().history().empty());
    CHECK_FALSE(window.session().modified());
}

TEST_CASE("display stretch window: automatic follows the image, set by hand stays",
          "[app][display][display_stretch_window]") {
    Fixture fixture("follows");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    ImageSession& session = window.session();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    const std::vector<DisplayTransfer> automatic_before = shown(view);

    const starbench::Process& brighten = starbench::app::test::process("midtone_stretch");
    starbench::ParameterSet parameters = brighten.default_parameters();
    parameters.set("midtone", 0.3);
    run_step(session, StepResult::Kind::applied, [&](QObject* owner) {
        return session.apply(owner, brighten, parameters, starbench::app::ComputeDevices::cpu());
    });
    Fixture::settle();
    // The step is a stretch, which switched the display stretch off, and the window shows it;
    // switched on again, the automatic stretch follows the image as the stretch left it.
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(stretch.on_box()->isChecked());
    stretch.on_box()->setChecked(true);
    CHECK(shown(view) != automatic_before);
    CHECK(shown(view) == starbench::suggest_display_transfers(*session.statistics()));

    stretch.point_field(Point::black)->setValue(0.001);
    const std::vector<DisplayTransfer> by_hand = shown(view);
    run_step(session, StepResult::Kind::undone,
             [&](QObject* owner) { return session.undo(owner); });
    Fixture::settle();
    CHECK(shown(view) == by_hand);
    CHECK(view.display_stretch_choice().kind == DisplayStretchKind::by_hand);
    CHECK(stretch.point_field(Point::black)->value() == 0.001);
}

TEST_CASE("display stretch window: the stronger settings brighten the background further",
          "[app][display][display_stretch_window]") {
    // Within the ranges of Auto Stretch, which gives the same picture with them.
    const auto& auto_stretch = starbench::app::test::process("auto_stretch").declaration();
    for (const auto& parameter : auto_stretch.parameters) {
        const auto* real = std::get_if<starbench::RealParameter>(&parameter.kind);
        if (real == nullptr) {
            continue;
        }
        const double value = parameter.identifier == "background_target"
                                 ? starbench::strong_display_stretch.background_target
                                 : starbench::strong_display_stretch.shadow_clipping;
        CHECK(value >= real->minimum);
        CHECK(value <= real->maximum);
    }
    Fixture fixture("stronger");
    ImageWindow& window = fixture.open(cast_image(120, 90, 1), "grey.fits");
    ImageView& view = window.view();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    const double plain = mean_grey(picture(view));
    stretch.use_stronger();
    CHECK(shown(view) == starbench::suggest_display_transfers(*window.session().statistics(),
                                                              starbench::strong_display_stretch));
    CHECK(mean_grey(picture(view)) > plain + 20.0);
    // Its tooltip says what it does.
    CHECK(window.title_bar_contents()
              .cells.at(window.stretch_cell())
              .tip.contains(QStringLiteral("Its background is brought to 0.40")));
}

TEST_CASE("display stretch window: set by hand for each channel",
          "[app][display][display_stretch_window]") {
    Fixture fixture("channels");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    stretch.together_box()->setChecked(false);
    const std::vector<DisplayTransfer> automatic = shown(view);
    REQUIRE(automatic[0] != automatic[2]);
    // Green's black point: only green changes; set by hand from the automatic transfers.
    stretch.channel_box()->setCurrentIndex(1);
    CHECK(stretch.edited_channel() == 1);
    CHECK(std::abs(stretch.point_field(Point::midtone)->value() - automatic[1].midtone) < 1e-6);
    stretch.point_field(Point::black)->setValue(0.0005);
    REQUIRE(view.display_stretch_choice().kind == DisplayStretchKind::by_hand);
    const std::vector<DisplayTransfer> by_hand = shown(view);
    REQUIRE(by_hand.size() == 3);
    CHECK(by_hand[0] == automatic[0]);
    CHECK(by_hand[1].black == 0.0005);
    CHECK(by_hand[1].white == automatic[1].white);
    CHECK(by_hand[2] == automatic[2]);
    CHECK(stretch.plot()->handles()[0].value == 0.0005);
    CHECK(stretch_cell(window) == QStringLiteral("display stretch set by hand, per channel"));
    // Blue's fields show blue.
    stretch.channel_box()->setCurrentIndex(2);
    CHECK(stretch.point_field(Point::white)->value() == automatic[2].white);
    // Together again: the values of the channel edited become those of all.
    stretch.together_box()->setChecked(true);
    CHECK(shown(view) == std::vector<DisplayTransfer>(3, automatic[2]));
    CHECK(stretch_cell(window) == QStringLiteral("display stretch set by hand"));
}

TEST_CASE("display stretch window: Copy To gives the display stretch to other windows",
          "[app][display][display_stretch_window]") {
    Fixture fixture("copy");
    ImageWindow& second = fixture.open(cast_image(120, 90), "second.fits");
    ImageWindow& third = fixture.open(cast_image(120, 90, 1), "third.fits");
    ImageWindow& first = fixture.open(cast_image(120, 90), "first.fits");
    DisplayStretchWindow& stretch = fixture.stretch_window();
    REQUIRE(stretch.target() == &first);
    stretch.on_box()->setChecked(true);
    stretch.point_field(Point::midtone)->setValue(0.1);
    const DisplayStretchChoice set = first.view().display_stretch_choice();
    REQUIRE(set.kind == DisplayStretchKind::by_hand);
    stretch.copy_to(second);
    CHECK(second.view().display_stretch_choice() == set);
    CHECK(shown(second.view()) == shown(first.view()));
    CHECK(third.view().display_stretch_choice() == DisplayStretchChoice{});
    CHECK(stretch.message_label()->text().contains(QStringLiteral("second")));
    // The menu lists the others.
    QMenu* menu = stretch.copy_button()->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    CHECK(menu->actions().size() == 4);
    // To all: the grey image takes the transfer of all channels.
    stretch.use_stronger();
    stretch.copy_to_all();
    CHECK(second.view().display_stretch_choice() == first.view().display_stretch_choice());
    CHECK(third.view().display_stretch_choice() == first.view().display_stretch_choice());
    CHECK(shown(third.view()) ==
          starbench::suggest_display_transfers(*third.session().statistics(),
                                               starbench::strong_display_stretch));
    CHECK(second.session().document().history().empty());
}

TEST_CASE("display stretch window: Apply to the Image gives the picture shown as a step",
          "[app][display][display_stretch_window]") {
    Fixture fixture("apply");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    ImageSession& session = window.session();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    // Off: nothing to apply.
    CHECK_FALSE(stretch.apply_button()->isEnabled());
    CHECK_FALSE(stretch.apply_problem().isEmpty());
    CHECK_FALSE(stretch.apply_to_image());

    // Set by hand for each channel: Histogram Stretch with each channel by itself.
    stretch.on_box()->setChecked(true);
    stretch.together_box()->setChecked(false);
    stretch.channel_box()->setCurrentIndex(2);
    stretch.point_field(Point::midtone)->setValue(0.3);
    const DisplayStretchChoice set = view.display_stretch_choice();
    const QImage shown_before = picture(view);
    REQUIRE(stretch.apply_button()->isEnabled());
    REQUIRE(stretch.apply_to_image());
    wait_for_apply(session, 1);
    CHECK(last_step(session, "midtone_stretch").boolean("channels_apart"));
    // The step, a stretch, switched the display stretch off, and its message says so; the
    // picture stays within one display level.
    CHECK_FALSE(view.display_stretch());
    CHECK(largest_difference(picture(view), shown_before) <= 1);
    CHECK(
        stretch.message_label()->text().contains(QStringLiteral("The display stretch is off now")));
    // Undo takes the step back and switches the display stretch on again, as it was.
    run_step(session, StepResult::Kind::undone,
             [&](QObject* owner) { return session.undo(owner); });
    Fixture::settle();
    CHECK(view.display_stretch());
    CHECK(view.display_stretch_choice() == set);
    CHECK(picture(view) == shown_before);

    // Automatic with the stronger settings: Auto Stretch with them.
    stretch.reset_button()->click();
    stretch.use_stronger();
    const QImage automatic_before = picture(view);
    REQUIRE(stretch.apply_to_image());
    wait_for_apply(session, 1);
    const starbench::ParameterSet step = last_step(session, "auto_stretch");
    CHECK(step.real("background_target") == starbench::strong_display_stretch.background_target);
    CHECK(step.real("shadow_clipping") == starbench::strong_display_stretch.shadow_clipping);
    CHECK_FALSE(view.display_stretch());
    CHECK(largest_difference(picture(view), automatic_before) <= 1);

    // Refused while a selection is on: the step would stretch only what it selects.
    view.set_display_stretch(true);
    Image weights(120, 90, 1);
    for (float& sample : weights.samples()) {
        sample = 0.5F;
    }
    run_step(session, StepResult::Kind::applied, [&](QObject* owner) {
        return session.set_selection_from_image(owner, std::make_shared<Image>(weights),
                                                QStringLiteral("weights"));
    });
    Fixture::settle();
    const std::size_t steps = session.document().history().size();
    CHECK(stretch.apply_problem().contains(QStringLiteral("selection")));
    CHECK_FALSE(stretch.apply_button()->isEnabled());
    CHECK_FALSE(stretch.apply_to_image());
    CHECK(stretch.message_label()->text().contains(QStringLiteral("selection")));
    CHECK(session.document().history().size() == steps);
    CHECK(view.display_stretch());
}

TEST_CASE("display stretch window: the step of a display stretch",
          "[app][display][display_stretch_window]") {
    using starbench::app::display_stretch_step;
    QString problem;
    // Off, or the samples as they are: nothing.
    CHECK_FALSE(display_stretch_step(DisplayStretch{}, &problem));
    CHECK_FALSE(problem.isEmpty());
    CHECK_FALSE(display_stretch_step(DisplayStretch{true, {}, false}));
    // Automatic: Auto Stretch.
    DisplayStretch automatic{true, {DisplayTransfer{0.01, 0.2, 1.0}}, false};
    automatic.settings.link_channels = false;
    const auto auto_step = display_stretch_step(automatic);
    REQUIRE(auto_step);
    CHECK(auto_step->declaration().identifier == "auto_stretch");
    CHECK_FALSE(auto_step->boolean("link_channels"));
    // A file's function, or set by hand: Histogram Stretch, together while the channels agree.
    DisplayStretch from_file{true, std::vector<DisplayTransfer>(3, {0.01, 0.2, 0.9}), true};
    const auto file_step = display_stretch_step(from_file);
    REQUIRE(file_step);
    CHECK(file_step->declaration().identifier == "midtone_stretch");
    CHECK_FALSE(file_step->boolean("channels_apart"));
    CHECK(file_step->real("black_point") == 0.01);
    CHECK(file_step->real("midtone") == 0.2);
    CHECK(file_step->real("white_point") == 0.9);
    // The range expansion of a file's function is no step of Histogram Stretch.
    from_file.transfers[1].high = 1.5;
    CHECK_FALSE(display_stretch_step(from_file, &problem));
    CHECK(problem.contains(QStringLiteral("widens")));
    // Points beyond the ranges of Histogram Stretch.
    DisplayStretch by_hand{true, {DisplayTransfer{0.01, 0.00001, 0.9}}, false};
    by_hand.by_hand = true;
    CHECK_FALSE(display_stretch_step(by_hand, &problem));
    CHECK(problem.contains(QStringLiteral("0.0001")));
}

TEST_CASE("display stretch window: Apply to the Image is off where Auto Stretch would refuse",
          "[app][display][display_stretch_window]") {
    Fixture fixture("refuse");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageSession& session = window.session();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    Fixture::settle();
    CHECK(stretch.apply_problem().isEmpty());
    const starbench::Process* math = starbench::find_process("pixel_math");
    REQUIRE(math != nullptr);
    const auto compute = [&](const char* expression) {
        starbench::ParameterSet parameters = math->default_parameters();
        parameters.set("expression", std::string(expression));
        run_step(session, StepResult::Kind::applied, [&](QObject* owner) {
            return session.apply(owner, *math, parameters, starbench::app::ComputeDevices::cpu());
        });
        REQUIRE(wait_until([&] { return session.statistics() != nullptr; }));
        window.view().set_display_stretch(true);
        Fixture::settle();
    };
    const auto undo = [&] {
        run_step(session, StepResult::Kind::undone,
                 [&](QObject* owner) { return session.undo(owner); });
        REQUIRE(wait_until([&] { return session.statistics() != nullptr; }));
        Fixture::settle();
    };
    const auto refused = [&](const QString& words) {
        REQUIRE(window.view().document_display_stretch().on);
        REQUIRE_FALSE(window.view().document_display_stretch().transfers.empty());
        INFO(stretch.apply_problem().toStdString());
        CHECK(stretch.apply_problem().contains(words));
        CHECK_FALSE(stretch.apply_button()->isEnabled());
        CHECK_FALSE(stretch.apply_to_image());
    };
    // Every channel in data numbers: shown stretched, with white at 65535.
    compute("v * 65535");
    refused(QStringLiteral("range 0 to 1"));
    undo();
    // Channels apart: one channel is enough, though the others are shown stretched.
    stretch.together_box()->setChecked(false);
    compute("by_channel(r + 1, g, b)");
    refused(QStringLiteral("range 0 to 1"));
    undo();
    compute("by_channel(r - 1, g, b)");
    refused(QStringLiteral("at or below 0"));
    undo();
    CHECK(stretch.apply_problem().isEmpty());
    CHECK(stretch.apply_button()->isEnabled());
}

TEST_CASE("display stretch window: an opaque alpha channel does not count",
          "[app][display][display_stretch_window]") {
    Fixture fixture("alpha");
    const Image colour = cast_image(120, 90);
    Image with_alpha(120, 90, 4);
    std::copy(colour.samples().begin(), colour.samples().end(), with_alpha.samples().begin());
    std::fill(with_alpha.plane(3).begin(), with_alpha.plane(3).end(), 1.0F);
    const std::vector<DisplayTransfer> expected =
        starbench::suggest_display_transfers(starbench::image_statistics(colour));
    ImageWindow& window = fixture.open(with_alpha, "alpha.fits");
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    Fixture::settle();
    CHECK(shown(window.view()) == expected);
    for (const bool together : {true, false}) {
        CAPTURE(together);
        stretch.together_box()->setChecked(together);
        Fixture::settle();
        CHECK(stretch.apply_problem().isEmpty());
        CHECK(stretch.apply_button()->isEnabled());
    }
    // The step gives the picture.
    const QImage before = picture(window.view());
    REQUIRE(stretch.apply_to_image());
    wait_for_apply(window.session(), 1);
    CHECK(largest_difference(picture(window.view()), before) <= 1);
}

TEST_CASE("display stretch window: a preview is shown with the stretch set by hand",
          "[app][display][display_stretch_window]") {
    Fixture fixture("preview");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    stretch.point_field(Point::midtone)->setValue(0.05);
    const std::vector<DisplayTransfer> set = shown(view);
    QObject owner;
    const starbench::Process& blur = starbench::app::test::process("gaussian_blur");
    window.session().show_preview(&owner, blur, blur.default_parameters(),
                                  starbench::app::ComputeDevices::cpu());
    REQUIRE(wait_until([&] { return window.session().shown().preview_result; }));
    CHECK(view.shown_display_stretch().transfers == set);
    CHECK(view.shown_display_stretch().by_hand);
    window.session().end_preview(&owner);
    Fixture::settle();
    // Automatic with other settings: the preview has the transfers of the state before it.
    stretch.use_stronger();
    window.session().show_preview(&owner, blur, blur.default_parameters(),
                                  starbench::app::ComputeDevices::cpu());
    REQUIRE(wait_until([&] { return window.session().shown().preview_result; }));
    CHECK(view.shown_display_stretch().transfers == shown(view));
    CHECK(view.shown_display_stretch().settings == starbench::strong_display_stretch);
    window.session().end_preview(&owner);
    Fixture::settle();
}

TEST_CASE("display stretch window: a file saved with a stretch set by hand opens with it",
          "[app][display][display_stretch_window]") {
    Fixture fixture("xisf");
    const Image image = cast_image(120, 90);
    ImageWindow& window = fixture.open(image, "cast.fits");
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    stretch.together_box()->setChecked(false);
    stretch.channel_box()->setCurrentIndex(1);
    stretch.point_field(Point::midtone)->setValue(0.07);
    const std::vector<DisplayTransfer> set = shown(window.view());
    const QImage before = picture(window.view());
    fixture.save(window, "hand.xisf");
    const auto stored = fixture.stored("hand.xisf");
    REQUIRE(stored.has_value());
    CHECK(stored->name == starbench::app::hand_function_name);

    ImageWindow& opened = fixture.open("hand.xisf");
    REQUIRE(&opened != &window);
    const DisplayStretchChoice choice = opened.view().display_stretch_choice();
    CHECK(choice.on);
    CHECK(choice.kind == DisplayStretchKind::by_hand);
    const std::vector<DisplayTransfer> read = shown(opened.view());
    REQUIRE(read.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(std::abs(read[c].black - set[c].black) < 1e-9);
        CHECK(std::abs(read[c].midtone - set[c].midtone) < 1e-9);
        CHECK(std::abs(read[c].white - set[c].white) < 1e-9);
    }
    CHECK(largest_difference(picture(opened.view()), before) == 0);
    CHECK(stretch_cell(opened) == QStringLiteral("display stretch set by hand, per channel"));
    // Saved without it, as an automatic stretch with the defaults is: no name.
    opened.view().set_display_stretch_choice(DisplayStretchChoice{.on = true});
    fixture.save(opened, "auto.xisf");
    REQUIRE(fixture.stored("auto.xisf").has_value());
    CHECK(fixture.stored("auto.xisf")->name.empty());
    CHECK(fixture.open("auto.xisf").view().display_stretch_choice().kind ==
          DisplayStretchKind::automatic);
}

TEST_CASE("display stretch window: its icon sets the display stretch, without a step",
          "[app][display][display_stretch_window][process_icons]") {
    Fixture fixture("icon");
    ImageWindow& other = fixture.open(cast_image(120, 90), "other.fits");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    DisplayStretchWindow& stretch = fixture.stretch_window();
    stretch.on_box()->setChecked(true);
    stretch.together_box()->setChecked(false);
    stretch.channel_box()->setCurrentIndex(2);
    stretch.point_field(Point::white)->setValue(0.8);
    const DisplayStretchChoice set = window.view().display_stretch_choice();

    // Kept as an icon of the command, written and read back.
    const ProcessIcon icon = stretch.icon();
    REQUIRE(icon.command != nullptr);
    CHECK(icon.command->identifier == "display_stretch");
    CHECK(icon.process == nullptr);
    const auto reading = starbench::app::read_process_icons(
        starbench::app::write_process_icons(std::vector<ProcessIcon>{icon}));
    REQUIRE(reading.icons.size() == 1);
    CHECK(reading.icons.front().parameters == icon.parameters);
    CHECK(starbench::app::display_stretch_choice_of(reading.icons.front().parameters) == set);

    // Applied to the other image as a drop does: its display stretch, and no step.
    CHECK(fixture.window.process_icons().apply(other.session(), {reading.icons.front()}));
    Fixture::settle();
    CHECK(other.view().display_stretch_choice() == set);
    CHECK(shown(other.view()) == shown(window.view()));
    CHECK(other.session().document().history().empty());
    CHECK_FALSE(other.session().modified());
    // Automatic icons keep their settings.
    stretch.use_stronger();
    const ProcessIcon strong = stretch.icon();
    // With the channels apart, as they were set.
    const DisplayStretchChoice kept = starbench::app::display_stretch_choice_of(strong.parameters);
    CHECK(kept.kind == DisplayStretchKind::automatic);
    CHECK(kept.automatic == DisplayStretchSettings{.background_target = 0.4,
                                                   .shadow_clipping = 2.0,
                                                   .link_channels = false});
    CHECK(starbench::app::display_stretch_image_note(strong).contains(QStringLiteral("no step")));
    // Loaded into the window: the active image takes it.
    IconMissing missing;
    CHECK(stretch.load_icon(reading.icons.front(), missing));
    CHECK(window.view().display_stretch_choice() == set);
}

TEST_CASE("display stretch window: no process, and not offered where processes are applied",
          "[app][display][display_stretch_window]") {
    CHECK(starbench::find_process("display_stretch") == nullptr);
    for (const starbench::Process* process : starbench::all_processes()) {
        CHECK(process->declaration().identifier != "display_stretch");
    }
    const auto* command = starbench::app::find_command("display_stretch");
    REQUIRE(command != nullptr);
    CHECK(command->on_image);
    CHECK(starbench::app::find_icon_command("display_stretch") != nullptr);
    CHECK(starbench::app::has_process_symbol("display_stretch"));
    CHECK(starbench::app::display_stretch_declaration().identifier == "display_stretch");
}

TEST_CASE("display stretch window: opened from the bar's cell, the View menu and the panel",
          "[app][display][display_stretch_window]") {
    Fixture fixture("open");
    ImageWindow& first = fixture.open(cast_image(120, 90), "first.fits");
    ImageWindow& window = fixture.open(cast_image(120, 90), "second.fits");
    QMdiSubWindow* sub = window.sub_window();
    REQUIRE(sub != nullptr);
    sub->resize(900, 400);
    Fixture::settle();
    REQUIRE(fixture.window.display_stretch_window() == nullptr);
    // The right button on the cell opens it and switches nothing.
    const QRect label = window.title_label();
    QPoint point;
    for (int x = label.left(); x <= label.right(); ++x) {
        if (window.title_cell_at(QPoint(x, label.center().y())) == window.stretch_cell()) {
            point = QPoint(x + 2, label.center().y());
            break;
        }
    }
    REQUIRE_FALSE(point.isNull());
    QTest::mouseClick(sub, Qt::RightButton, Qt::NoModifier, point);
    Fixture::settle();
    REQUIRE(fixture.window.display_stretch_window() != nullptr);
    CHECK(fixture.window.display_stretch_window()->target() == &window);
    CHECK_FALSE(window.view().display_stretch());
    CHECK(window.title_bar_contents()
              .cells.at(window.stretch_cell())
              .tip.contains(QStringLiteral("Right-click to adjust it")));
    // It follows the active image.
    fixture.window.activate(&first);
    Fixture::settle();
    CHECK(fixture.window.display_stretch_window()->target() == &first);
    CHECK(fixture.window.display_stretch_window()->target_label()->text().contains(
        first.session().name()));
    // The View menu and the panel open the same window.
    auto* action = fixture.window.findChild<QAction*>(QStringLiteral("display_stretch_window"));
    REQUIRE(action != nullptr);
    action->trigger();
    CHECK(fixture.window.open_command_window("display_stretch") ==
          fixture.window.display_stretch_window());
    CHECK(fixture.window.command_window("display_stretch") ==
          fixture.window.display_stretch_window());
}

TEST_CASE("display stretch window: fits a small screen and keeps its size",
          "[app][display][display_stretch_window]") {
    Fixture fixture("size");
    DisplayStretchWindow& stretch = fixture.stretch_window();
    const QSize empty = stretch.sizeHint();
    // Room on a screen of 1280 by 720 beside the main window's bars.
    CHECK(empty.width() <= 640);
    CHECK(empty.height() <= 600);
    ImageWindow& colour = fixture.open(cast_image(120, 90), "colour.fits");
    CHECK(stretch.target() == &colour);
    CHECK(stretch.sizeHint() == empty);
    stretch.on_box()->setChecked(true);
    stretch.together_box()->setChecked(false);
    stretch.point_field(Point::black)->setValue(0.001);
    CHECK(stretch.sizeHint() == empty);
    REQUIRE(stretch.apply_to_image());
    wait_for_apply(colour.session(), 1);
    CHECK(stretch.sizeHint() == empty);
    ImageWindow& grey = fixture.open(cast_image(120, 90, 1),
                                     "a grey image with a long name to keep in its place.fits");
    CHECK(stretch.target() == &grey);
    CHECK(stretch.sizeHint() == empty);
    stretch.use_stronger();
    CHECK(stretch.sizeHint() == empty);
}

TEST_CASE("display stretch window: render_view can take the window's display stretch",
          "[app][display][display_stretch_window][mcp]") {
    Fixture fixture("mcp");
    ImageWindow& window = fixture.open(cast_image(120, 90), "cast.fits");
    ImageView& view = window.view();
    view.set_display_stretch(true);
    view.set_display_stretch_choice(
        DisplayStretchChoice{.on = true,
                             .kind = DisplayStretchKind::by_hand,
                             .by_hand = {DisplayTransfer{0.001, 0.1, 0.5}}});
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto render = [&](const QJsonValue& stretch) {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        const int id = workspace.images().front().id;
        tools.call(QStringLiteral("render_view"),
                   {{QStringLiteral("image"), id},
                    {QStringLiteral("max_size"), 120},
                    {QStringLiteral("display_stretch"), stretch}},
                   client, [result](auto value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto as_window = render(QStringLiteral("window"));
    REQUIRE_FALSE(as_window.error);
    const QJsonObject described = as_window.structured.toObject();
    CHECK(described.value(QStringLiteral("display_stretch")).toString() ==
          QStringLiteral("window"));
    const auto transfers = described.value(QStringLiteral("transfers")).toArray();
    REQUIRE(transfers.size() == 3);
    CHECK(transfers[0].toObject().value(QStringLiteral("midtone")).toDouble() == 0.1);
    const QImage png = QImage::fromData(
        QByteArray::fromBase64(
            as_window.content[0].toObject().value(QStringLiteral("data")).toString().toLatin1()),
        "PNG");
    CHECK(largest_difference(png.convertToFormat(QImage::Format_RGB32),
                             picture(view).convertToFormat(QImage::Format_RGB32)) <= 1);
    // The own default stays the rule of auto_stretch.
    const auto plain = render(QJsonValue(true));
    REQUIRE_FALSE(plain.error);
    CHECK(plain.structured.toObject()
              .value(QStringLiteral("transfers"))
              .toArray()[0]
              .toObject()
              .value(QStringLiteral("midtone"))
              .toDouble() != 0.1);
    CHECK(render(QStringLiteral("other")).error);
}

// Not run with the others: how long a move of a point takes to reach the picture of a window
// at fit zoom on an image of STARBENCH_STRETCH_BENCH_MP megapixels (60 by default), with three
// channels. Prints the times of the conversions.
TEST_CASE("display stretch window: timing of a drag on a large image",
          "[.][display_stretch_benchmark]") {
    const char* size_text = std::getenv("STARBENCH_STRETCH_BENCH_MP");
    const int megapixels = size_text != nullptr ? std::atoi(size_text) : 60;
    const auto width = static_cast<std::size_t>(
        std::lround(std::sqrt(static_cast<double>(megapixels) * 1e6 * 1.5)));
    const std::size_t height = width * 2 / 3;
    starbench::app::test::SessionEnvironment environment;
    auto* window = new ImageWindow(environment.session(cast_image(width, height)).release());
    const std::unique_ptr<ImageWindow> owned(window);
    window->resize(QSize(1600, 1000));
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window));
    window->view().zoom_to_fit();
    window->view().set_display_stretch(true);
    REQUIRE(wait_until([&] { return window->session().statistics() != nullptr; },
                       std::chrono::minutes(5)));
    DisplayStretchWindow stretch;
    stretch.set_target(window);
    (void)window->view().converted();
    const DisplayTransfer automatic = window->view().document_display_stretch().transfers.front();
    std::vector<double> times;
    for (int step = 0; step < 20; ++step) {
        // The midtone handle moved a little each time, as a drag moves it.
        const double place = 0.05 + 0.01 * step;
        const auto start = std::chrono::steady_clock::now();
        stretch.set_point(0, Point::midtone,
                          automatic.black + place * (automatic.white - automatic.black));
        (void)window->view().converted();
        times.push_back(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count());
    }
    std::sort(times.begin(), times.end());
    WARN("drag on " << width << " x " << height << ": fastest " << times.front() << " ms, median "
                    << times[times.size() / 2] << " ms, slowest " << times.back() << " ms");
}
