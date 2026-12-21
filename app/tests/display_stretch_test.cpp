// SPDX-License-Identifier: GPL-3.0-or-later

// The display stretch of image windows: a switch the user sets. On, every state is brightened by
// the rule; of what the image goes through, only a stretch applied to it changes the switch: it
// switches it off, undoing it on again and redoing it off again, until the user sets the switch.
// A preview is shown with the display stretch of the state it starts from, that of a stretch as
// the stretch leaves the image; and the cell of the window's bar says the switch and what a click
// does.

#include "app_test_support.h"
#include "display_stretch.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "test_support.h"

#include <starbench/display.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QImage>
#include <QTest>

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

using starbench::DisplayTransfer;
using starbench::Image;
using starbench::ParameterSet;
using starbench::app::DisplayStretch;
using starbench::app::DisplayStretchChoice;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

/// A linear process for the tests: multiplies every sample by the parameter "gain".
class GainProcess final : public starbench::Process {
  public:
    GainProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with_gain(double gain) const {
        ParameterSet parameters = default_parameters();
        parameters.set("gain", gain);
        return parameters;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        Image output = input;
        const auto gain = static_cast<float>(parameters.real("gain"));
        for (float& sample : output.samples()) {
            sample *= gain;
        }
        return output;
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_gain";
        declaration.label = "Test Gain";
        declaration.summary = "Multiplies every sample by a number.";
        declaration.description = "A linear process for the tests of the display stretch.";
        declaration.parameters = {starbench::ParameterDeclaration{
            .identifier = "gain",
            .label = "Gain",
            .help = "The factor.",
            .kind = starbench::RealParameter{.default_value = 2.0,
                                             .minimum = 0.0,
                                             .maximum = 100.0,
                                             .step = 0.1,
                                             .scale = starbench::ControlScale::linear,
                                             .unit = "",
                                             .decimals = 2},
            .advanced = false}};
        return declaration;
    }
};

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

std::unique_ptr<ImageWindow> window_for(std::unique_ptr<ImageSession> session) {
    auto window = std::make_unique<ImageWindow>(session.release());
    window->resize(QSize(320, 260));
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    window->view().zoom_to_fit();
    return window;
}

/// Mean of the grey values of the converted view, inside the image.
double mean_grey(const QImage& image) {
    double sum = 0.0;
    for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) {
        for (int x = image.width() / 4; x < image.width() * 3 / 4; ++x) {
            sum += qGray(image.pixel(x, y));
        }
    }
    return sum / ((image.height() / 2) * (image.width() / 2));
}

/// Waits until the step that start begins has ended, and requires that it did what kind says.
/// How it ended.
StepResult run_step(ImageSession& session, StepResult::Kind kind,
                    const std::function<bool(QObject*)>& start) {
    StepResult last;
    QObject context;
    bool ended = false;
    QObject::connect(&session, &ImageSession::step_finished, &context,
                     [&](QObject* /*owner*/, const StepResult& result) {
                         last = result;
                         ended = true;
                     });
    QObject owner;
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return ended && !session.busy(); }));
    REQUIRE(last.kind == kind);
    return last;
}

StepResult apply(ImageSession& session, const starbench::Process& process,
                 const ParameterSet& parameters) {
    return run_step(session, StepResult::Kind::applied, [&](QObject* owner) {
        return session.apply(owner, process, parameters, cpu());
    });
}

StepResult undo(ImageSession& session) {
    return run_step(session, StepResult::Kind::undone,
                    [&](QObject* owner) { return session.undo(owner); });
}

StepResult redo(ImageSession& session) {
    return run_step(session, StepResult::Kind::redone,
                    [&](QObject* owner) { return session.redo(owner); });
}

/// Goes to the state after the first position steps, several steps away.
StepResult move_to(ImageSession& session, std::size_t position) {
    return run_step(session, StepResult::Kind::moved,
                    [&](QObject* owner) { return session.move_to(owner, position); });
}

const starbench::Process& midtone_stretch() {
    return starbench::app::test::process("midtone_stretch");
}

