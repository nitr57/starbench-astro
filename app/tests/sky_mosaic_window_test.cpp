// SPDX-License-Identifier: GPL-3.0-or-later

// The windows of the mosaic: Reproject to Sky Grid with its list of fields and Apply to All
// Fields, which puts every ticked field onto one grid in a step of its own history; Join Fields
// with its note of the mosaic's size and memory and the new image it makes; Match Fields with
// Apply to All Fields, its findings and the undo of one field; and the place of all three in the
// catalogue.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "match_panel.h"
#include "mosaic_test_support.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "process_window.h"
#include "steady_text.h"
#include "test_support.h"

#include <starbench/field_matching.h>
#include <starbench/image_io.h>
#include <starbench/sky_mosaic.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QThreadPool>

#include <array>
#include <filesystem>
#include <optional>
#include <string>

using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

ImageWindow* window_named(const MainWindow& window, const QString& name) {
    for (ImageWindow* image_window : window.image_windows()) {
        if (image_window->session().name() == name) {
            return image_window;
        }
    }
    return nullptr;
}

/// Ticks the open images of those names in the window's list of fields.
void tick(const ProcessWindow& process_window, const QStringList& names) {
    auto* list = process_window.findChild<QListWidget*>(QStringLiteral("fields"));
    REQUIRE(list != nullptr);
    for (const QString& name : names) {
        bool found = false;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toString() == name) {
                list->item(i)->setCheckState(Qt::Checked);
                found = true;
            }
        }
        CHECK(found);
    }
}

std::optional<starbench::GridPlacement> placement(const ImageWindow& window) {
    const starbench::Document& document = window.session().document();
    return starbench::sky_grid_placement(document.metadata(), document.width(), document.height());
}

