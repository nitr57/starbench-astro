// SPDX-License-Identifier: GPL-3.0-or-later

// Mask images in the program (mask_images.h): the Result of Select Stars and Select by Range,
// a mask image by default and the selection on the image as the other choice; the new image's
// content against the selection the process makes, its name, header and history, and that the
// image it is made from stays as it is; Selection > Selection as Image with drawn, feathered,
// grown and combined selections; attaching a mask image again as a selection and as a layer's
// mask, with undo; process icons with and without the choice, older ones making the selection;
// the MCP tools and the overlay of the active layer's mask.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mask_images.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "selection_menu.h"
#include "selection_overlay.h"
#include "step_feedback.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/mask_image.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QPushButton>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::MaskImages;
using starbench::app::ProcessIcon;
using starbench::app::ProcessWindow;
using starbench::app::SelectionOverlay;
using starbench::app::StepResult;
using starbench::app::test::applied;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

/// Whether two images have the same size and bit-identical samples, whatever their metadata.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::equal(a.samples().begin(), a.samples().end(), b.samples().begin());
}

/// A main window of 1366 by 768 on the offscreen platform with one image opened from a file.
struct Fixture {
    explicit Fixture(const char* name, const Image& image, const char* file = "stars")
        : directory(starbench::test::fresh_directory(std::string("app_mask_images_") + name)),
          settings(QStringLiteral("mask-images-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        open(file, image);
    }

    ImageWindow& open(const char* name, const Image& image) {
        const auto path = directory / (std::string(name) + ".fits");
        starbench::save_image(image, path);
        const std::size_t count = window.image_windows().size();
        window.open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == count + 1;
        }));
        return *window.image_windows().back();
    }

    /// Waits for a new image window beyond count and returns it.
    ImageWindow& made(std::size_t count) {
        REQUIRE(wait_until([&] {
            return window.image_windows().size() == count + 1 &&
                   window.selection_menu().mask_images().running() == 0;
        }));
        return *window.image_windows().back();
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Runs one change of the session with an owner of its own and waits for it to end as
/// expected.
void run(ImageSession& session, const std::function<bool(QObject*)>& start,
         StepResult::Kind expected = StepResult::Kind::applied) {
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
    REQUIRE(outcome->kind == expected);
}

/// Whether the HISTORY keywords of the image's header contain the text.
bool history_mentions(const ImageSession& session, const std::string& text) {
    const auto& keywords = session.document().metadata().keywords;
    return std::any_of(
        keywords.begin(), keywords.end(), [&](const starbench::HeaderKeyword& keyword) {
            return keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos;
        });
}

} // namespace