ParameterSet midtone(double value) {
    ParameterSet parameters = midtone_stretch().default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// The view's picture of what is shown with the display stretch off, and the switch back as it
/// was.
QImage as_it_is(ImageView& view) {
    const bool on = view.display_stretch();
    view.set_display_stretch(false);
    QImage picture = view.converted();
    view.set_display_stretch(on);
    return picture;
}

/// The transfers of the rule for the document's state of the session (no file function).
std::vector<DisplayTransfer> rule_for(const ImageSession& session) {
    return starbench::app::choose_display_stretch(
               true, *session.statistics(), starbench::display_channel_count(*session.image()))
        .transfers;
}

} // namespace

TEST_CASE("display stretch: the rule", "[app][display]") {
    using starbench::app::choose_display_stretch;
    const Image linear = starbench::app::test::linear_image(64, 48, 3);
    const auto statistics = starbench::image_statistics(linear);
    const DisplayStretch off = choose_display_stretch(false, statistics, 3);
    CHECK_FALSE(off.on);
    CHECK(off.transfers.empty());
    const DisplayStretch on = choose_display_stretch(true, statistics, 3);
    CHECK(on.on);
    CHECK_FALSE(on.from_file);
    CHECK(on.transfers == starbench::suggest_display_transfers(statistics));
    // A background at or above the target: the engine's rule gives the identity; the switch
    // stays on, and the samples are shown as they are.
    Image bright(64, 48, 1);
    for (float& sample : bright.samples()) {
        sample = 0.4F;
    }
    bright.at(3, 3, 0) = 0.41F;
    const DisplayStretch identity =
        choose_display_stretch(true, starbench::image_statistics(bright), 1);
    CHECK(identity.on);
    CHECK(identity.transfers.empty());
    // The file's function, when it is not the identity.
    const std::vector<DisplayTransfer> stored(3, DisplayTransfer{0.01, 0.2, 0.9});
    const DisplayStretch from_file = choose_display_stretch(true, statistics, 3, stored);
    CHECK(from_file.from_file);
    CHECK(from_file.transfers == stored);
    CHECK_FALSE(choose_display_stretch(false, statistics, 3, stored).on);
    CHECK_FALSE(
        choose_display_stretch(true, statistics, 3, std::vector<DisplayTransfer>(3)).from_file);

    // Saving: none while off or with the identity, otherwise the transfers or the file's own.
    using starbench::app::display_function_to_save;
    CHECK_FALSE(display_function_to_save(off, std::nullopt).has_value());
    CHECK_FALSE(display_function_to_save(identity, std::nullopt).has_value());
    CHECK(display_function_to_save(on, std::nullopt) ==
          starbench::display_function_of(on.transfers));
    const starbench::DisplayFunction file = starbench::display_function_of(stored);
    CHECK(display_function_to_save(identity, file) == file);
    CHECK_FALSE(display_function_to_save(off, file).has_value());
}