/// Three fields of a made-up sky side by side, plate-solved, and an image without a solution.
struct Workspace {
    explicit Workspace(const char* name)
        : directory(starbench::test::fresh_directory(name)), settings(QString::fromLatin1(name)),
          window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        const starbench::SkyPosition centre{83.8, -5.4};
        const auto sky = starbench::test::truth_sky(centre, 0.3, 60, 10.0, 11);
        const auto cuts = starbench::test::layout(centre, 3, 1, 0.2, 2.0);
        QStringList files;
        for (std::size_t i = 0; i < cuts.size(); ++i) {
            const auto path = directory / ("Panel_" + std::to_string(i + 1) + ".fits");
            starbench::save_image(starbench::test::render_field(sky, cuts[i]), path);
            files << file_name(path);
        }
        starbench::save_image(starbench::test::varied_image(40, 30, 1), directory / "plain.fits");
        files << file_name(directory / "plain.fits");
        window.open_files(files);
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    }

    [[nodiscard]] ImageWindow& image(const char* name) const {
        ImageWindow* found = window_named(window, QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return *found;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

const QStringList panels{QStringLiteral("Panel_1"), QStringLiteral("Panel_2"),
                         QStringLiteral("Panel_3")};

} // namespace

TEST_CASE("sky mosaic: a fixed workflow target rules out Apply to All Fields",
          "[app][sky_mosaic][workflow]") {
    Workspace workspace("workflow_fields");
    auto& window = workspace.window;
    window.activate(&workspace.image("Panel_1"));
    auto& source = workspace.image("Panel_1").session();
    auto* form =
        window.open_process_window(*starbench::find_process(starbench::sky_grid_identifier));
    auto* all = form->apply_to_named_button();
    REQUIRE(all);
    tick(*form, panels);
    REQUIRE(wait_until([&] { return all->isEnabled(); }));
    form->set_pinned(true);
    form->require_workflow_target(
        source, {source.document().active_layer(), starbench::TargetPart::pixels});
    CHECK_FALSE(all->isEnabled());
    form->set_pinned(false);
    window.activate(&workspace.image("Panel_2"));
    REQUIRE(form->target() != &source);
    REQUIRE_FALSE(form->apply_button()->isEnabled());
    CHECK_FALSE(all->isEnabled());
    CHECK_FALSE(form->apply_to_named_images());
    for (const auto& name : panels) {
        const auto& session = workspace.image(name.toLatin1().constData()).session();
        REQUIRE(wait_until([&] { return !session.busy(); }));
        CHECK(session.document().history_position() == 0);
    }
}

TEST_CASE("sky mosaic: Apply to All Fields puts every ticked field onto one grid",
          "[app][sky_mosaic]") {
    Workspace workspace("app_sky_mosaic_apply_to_all");
    workspace.window.activate(&workspace.image("Panel_1"));
    ProcessWindow* process_window = workspace.window.open_process_window(
        *starbench::find_process(starbench::sky_grid_identifier));
    QPushButton* all = process_window->apply_to_named_button();
    REQUIRE(all != nullptr);
    CHECK(all->text() == QStringLiteral("Apply to All Fields"));
    CHECK_FALSE(all->isEnabled());

    tick(*process_window, panels);
    REQUIRE(wait_until([&] { return all->isEnabled(); }));
    // The note names the grid and the share of the target.
    CHECK(process_window->problem_label()->text().startsWith(QStringLiteral("Sky grid: RA ")));
    CHECK(process_window->problem_label()->text().contains(QStringLiteral("Panel_1 takes")));
    all->click();
    REQUIRE(wait_until([&] {
        for (const QString& name : panels) {
            const auto& session = workspace.image(name.toLatin1().constData()).session();
            if (session.busy() || session.document().history().size() != 1) {
                return false;
            }
        }
        return true;
    }));
    // One grid for all, each field its own box; the history keeps the grid itself.
    std::optional<starbench::SkyGrid> grid;
    for (const QString& name : panels) {
        const ImageWindow& field = workspace.image(name.toLatin1().constData());
        const auto placed = placement(field);
        REQUIRE(placed.has_value());
        if (grid) {
            CHECK(placed->grid.same_as(*grid));
        }
        grid = placed->grid;
        const auto& step = field.session().document().history()[0];
        REQUIRE(step.process);
        CHECK(step.process->parameter_set(*starbench::find_process(starbench::sky_grid_identifier))
                  .choice("grid") == "given");
    }
    // The untouched image without a solution stays as it was; undo takes one field back.
    CHECK(workspace.image("plain").session().document().history().empty());
    ImageWindow& second = workspace.image("Panel_2");
    REQUIRE(second.session().undo(nullptr));
    REQUIRE(wait_until([&] { return !second.session().busy(); }));
    CHECK_FALSE(placement(second).has_value());
}

TEST_CASE("sky mosaic: a field without a solution is refused with what to do",
          "[app][sky_mosaic]") {
    Workspace workspace("app_sky_mosaic_refusal");
    workspace.window.activate(&workspace.image("plain"));
    ProcessWindow* process_window = workspace.window.open_process_window(
        *starbench::find_process(starbench::sky_grid_identifier));
    tick(*process_window, {QStringLiteral("Panel_1"), QStringLiteral("plain")});
    REQUIRE(wait_until([&] {
        return process_window->problem_label()->text().contains(QStringLiteral("Plate Solve"));
    }));
    CHECK(process_window->problem_label()->text().contains(QStringLiteral("plain")));
}

TEST_CASE("sky mosaic: Join Fields makes the mosaic as a new image", "[app][sky_mosaic]") {
    Workspace workspace("app_sky_mosaic_join");
    // The fields onto their grid, as the process icon or Apply to All Fields puts them.
    const starbench::Process& reprojection =
        *starbench::find_process(starbench::sky_grid_identifier);
    starbench::ParameterSet parameters = reprojection.default_parameters();
    parameters.set(std::string(starbench::fields_parameter),
                   panels.join(QLatin1Char('\n')).toStdString());
    {
        workspace.window.activate(&workspace.image("Panel_1"));
        ProcessWindow* window = workspace.window.open_process_window(reprojection);
        window->form().set_parameters(parameters);
        REQUIRE(wait_until([&] {
            return window->apply_to_named_button() != nullptr &&
                   window->apply_to_named_button()->isEnabled();
        }));
        window->apply_to_named_button()->click();
        REQUIRE(wait_until([&] {
            for (const QString& name : panels) {
                const auto& session = workspace.image(name.toLatin1().constData()).session();
                if (session.busy() || !placement(workspace.image(name.toLatin1().constData()))) {
                    return false;
                }
            }
            return true;
        }));
    }

    ProcessWindow* join = workspace.window.open_process_window(
        *starbench::find_process(starbench::join_fields_identifier));
    REQUIRE(join->result_box() != nullptr);
    REQUIRE(join->makes_new_image());
    CHECK(join->apply_to_named_button() == nullptr);
    tick(*join, panels);
    REQUIRE(wait_until(
        [&] { return join->problem_label()->text().startsWith(QStringLiteral("The mosaic: ")); }));
    CHECK(join->problem_label()->text().contains(QStringLiteral("GB besides the fields")));
    REQUIRE(wait_until([&] { return join->apply_button()->isEnabled(); }));

    const auto before = workspace.window.image_windows().size();
    join->apply_button()->click();
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == before + 1; }));
    ImageWindow* mosaic = window_named(workspace.window, QStringLiteral("Mosaic"));
    REQUIRE(mosaic != nullptr);
    CHECK(mosaic->session().start_text().contains(
        QStringLiteral("the mosaic of Panel_1, Panel_2, Panel_3")));
    const auto placed = placement(*mosaic);
    REQUIRE(placed.has_value());
    CHECK(mosaic->session().document().width() >
          2 * workspace.image("Panel_1").session().document().width());
    CHECK(join->message_label()->text().startsWith(QStringLiteral("Made Mosaic")));
    // The fields stay as they were.
    CHECK(workspace.image("Panel_2").session().document().history().size() == 1);
}