TEST_CASE("mask images: Select Stars makes a mask image by default, the selection on request",
          "[app][mask_images]") {
    const Image image = starbench::app::test::linear_image(160, 120, 3, 9);
    Fixture fixture("stars", image);
    ImageWindow& source = *fixture.window.active_image_window();
    ImageSession& session = source.session();
    starbench::app::SelectionMenu& menu = fixture.window.selection_menu();

    ProcessWindow* stars = menu.select_stars();
    REQUIRE(stars != nullptr);
    REQUIRE(stars->result_box() != nullptr);
    REQUIRE(stars->result_box()->count() == 2);
    CHECK(stars->result_box()->itemText(0) == QStringLiteral("Make a mask image"));
    CHECK(stars->result_box()->itemText(1) == QStringLiteral("Select in the target image"));
    CHECK(stars->result_box()->currentIndex() == 0);
    CHECK(stars->makes_new_image());
    CHECK(stars->apply_button()->text() == QStringLiteral("Apply"));
    CHECK(stars->apply_button()->toolTip().startsWith(
        QStringLiteral("Apply: opens what the process selects in stars as a new mask image")));
    REQUIRE(stars->combination_box() != nullptr);
    CHECK_FALSE(stars->combination_box()->isEnabled());

    // The preview shows the selection the mask image will hold.
    const ParameterSet parameters = stars->form().parameters();
    const Image expected = applied(image, stars->process(), parameters);
    stars->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    CHECK(session.shown().selection_preview);
    REQUIRE(session.shown().selection.weights != nullptr);
    CHECK(identical(*session.shown().selection.weights, expected));

    // Apply opens the mask image, active, and leaves the image as it is.
    stars->apply();
    ImageWindow& mask = fixture.made(1);
    CHECK(fixture.window.active_image_window() == &mask);
    CHECK(mask.session().name() == QStringLiteral("stars_star_mask"));
    CHECK(mask.view().step_mark().state() == starbench::app::StepMark::State::applied);
    CHECK(stars->apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(stars->apply_button()->icon().isNull());
    REQUIRE(mask.session().image() != nullptr);
    CHECK(same_samples(*mask.session().image(), expected));
    CHECK(mask.session().image()->channels() == 1);
    CHECK(history_mentions(mask.session(), "the selection of stars as a mask image"));
    CHECK(mask.session().copied_from() == QStringLiteral("the mask of stars by Star Selection"));
    CHECK(mask.session().modified());
    CHECK(session.document().history_position() == 0);
    CHECK_FALSE(session.document().selection().has_value());
    CHECK(identical(*session.image(), image));
    REQUIRE(wait_until([&] { return !stars->message_label()->text().isEmpty(); }));
    CHECK(stars->message_label()->text().contains(QStringLiteral("stars_star_mask")));

    // The other choice makes the selection, as before; it equals the mask image.
    fixture.window.activate(&source);
    stars->set_new_image(false);
    CHECK(stars->result_box()->currentIndex() == 1);
    CHECK(stars->apply_button()->text() == QStringLiteral("Applied"));
    stars->apply();
    REQUIRE(wait_until([&] { return !session.busy() && session.document().selection(); }));
    CHECK(stars->combination_box()->isEnabled());
    CHECK(source.view().step_mark().state() == starbench::app::StepMark::State::applied);
    CHECK(fixture.window.image_windows().size() == 2);
    CHECK(identical(*session.document().selection()->image(), *mask.session().image()));
    CHECK(session.undo_description() == QStringLiteral("Select with Star Selection"));
}

TEST_CASE("mask images: Select by Range names its mask image after the image",
          "[app][mask_images]") {
    const Image image = starbench::app::test::linear_image(96, 72, 3, 4);
    Fixture fixture("range", image, "M42.fits_copy");
    ImageSession& session = fixture.window.active_image_window()->session();
    ProcessWindow* range = fixture.window.selection_menu().select_by_brightness();
    REQUIRE(range != nullptr);
    CHECK(range->makes_new_image());
    ParameterSet parameters = range->form().parameters();
    parameters.set("lower", 0.1);
    parameters.set("upper", 0.6);
    range->form().set_parameters(parameters);
    range->apply();
    ImageWindow& mask = fixture.made(1);
    CHECK(mask.session().name().endsWith(QStringLiteral("_range_mask")));
    CHECK(same_samples(*mask.session().image(), applied(image, range->process(), parameters)));
    CHECK(session.document().history_position() == 0);

    CHECK(MaskImages::mask_name(QStringLiteral("M42.fits"), &range->process()) ==
          QStringLiteral("M42_range_mask"));
    CHECK(MaskImages::mask_name(QStringLiteral("M42"), nullptr) == QStringLiteral("M42_selection"));
}

TEST_CASE("mask images: Selection as Image gives the selection as it acts", "[app][mask_images]") {
    const Image image = starbench::app::test::linear_image(120, 90, 3, 2);
    Fixture fixture("as_image", image);
    ImageWindow& source = *fixture.window.active_image_window();
    ImageSession& session = source.session();
    starbench::app::SelectionMenu& menu = fixture.window.selection_menu();
    QAction* action = menu.action(QStringLiteral("selection_as_image"));
    REQUIRE(action != nullptr);
    CHECK(action->text() == QStringLiteral("Selection &as Image"));

    // Without a selection: refused with words, nothing opens.
    menu.update_actions();
    CHECK_FALSE(action->isEnabled());
    CHECK_FALSE(menu.as_image());
    CHECK(fixture.window.statusBar()->currentMessage().contains(
        QStringLiteral("has no selection to open as an image")));
    CHECK(fixture.window.image_windows().size() == 1);

    // A drawn rectangle, an ellipse added, feathered, grown, then inverted.
    run(session, [&](QObject* owner) {
        return session.select_shape(owner, SelectionShape::rectangle(10, 10, 60, 50), 0.0,
                                    SelectionCombination::replace);
    });
    run(session, [&](QObject* owner) {
        return session.select_shape(owner, SelectionShape::ellipse(50, 30, 110, 80), 3.0,
                                    SelectionCombination::add);
    });
    run(session, [&](QObject* owner) { return session.feather_selection(owner, 2.0); });
    run(session, [&](QObject* owner) { return session.grow_selection(owner, 1.5); });
    const std::size_t steps = session.document().history_position();
    menu.update_actions();
    CHECK(action->isEnabled());
    REQUIRE(menu.as_image());
    ImageWindow& first = fixture.made(1);
    CHECK(first.session().name() == QStringLiteral("stars_selection"));
    CHECK(same_samples(*first.session().image(), session.document().selection()->weights()));
    CHECK(first.session().copied_from() == QStringLiteral("the selection of stars"));
    CHECK(session.document().history_position() == steps);

    fixture.window.activate(&source);
    run(session, [&](QObject* owner) { return session.invert_selection(owner); });
    REQUIRE(menu.as_image());
    ImageWindow& inverted = fixture.made(2);
    CHECK(inverted.session().name() == QStringLiteral("stars_selection [2]"));
    CHECK(same_samples(*inverted.session().image(), session.document().selection()->weights()));
    CHECK(history_mentions(inverted.session(), "inverted"));

    // Attached again as the selection: the same weights, one step that undo takes back.
    fixture.window.activate(&source);
    run(session, [&](QObject* owner) { return session.clear_selection(owner); });
    run(session, [&](QObject* owner) {
        return session.set_selection_from_image(owner, first.session().image(),
                                                first.session().name());
    });
    CHECK(same_samples(*session.document().selection()->image(), *first.session().image()));
    run(session, [&](QObject* owner) { return session.undo(owner); }, StepResult::Kind::undone);
    CHECK_FALSE(session.document().selection().has_value());

    // And as the mask of a layer.
    const LayerId layer = session.document().active_layer();
    run(session, [&](QObject* owner) {
        return session.set_mask_from_image(owner, layer, first.session().image(),
                                           first.session().name());
    });
    CHECK(same_samples(*session.document().layer(layer).mask(), *first.session().image()));
}

TEST_CASE("mask images: another size is refused with what to do", "[app][mask_images]") {
    const Image image = starbench::app::test::linear_image(80, 60, 1, 3);
    Fixture fixture("sizes", image, "M42");
    ImageSession& session = fixture.window.active_image_window()->session();
    const auto other = std::make_shared<const Image>(40, 30, 1);
    const QString selection = starbench::app::selection_from_image_problem(
        session.document(), session.name(), *other, QStringLiteral("M42_star_mask"));
    CHECK(selection ==
          QStringLiteral("M42_star_mask is 40 × 30 pixels and M42 is 80 × 60; a selection from "
                         "another image needs the same size. If M42 was cropped, rotated or "
                         "resampled after M42_star_mask was made from it, make M42_star_mask "
                         "again from M42 as it is now."));
    CHECK(starbench::app::mask_from_image_problem(session.document(), session.name(), *other,
                                                  QStringLiteral("M42_star_mask"))
              .startsWith(QStringLiteral("M42_star_mask is 40 × 30 pixels and M42 is 80 × 60; a "
                                         "mask from another image needs the same size. If M42")));
    QObject owner;
    QSignalSpy refused(&session, &ImageSession::step_refused);
    CHECK_FALSE(session.set_selection_from_image(&owner, other, QStringLiteral("M42_star_mask")));
    REQUIRE(refused.size() == 1);
    CHECK(refused.at(0).at(1).toString().endsWith(selection));
    CHECK(session.document().history_position() == 0);
}

TEST_CASE("mask images: process icons keep the choice, and older icons make the selection",
          "[app][mask_images][icons]") {
    const starbench::Process& stars = starbench::app::test::process("star_selection");
    // An icon of a new window, and the file text it gives.
    ProcessIcon icon = ProcessIcon::with_defaults(stars);
    CHECK(icon.mask_image);
    icon.name = QStringLiteral("Stars");
    const QByteArray written = write_process_icons(std::span(&icon, 1));
    CHECK(written.contains("\"result\": \"mask_image\""));
    CHECK(written.contains("\"format_version\": \"1.6\""));
    const auto read = starbench::app::read_process_icons(written);
    REQUIRE(read.icons.size() == 1);
    CHECK(read.icons.front().mask_image);
    CHECK(read.problems.isEmpty());

    // A file of an older version, without the field: the icon makes the selection.
    const QByteArray older = R"({"format": "starbench-process-icons", "format_version": "1.2",
        "icons": [{"name": "Select stars", "process": "star_selection"}]})";
    const auto old_read = starbench::app::read_process_icons(older);
    REQUIRE(old_read.icons.size() == 1);
    CHECK_FALSE(old_read.icons.front().mask_image);
    CHECK(starbench::app::process_icon_description(old_read.icons.front())
              .contains(QStringLiteral("Result: select in the target image")));
    ProcessIcon selecting = old_read.icons.front();
    CHECK_FALSE(write_process_icons(std::span(&selecting, 1)).contains("\"result\""));

    // A word that is none of the choices: reported, and the icon makes the selection.
    const QByteArray unknown = R"({"format": "starbench-process-icons", "format_version": "1.3",
        "icons": [{"name": "Odd", "process": "star_selection", "result": "picture"}]})";
    const auto odd = starbench::app::read_process_icons(unknown);
    REQUIRE(odd.icons.size() == 1);
    CHECK_FALSE(odd.icons.front().mask_image);
    REQUIRE(odd.problems.size() == 1);
    CHECK(odd.problems.front().contains(QStringLiteral("\"picture\" is none of the choices")));
}