TEST_CASE("display stretch: the cell says the switch, and its tip what a click does",
          "[app][display]") {
    using starbench::app::display_stretch_explanation;
    using starbench::app::display_stretch_text;
    const DisplayStretch off;
    const DisplayStretch on{true, {DisplayTransfer{0.01, 0.2, 0.9}}, false};
    const DisplayStretch identity{true, {}, false};
    const DisplayStretch from_file{true, {DisplayTransfer{0.01, 0.2, 0.9}}, true};
    DisplayStretch by_hand = on;
    by_hand.by_hand = true;
    CHECK(display_stretch_text(off) == QStringLiteral("display stretch off"));
    CHECK(display_stretch_text(on) == QStringLiteral("display stretch auto"));
    CHECK(display_stretch_text(identity) == QStringLiteral("display stretch auto"));
    CHECK(display_stretch_text(from_file) == QStringLiteral("display stretch from file"));
    CHECK(display_stretch_text(by_hand) == QStringLiteral("display stretch set by hand"));
    CHECK(display_stretch_explanation(off, false) ==
          QStringLiteral("Display stretch off: the image is shown as it is. Right-click to "
                         "adjust it in the window Display Stretch.\n"
                         "Click to switch it on. (Ctrl+A)"));
    const QString applied = display_stretch_explanation(on, false);
    CHECK(applied.startsWith(
        QStringLiteral("Display stretch auto: the image is brightened for the screen")));
    CHECK(applied.endsWith(QStringLiteral("\nClick to switch it off. (Ctrl+A)")));
    CHECK(applied.contains(QStringLiteral("Right-click to adjust it")));
    CHECK(display_stretch_explanation(by_hand, false)
              .startsWith(QStringLiteral("Display stretch set by hand: the image is brightened")));
    // Automatic with other settings than the defaults says them.
    DisplayStretch strong = on;
    strong.settings = starbench::strong_display_stretch;
    CHECK(display_stretch_explanation(strong, false)
              .contains(QStringLiteral("Its background is brought to 0.40, its black point lies "
                                       "2.0 noise widths below it.")));
    CHECK_FALSE(applied.contains(QStringLiteral("Its background is brought")));
    CHECK(applied.contains(QStringLiteral("A stretch applied to the image switches it off, and "
                                          "undoing that stretch on again.")));
    // Set aside for the preview of a stretch: the cell says so, and its tip why.
    DisplayStretch aside = on;
    aside.transfers.clear();
    aside.aside = true;
    CHECK(display_stretch_text(aside) == QStringLiteral("display stretch off for the preview"));
    CHECK(display_stretch_explanation(aside, true)
              .startsWith(QStringLiteral("Display stretch off for the preview: the preview of a "
                                         "stretch is shown as the stretch leaves the image")));
    CHECK(display_stretch_explanation(aside, true)
              .endsWith(QStringLiteral("\nClick to switch it off. (Ctrl+A)")));
    CHECK(display_stretch_explanation(identity, false)
              .startsWith(QStringLiteral("Display stretch auto: this image needs no brightening")));
    CHECK(display_stretch_explanation(from_file, false)
              .contains(QStringLiteral("display function saved in its file")));
    CHECK(display_stretch_explanation(on, true).contains(
        QStringLiteral("The preview is shown with the display stretch of the "
                       "image before the step")));
    CHECK_FALSE(display_stretch_explanation(on, false).contains(QStringLiteral("preview")));
    for (const DisplayStretch& stretch : {off, on, identity, from_file, by_hand, aside}) {
        for (const bool preview : {false, true}) {
            CHECK_FALSE(display_stretch_explanation(stretch, preview)
                            .contains(QStringLiteral("linear"), Qt::CaseInsensitive));
        }
    }

    // In the window's bar: the cell and its tip follow the switch.
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(80, 60, 1)));
    const auto cell = [&] { return window->title_bar_contents().cells.at(window->stretch_cell()); };
    CHECK(cell().text == QStringLiteral("display stretch off"));
    CHECK(cell().tip.endsWith(QStringLiteral("Click to switch it on. (Ctrl+A)")));
    CHECK(cell().clickable);
    window->view().set_display_stretch(true);
    CHECK(cell().text == QStringLiteral("display stretch auto"));
    CHECK(cell().tip.startsWith(
        QStringLiteral("Display stretch auto: the image is brightened for the screen")));
    CHECK(cell().tip.endsWith(QStringLiteral("Click to switch it off. (Ctrl+A)")));
    CHECK(window->info_text().contains(QStringLiteral("display stretch auto")));
}

TEST_CASE("display stretch: switched on for a stretched image, it brightens it by the rule",
          "[app][display]") {
    SessionEnvironment environment;
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(channels);
        auto window =
            window_for(environment.session(starbench::app::test::linear_image(200, 150, channels)));
        ImageSession& session = window->session();
        ImageView& view = window->view();
        view.set_display_stretch(true);
        REQUIRE_FALSE(view.shown_display_stretch().transfers.empty());
        CHECK(view.converted() != as_it_is(view));
        const double linear_grey = mean_grey(view.converted());

        // A mild stretch leaves the background below the rule's target. It switches the display
        // stretch off; switched on again by the user, the display stretch brightens the
        // stretched state, by the transfers of that state.
        apply(session, midtone_stretch(), midtone(0.3));
        CHECK_FALSE(view.display_stretch());
        view.set_display_stretch(true);
        const DisplayStretch stretch = view.shown_display_stretch();
        CHECK(stretch.on);
        REQUIRE_FALSE(stretch.transfers.empty());
        CHECK(stretch.transfers == rule_for(session));
        CHECK(view.converted() != as_it_is(view));
        CHECK(mean_grey(view.converted()) > mean_grey(as_it_is(view)) + 10.0);
        // The rule brings the background to the same brightness as before the stretch.
        CHECK(std::abs(mean_grey(view.converted()) - linear_grey) < 10.0);
        CHECK(window->info_text().contains(QStringLiteral("display stretch auto")));
    }
}