TEST_CASE("sky mosaic: Match Fields corrects every field in a step of its own history",
          "[app][sky_mosaic]") {
    // Four fields straight on boxes of one grid, as Reproject to Sky Grid leaves them, each with
    // its own gain and background; the second keeps its values.
    const auto directory = starbench::test::fresh_directory("app_sky_mosaic_match");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("app_sky_mosaic_match"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    const starbench::SkyPosition centre{201.4, 41.2};
    const starbench::SkyGrid grid{centre, 2.0, 0.0};
    const auto sky = starbench::test::truth_sky(centre, 0.2, 2500, 6.0, 3);
    auto tiles = starbench::test::grid_layout(2, 2, 160, 120, 40);
    const std::array<double, 4> gains{0.95, 1.0, 1.04, 0.98};
    const std::array<double, 4> offsets{0.01, 0.0, -0.008, 0.004};
    QStringList files;
    QStringList names;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i].gain = {gains[i]};
        tiles[i].background = {{offsets[i], 0.002, 0.0, 0.0, 0.0, 0.0}};
        tiles[i].noise = 0.002;
        const std::string name = "Tile_" + std::to_string(i + 1);
        const auto path = directory / (name + ".fits");
        starbench::save_image(starbench::test::render_grid_field(sky, grid, tiles[i]), path);
        files << file_name(path);
        names << QString::fromStdString(name);
    }
    window.open_files(files);
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    const auto mean = [](const starbench::app::ImageSession& session) {
        const starbench::Image& image = *session.image();
        double sum = 0.0;
        for (const float value : image.plane(0)) {
            sum += value;
        }
        return sum / static_cast<double>(image.plane(0).size());
    };
    const auto field = [&](const QString& name) -> ImageWindow& {
        ImageWindow* found = window_named(window, name);
        REQUIRE(found != nullptr);
        return *found;
    };

    window.activate(&field(names[0]));
    const starbench::Process& matching =
        *starbench::find_process(std::string(starbench::match_fields_identifier));
    ProcessWindow* process_window = window.open_process_window(matching);
    REQUIRE(process_window->match_panel() != nullptr);
    CHECK_FALSE(process_window->match_panel()->table()->isVisible());
    QPushButton* all = process_window->apply_to_named_button();
    REQUIRE(all != nullptr);
    CHECK(all->text() == QStringLiteral("Apply to All Fields"));
    tick(*process_window, names);
    starbench::ParameterSet parameters = process_window->form().parameters();
    parameters.set("reference", std::string("field"));
    parameters.set("reference_field", std::string("Tile_2"));
    process_window->form().set_parameters(parameters);
    REQUIRE(wait_until([&] { return all->isEnabled(); }));
    const double before = mean(field(names[0]).session());
    all->click();
    REQUIRE(wait_until([&] {
        for (const QString& name : names) {
            const auto& session = field(name).session();
            if (session.busy() || session.document().history().size() != 1) {
                return false;
            }
        }
        return true;
    }));

    // Every step holds the whole solution, settled against the fields as they were.
    std::optional<std::string> solution;
    for (const QString& name : names) {
        const auto& step = field(name).session().document().history()[0];
        REQUIRE(step.process);
        const starbench::ParameterSet settled = step.process->parameter_set(matching);
        CHECK(settled.choice("solution") == "given");
        if (solution) {
            CHECK(settled.text("given_solution") == *solution);
        }
        solution = settled.text("given_solution");
    }
    // The findings: a row per field, the reference unchanged.
    REQUIRE(wait_until([&] { return process_window->match_panel()->findings() != nullptr; }));
    const auto& report = *process_window->match_panel()->findings();
    REQUIRE(report.fields.size() == 4);
    CHECK(process_window->match_panel()->table()->rowCount() == 4);
    for (std::size_t i = 0; i < report.fields.size(); ++i) {
        INFO(report.fields[i].name);
        CHECK_THAT(report.fields[i].gain[0], Catch::Matchers::WithinRel(gains[1] / gains[i], 0.02));
    }
    CHECK(process_window->match_panel()->summary()->text().contains(QStringLiteral("overlap")));
    ImageWindow& first = field(names[0]);
    const double corrected = mean(first.session());
    CHECK(corrected != before);
    // Undo takes one field back; redo corrects it again, alone.
    REQUIRE(first.session().undo(nullptr));
    REQUIRE(wait_until([&] { return !first.session().busy(); }));
    CHECK(mean(first.session()) == before);
    CHECK(field(names[2]).session().document().history_position() == 1);
    REQUIRE(first.session().redo(nullptr));
    REQUIRE(wait_until([&] { return !first.session().busy(); }));
    CHECK(mean(first.session()) == corrected);
}

TEST_CASE("sky mosaic: the processes stand in the Mosaic group with symbols", "[app][sky_mosaic]") {
    int found = 0;
    for (const auto& group : starbench::app::catalogue_groups(
             starbench::all_processes(), starbench::app::catalogue_commands())) {
        for (const auto& entry : group.entries) {
            if (entry.identifier() == starbench::sky_grid_identifier ||
                entry.identifier() == starbench::match_fields_identifier ||
                entry.identifier() == starbench::join_fields_identifier) {
                ++found;
                CHECK(group.title == QStringLiteral("Mosaic"));
            }
        }
    }
    CHECK(found == 3);
    CHECK(starbench::app::has_process_symbol(starbench::sky_grid_identifier));
    CHECK(starbench::app::has_process_symbol(starbench::match_fields_identifier));
    CHECK(starbench::app::has_process_symbol(starbench::join_fields_identifier));
}