TEST_CASE("mask images: process icons applied to an image", "[app][mask_images][icons]") {
    const Image image = starbench::app::test::linear_image(100, 80, 1, 5);
    Fixture fixture("icon_run", image);
    ImageWindow& source = *fixture.window.active_image_window();
    ImageSession& session = source.session();
    starbench::app::ProcessIconWorkspace& workspace = fixture.window.process_icons();
    QSignalSpy finished(&workspace, &starbench::app::ProcessIconWorkspace::run_finished);
    const starbench::Process& stars = starbench::app::test::process("star_selection");
    const ParameterSet parameters = stars.default_parameters();

    // An older icon: the selection, one step.
    ProcessIcon old{&stars, parameters, QStringLiteral("Old"), std::nullopt};
    REQUIRE(workspace.apply(session, {old}));
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK(finished.at(0).at(0).toBool());
    CHECK(session.document().history_position() == 1);
    CHECK(fixture.window.image_windows().size() == 1);
    CHECK(identical(*session.document().selection()->image(), applied(image, stars, parameters)));

    // An icon with the mask image: a new image, no step; the run goes on when it is open.
    ProcessIcon mask = ProcessIcon::with_defaults(stars);
    mask.name = QStringLiteral("Mask");
    REQUIRE(workspace.apply(session, {mask}));
    REQUIRE(wait_until([&] { return finished.size() == 2; }));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(session.document().history_position() == 1);
    REQUIRE(fixture.window.image_windows().size() == 2);
    CHECK(same_samples(*fixture.window.image_windows().back()->session().image(),
                       applied(image, stars, parameters)));
}