TEST_CASE("display stretch: inverting twice keeps the switch on and gives the picture back",
          "[app][display]") {
    SessionEnvironment environment;
    // Samples that are multiples of 2^-24 come back bit for bit from two inversions
    // (starbench invert).
    Image image = starbench::app::test::linear_image(200, 150, 3, 7);
    for (float& sample : image.samples()) {
        sample = static_cast<float>(std::round(static_cast<double>(sample) * 0x1p24) * 0x1p-24);
    }
    auto window = window_for(environment.session(image));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    view.set_display_stretch(true);
    const QImage before = view.converted();
    const std::vector<DisplayTransfer> transfers = view.shown_display_stretch().transfers;
    REQUIRE_FALSE(transfers.empty());
    const starbench::Process& invert = starbench::app::test::process("invert");

    apply(session, invert, invert.default_parameters());
    CHECK(view.display_stretch());
    CHECK(view.shown_display_stretch().on);
    CHECK(window->info_text().contains(QStringLiteral("display stretch auto")));
    // The negative has a bright background, which the rule leaves as it is.
    CHECK(view.converted() != before);

    apply(session, invert, invert.default_parameters());
    CHECK(view.display_stretch());
    REQUIRE(starbench::test::identical(*session.image(), image));
    CHECK(view.shown_display_stretch().transfers == transfers);
    CHECK(view.converted() == before);
    CHECK(window->info_text().contains(QStringLiteral("display stretch auto")));
}

TEST_CASE("display stretch: what is no stretch of the image leaves the switch", "[app][display]") {
    SessionEnvironment environment;
    const GainProcess gain;
    for (const bool on : {false, true}) {
        CAPTURE(on);
        auto window =
            window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
        ImageSession& session = window->session();
        ImageView& view = window->view();
        view.set_display_stretch(on);
        const auto unchanged = [&] {
            CHECK(view.display_stretch() == on);
            CHECK(view.shown_display_stretch().on == on);
            CHECK_FALSE(view.shown_display_stretch().aside);
            CHECK(window->info_text().contains(on ? QStringLiteral("display stretch auto")
                                                  : QStringLiteral("display stretch off")));
            CHECK_FALSE(session.display_stretch_off_since());
        };

        // A step that is no stretch, its preview, undo and redo.
        QObject owner;
        session.show_preview(&owner, gain, gain.with_gain(1.5), cpu());
        REQUIRE(wait_until([&] { return session.shown().preview_result; }));
        unchanged();
        session.end_preview(&owner);
        unchanged();
        const StepResult applied = apply(session, gain, gain.with_gain(1.5));
        CHECK_FALSE(applied.message.contains(QStringLiteral("display stretch")));
        unchanged();
        CHECK_FALSE(undo(session).message.contains(QStringLiteral("display stretch")));
        unchanged();
        CHECK_FALSE(redo(session).message.contains(QStringLiteral("display stretch")));
        unchanged();
        // An adjustment layer of a stretch comes and goes with its visibility: it leaves the
        // switch as it is, and so does flattening it.
        run_step(session, StepResult::Kind::applied, [&](QObject* step_owner) {
            return session.add_adjustment_layer(step_owner, midtone_stretch(), midtone(0.2));
        });
        unchanged();
        const starbench::LayerId layer = session.document().active_layer();
        run_step(session, StepResult::Kind::applied, [&](QObject* step_owner) {
            return session.flatten_adjustment_layer(step_owner, layer);
        });
        unchanged();
        undo(session);
        unchanged();
    }
}

TEST_CASE("display stretch: off, a stretch leaves it off, and so do undo and redo",
          "[app][display]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    const auto off = [&] {
        CHECK_FALSE(view.display_stretch());
        CHECK_FALSE(session.display_stretch_off_since());
        CHECK(window->info_text().contains(QStringLiteral("display stretch off")));
    };
    off();
    QObject owner;
    session.show_preview(&owner, midtone_stretch(), midtone(0.1), cpu());
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    off();
    CHECK_FALSE(view.shown_display_stretch().aside);
    session.end_preview(&owner);
    CHECK_FALSE(apply(session, midtone_stretch(), midtone(0.1))
                    .message.contains(QStringLiteral("display stretch")));
    off();
    CHECK_FALSE(undo(session).message.contains(QStringLiteral("display stretch")));
    off();
    CHECK_FALSE(redo(session).message.contains(QStringLiteral("display stretch")));
    off();
}

TEST_CASE("display stretch: a stretch applied to the image switches it off, undo on again",
          "[app][display]") {
    SessionEnvironment environment;
    const GainProcess gain;
    auto window = window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    view.set_display_stretch(true);
    const DisplayStretchChoice choice = view.display_stretch_choice();
    const QImage linear_view = view.converted();

    // Applied: off, and the image is shown as the stretch left it.
    const StepResult applied = apply(session, midtone_stretch(), midtone(0.1));
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(view.shown_display_stretch().on);
    CHECK(session.display_stretch_off_since() == std::size_t{1});
    CHECK(applied.message.endsWith(
        QStringLiteral("The display stretch is off now, so that the image shows as the stretch "
                       "left it; undoing the step brings it back.")));
    CHECK(window->info_text().contains(QStringLiteral("display stretch off")));
    const QImage stretched_view = view.converted();
    CHECK(stretched_view == as_it_is(view));

    // Undone: on again as it was, with the picture of before.
    const StepResult undone = undo(session);
    CHECK(view.display_stretch());
    CHECK(view.display_stretch_choice() == choice);
    CHECK(view.converted() == linear_view);
    CHECK(undone.message.endsWith(
        QStringLiteral("The display stretch is on again, as it was before the stretch.")));
    CHECK(session.display_stretch_off_since() == std::size_t{1});

    // Redone: off again.
    const StepResult redone = redo(session);
    CHECK_FALSE(view.display_stretch());
    CHECK(view.converted() == stretched_view);
    CHECK(redone.message.endsWith(
        QStringLiteral("The display stretch is off again, as the stretch left it.")));

    // With steps after the stretch: before the stretch it is on, from the stretch on off,
    // also in one move over several steps.
    CHECK_FALSE(apply(session, gain, gain.with_gain(1.2))
                    .message.contains(QStringLiteral("display stretch")));
    CHECK_FALSE(view.display_stretch());
    CHECK(move_to(session, 0)
              .message.endsWith(QStringLiteral("The display stretch is on again, as it was "
                                               "before the stretch.")));
    CHECK(view.display_stretch());
    CHECK(view.converted() == linear_view);
    CHECK(move_to(session, 2)
              .message.endsWith(
                  QStringLiteral("The display stretch is off again, as the stretch left it.")));
    CHECK_FALSE(view.display_stretch());
    CHECK_FALSE(undo(session).message.contains(QStringLiteral("display stretch")));
    CHECK_FALSE(view.display_stretch());

    // A second stretch while it is off changes nothing: the first one still decides.
    CHECK_FALSE(apply(session, midtone_stretch(), midtone(0.4))
                    .message.contains(QStringLiteral("display stretch")));
    CHECK(session.display_stretch_off_since() == std::size_t{1});
    undo(session);
    CHECK_FALSE(view.display_stretch());
    undo(session);
    CHECK(view.display_stretch());
}