TEST_CASE("mask images: the MCP tools", "[app][mask_images][mcp]") {
    const Image image = starbench::app::test::linear_image(90, 70, 3, 6);
    Fixture fixture("mcp", image);
    ImageSession& session = fixture.window.active_image_window()->session();
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& name, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        tools.call(name, arguments, client,
                   [result](starbench::app::McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto text = [](const starbench::app::McpToolResult& result) {
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };
    const starbench::Process& stars = starbench::app::test::process("star_selection");

    // Without result, make_selection makes the selection, as before.
    const auto selected = call(QStringLiteral("make_selection"),
                               {{QStringLiteral("image"), QStringLiteral("stars")},
                                {QStringLiteral("process"), QStringLiteral("star_selection")}});
    INFO(text(selected).toStdString());
    REQUIRE_FALSE(selected.error);
    CHECK(session.document().history_position() == 1);
    CHECK(fixture.window.image_windows().size() == 1);

    // With result mask_image: a new image, no step.
    const auto made = call(QStringLiteral("make_selection"),
                           {{QStringLiteral("image"), QStringLiteral("stars")},
                            {QStringLiteral("process"), QStringLiteral("star_selection")},
                            {QStringLiteral("result"), QStringLiteral("mask_image")}});
    INFO(text(made).toStdString());
    REQUIRE_FALSE(made.error);
    CHECK(text(made).contains(QStringLiteral("stars_star_mask")));
    CHECK(session.document().history_position() == 1);
    REQUIRE(fixture.window.image_windows().size() == 2);
    CHECK(same_samples(*fixture.window.image_windows().back()->session().image(),
                       applied(image, stars, stars.default_parameters())));

    const auto combined = call(QStringLiteral("make_selection"),
                               {{QStringLiteral("image"), QStringLiteral("stars")},
                                {QStringLiteral("process"), QStringLiteral("star_selection")},
                                {QStringLiteral("result"), QStringLiteral("mask_image")},
                                {QStringLiteral("combination"), QStringLiteral("add")}});
    CHECK(combined.error);
    const auto wrong = call(QStringLiteral("make_selection"),
                            {{QStringLiteral("image"), QStringLiteral("stars")},
                             {QStringLiteral("process"), QStringLiteral("star_selection")},
                             {QStringLiteral("result"), QStringLiteral("picture")}});
    CHECK(wrong.error);
    CHECK(text(wrong).contains(QStringLiteral("result must be selection or mask_image")));

    // selection_as_image: the selection there is.
    const auto as_image = call(QStringLiteral("selection_as_image"),
                               {{QStringLiteral("image"), QStringLiteral("stars")}});
    INFO(text(as_image).toStdString());
    REQUIRE_FALSE(as_image.error);
    REQUIRE(fixture.window.image_windows().size() == 3);
    CHECK(fixture.window.image_windows().back()->session().name() ==
          QStringLiteral("stars_selection"));
    CHECK(same_samples(*fixture.window.image_windows().back()->session().image(),
                       session.document().selection()->weights()));
    const QJsonArray opened =
        as_image.structured.toObject().value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].toObject().value(QStringLiteral("name")) == QStringLiteral("stars_selection"));
    CHECK(text(as_image).contains(QStringLiteral("(stars_selection).")));
    const auto none = call(QStringLiteral("selection_as_image"),
                           {{QStringLiteral("image"), QStringLiteral("stars_selection")}});
    CHECK(none.error);
    CHECK(text(none).contains(QStringLiteral("has no selection")));
}

TEST_CASE("mask images: the overlay follows the active layer independently of the edit target",
          "[app][mask_images][selection]") {
    const Image image = starbench::app::test::linear_image(80, 60, 3, 7);
    Fixture fixture("overlay", image);
    ImageWindow& source = *fixture.window.active_image_window();
    ImageSession& session = source.session();
    const LayerId bottom = session.document().active_layer();
    run(session, [&](QObject* owner) { return session.duplicate_layer(owner, bottom); });
    const LayerId layer = session.document().active_layer();
    auto mask = std::make_shared<Image>(80, 60, 1);
    for (std::size_t y = 0; y < 60; ++y) {
        for (std::size_t x = 0; x < 80; ++x) {
            mask->at(x, y, 0) = x < 40 ? 1.0F : 0.0F;
        }
    }
    run(session, [&](QObject* owner) {
        return session.set_mask_from_image(owner, layer, mask, QStringLiteral("half"));
    });
    // The mask is visible while the layer's pixels remain the process target.
    CHECK_FALSE(session.document().mask_selected());
    CHECK_FALSE(starbench::app::chosen_mask(session.document()));
    REQUIRE(session.shown().mask != nullptr);
    CHECK(same_samples(*session.shown().mask, *mask));
    CHECK(source.view().overlay_in_use() == SelectionOverlay::tint);
    const QString name = session.shown().mask_layer;
    CHECK(source.view().selection_mark_text() ==
          QStringLiteral("Mask of '%1' shown as a tint").arg(name));
    const auto tinted = source.view().converted();
    QObject owner;
    REQUIRE(session.set_active_layer(&owner, bottom, false));
    CHECK(source.view().overlay_in_use() == SelectionOverlay::hidden);
    CHECK(source.view().selection_mark_text().isEmpty());
    CHECK(source.view().converted() != tinted);
    REQUIRE(session.set_active_layer(&owner, layer, false));
    CHECK(source.view().converted() == tinted);
    fixture.window.selection_menu().set_overlay(SelectionOverlay::selection_only);
    CHECK(source.view().selection_mark_text() ==
          QStringLiteral("Mask of '%1' shown alone").arg(name));
    fixture.window.selection_menu().set_overlay(SelectionOverlay::hidden);
    CHECK(source.view().selection_mark_text().isEmpty());
    REQUIRE(session.set_active_layer(&owner, layer, true));
    CHECK(source.view().overlay_in_use() == SelectionOverlay::hidden);
    fixture.window.selection_menu().set_overlay(SelectionOverlay::tint);
    CHECK(source.view().converted() == tinted);

    // With a selection as well, the mark names both.
    run(session, [&](QObject* step_owner) {
        return session.select_shape(step_owner, SelectionShape::rectangle(5, 5, 30, 30), 0.0,
                                    SelectionCombination::replace);
    });
    CHECK(source.view().selection_mark_text().endsWith(
        QStringLiteral("; Mask of '%1' shown as a tint").arg(name)));

    // The pixels chosen again: the selection alone.
    REQUIRE(session.set_active_layer(&owner, layer, false));
    CHECK(session.shown().mask == nullptr);
    CHECK_FALSE(source.view().selection_mark_text().contains(QStringLiteral("Mask of")));

    // A user who hid the selection also gets a hidden mask after converting it.
    fixture.window.selection_menu().set_overlay(SelectionOverlay::hidden);
    run(session,
        [&](QObject* step_owner) { return session.add_layer_mask(step_owner, layer, true); });
    CHECK_FALSE(session.document().selection());
    CHECK_FALSE(session.document().mask_selected());
    CHECK(source.view().overlay_in_use() == SelectionOverlay::hidden);
    CHECK(source.view().selection_mark_text().isEmpty());
    fixture.window.selection_menu().set_overlay(SelectionOverlay::tint);
    CHECK(source.view().overlay_in_use() == SelectionOverlay::tint);
    CHECK(source.view().selection_mark_text().contains(QStringLiteral("Mask of")));
}