TEST_CASE("display stretch: once the user sets the switch, the history leaves it",
          "[app][display]") {
    SessionEnvironment environment;
    const GainProcess gain;
    auto window = window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    view.set_display_stretch(true);

    // Switched on by the user after the stretch: undo and redo leave it on.
    apply(session, midtone_stretch(), midtone(0.3));
    REQUIRE_FALSE(view.display_stretch());
    view.set_display_stretch(true);
    CHECK_FALSE(session.display_stretch_off_since());
    CHECK_FALSE(undo(session).message.contains(QStringLiteral("display stretch")));
    CHECK(view.display_stretch());
    CHECK_FALSE(redo(session).message.contains(QStringLiteral("display stretch")));
    CHECK(view.display_stretch());

    // A further stretch switches it off again, and its undo brings back what the user had set;
    // the undo of the first stretch then changes nothing.
    apply(session, midtone_stretch(), midtone(0.3));
    CHECK_FALSE(view.display_stretch());
    CHECK(session.display_stretch_off_since() == std::size_t{2});
    undo(session);
    CHECK(view.display_stretch());
    undo(session);
    CHECK(view.display_stretch());

    // Switched off by the user before the stretch is redone: it stays off, back and forth.
    view.set_display_stretch(false);
    CHECK_FALSE(session.display_stretch_off_since());
    redo(session);
    CHECK_FALSE(view.display_stretch());
    undo(session);
    CHECK_FALSE(view.display_stretch());

    // Setting the switch to what it is already is no choice of the user's.
    view.set_display_stretch(true);
    apply(session, midtone_stretch(), midtone(0.3));
    REQUIRE(session.display_stretch_off_since() == std::size_t{1});
    view.set_display_stretch(false);
    CHECK(session.display_stretch_off_since() == std::size_t{1});
    // The choice of how it brightens leaves the switch-off with the step, too.
    DisplayStretchChoice strong = view.display_stretch_choice();
    strong.automatic = starbench::strong_display_stretch;
    view.set_display_stretch_choice(strong);
    CHECK(session.display_stretch_off_since() == std::size_t{1});
    undo(session);
    CHECK(view.display_stretch());
    CHECK(view.display_stretch_choice().automatic == starbench::strong_display_stretch);

    // A new step in the place of the stretch: nothing leads back to it, and the switch stays.
    apply(session, gain, gain.with_gain(1.2));
    CHECK_FALSE(session.display_stretch_off_since());
    CHECK(view.display_stretch());
    undo(session);
    CHECK(view.display_stretch());
}

TEST_CASE("display stretch: a stretch of a mask leaves it on", "[app][display]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    const starbench::LayerId layer = session.document().active_layer();
    run_step(session, StepResult::Kind::applied,
             [&](QObject* owner) { return session.add_layer_mask(owner, layer, false); });
    QObject owner;
    REQUIRE(session.set_active_layer(&owner, layer, true));
    view.set_display_stretch(true);
    const auto before = view.shown_display_stretch().transfers;
    REQUIRE_FALSE(before.empty());
    session.show_preview(&owner, midtone_stretch(), midtone(0.3), cpu());
    REQUIRE(wait_until([&] { return session.shown().preview_result && !session.preview_busy(); }));
    CHECK_FALSE(view.shown_display_stretch().aside);
    CHECK(view.shown_display_stretch().transfers == before);
    session.end_preview(&owner);
    // The tones of the image are as they were: the display stretch has nothing to give way to.
    CHECK_FALSE(apply(session, midtone_stretch(), midtone(0.3))
                    .message.contains(QStringLiteral("display stretch")));
    CHECK(view.display_stretch());
    CHECK_FALSE(session.display_stretch_off_since());
}

TEST_CASE("display stretch: a copy with the history follows the stretch as its source does",
          "[app][display]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(160, 120, 3)));
    ImageSession& session = window->session();
    window->view().set_display_stretch(true);
    apply(session, midtone_stretch(), midtone(0.1));
    REQUIRE_FALSE(window->view().display_stretch());

    // With the history, and the look of the source's window, as Duplicate makes it.
    auto copy =
        window_for(std::unique_ptr<ImageSession>(session.make_copy(QStringLiteral("copy"), true)));
    copy->view().set_look(window->view().look());
    CHECK_FALSE(copy->view().display_stretch());
    CHECK(copy->session().display_stretch_off_since() == std::size_t{1});
    undo(copy->session());
    CHECK(copy->view().display_stretch());
    // The source is its own image.
    CHECK_FALSE(window->view().display_stretch());

    // Without the history there is nothing to undo, and nothing to follow.
    auto flat =
        window_for(std::unique_ptr<ImageSession>(session.make_copy(QStringLiteral("flat"), false)));
    flat->view().set_look(window->view().look());
    CHECK_FALSE(flat->view().display_stretch());
    CHECK_FALSE(flat->session().display_stretch_off_since());
}

TEST_CASE("display stretch: a preview has the transfers of the state it starts from",
          "[app][display]") {
    SessionEnvironment environment;
    const GainProcess gain;
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(channels);
        auto window =
            window_for(environment.session(starbench::app::test::linear_image(200, 150, channels)));
        ImageSession& session = window->session();
        ImageView& view = window->view();
        view.set_display_stretch(true);
        const std::vector<DisplayTransfer> before = view.shown_display_stretch().transfers;
        REQUIRE_FALSE(before.empty());
        const QImage linear_view = view.converted();

        // A linear process: a display stretch measured on the result would even out the gain;
        // with the transfers of the state before, the preview is brighter, as the step makes it.
        QObject owner;
        session.show_preview(&owner, gain, gain.with_gain(3.0), cpu());
        REQUIRE(wait_until([&] { return session.shown().preview_result; }));
        CHECK(view.shown_display_stretch().transfers == before);
        CHECK(mean_grey(view.converted()) > mean_grey(linear_view) + 20.0);
        CHECK(window->title_bar_contents()
                  .cells.at(window->stretch_cell())
                  .tip.contains(QStringLiteral("The preview is shown with the display stretch")));
        // After Apply the transfers are measured on the new state.
        REQUIRE(session.apply(&owner, gain, gain.with_gain(3.0), cpu()));
        REQUIRE(wait_until([&] { return !session.busy() && !session.shown().preview; }));
        CHECK(view.shown_display_stretch().transfers == rule_for(session));
        CHECK(view.shown_display_stretch().transfers != before);
        undo(session);
        CHECK(view.converted() == linear_view);
    }
}

TEST_CASE("display stretch: the preview of a stretch is shown as the stretch leaves the image",
          "[app][display]") {
    SessionEnvironment environment;
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(channels);
        auto window =
            window_for(environment.session(starbench::app::test::linear_image(200, 150, channels)));
        ImageSession& session = window->session();
        ImageView& view = window->view();
        view.set_display_stretch(true);
        REQUIRE_FALSE(view.shown_display_stretch().transfers.empty());
        const QImage linear_view = view.converted();
        const auto cell = [&] {
            return window->title_bar_contents().cells.at(window->stretch_cell());
        };

        // No transfer on top of the stretch, with the switch still on: each slider position
        // shows the picture its step would leave.
        QObject owner;
        double last = 0.0;
        for (const double value : {0.4, 0.1, 0.02}) {
            CAPTURE(value);
            session.show_preview(&owner, midtone_stretch(), midtone(value), cpu());
            REQUIRE(wait_until(
                [&] { return session.shown().preview_result && !session.preview_busy(); }));
            const DisplayStretch shown = view.shown_display_stretch();
            CHECK(shown.on);
            CHECK(shown.aside);
            CHECK(shown.transfers.empty());
            CHECK(view.display_stretch());
            CHECK(view.converted() == as_it_is(view));
            const double grey = mean_grey(view.converted());
            CHECK(grey > last);
            last = grey;
        }
        CHECK(cell().text == QStringLiteral("display stretch off for the preview"));
        CHECK(cell().tip.startsWith(QStringLiteral("Display stretch off for the preview")));
        // The document's own display stretch is as it was, for saving and exporting.
        CHECK_FALSE(view.document_display_stretch().aside);
        CHECK_FALSE(view.document_display_stretch().transfers.empty());
        const QImage preview_view = view.converted();

        // Ended, the image is shown with the display stretch again.
        session.end_preview(&owner);
        CHECK(view.converted() == linear_view);
        CHECK_FALSE(view.shown_display_stretch().aside);
        CHECK(cell().text.startsWith(QStringLiteral("display stretch auto")));

        // Applied, the picture is the preview's, and the switch is off.
        session.show_preview(&owner, midtone_stretch(), midtone(0.02), cpu());
        REQUIRE(
            wait_until([&] { return session.shown().preview_result && !session.preview_busy(); }));
        REQUIRE(view.converted() == preview_view);
        REQUIRE(session.apply(&owner, midtone_stretch(), midtone(0.02), cpu()));
        REQUIRE(wait_until([&] { return !session.busy() && !session.shown().preview; }));
        CHECK_FALSE(view.display_stretch());
        CHECK(view.converted() == preview_view);
        undo(session);
        CHECK(view.display_stretch());
        CHECK(view.converted() == linear_view);
    }
}
