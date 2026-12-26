// SPDX-License-Identifier: GPL-3.0-or-later

// Layers in the program: every layer change of the session is a step that undo and redo take
// back, choosing the active layer is not a step, the layers panel and its model follow the image
// through steps, undo and redo, the panel's clicks, drops and opacity, the Layer menu, process
// windows that say which layer they act on, adjustment layers made, edited continuously and
// opened again in their process window, flattening and merging from the window and the Layer
// menu, clipping a layer to the layer below it, saving a layered image, and the MCP tools on
// layers.

#include "app_test_support.h"
#include "histogram_plot.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_window.h"
#include "step_feedback.h"
#include "stretch_editor.h"
#include "target_line.h"
#include "test_support.h"
#include <QSemaphore>

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QComboBox>
#include <QDataStream>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontDatabase>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMetaType>
#include <QMimeData>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::Layer;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterSet;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::LayerActions;
using starbench::app::LayersModel;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::ProcessWindow;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

const starbench::Process& midtone_stretch() {
    return starbench::app::test::process("midtone_stretch");
}

ParameterSet midtone(double value) {
    ParameterSet parameters = midtone_stretch().default_parameters();
    parameters.set("midtone", value);
    return parameters;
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

void undo(ImageSession& session) {
    run(session, [&](QObject* owner) { return session.undo(owner); });
}

void redo(ImageSession& session) {
    run(session, [&](QObject* owner) { return session.redo(owner); });
}

/// The names of the layers from the top, as the panel lists them.
QStringList names(const Document& document) {
    QStringList result;
    for (std::size_t position = document.layer_count(); position-- > 0;) {
        result << QString::fromStdString(document.layer_at(position).name());
    }
    return result;
}

QStringList rows(const LayersModel& model) {
    QStringList result;
    for (int row = 0; row < model.rowCount(); ++row) {
        result << model.index(row).data(Qt::DisplayRole).toString();
    }
    return result;
}

/// A grey selection source: a ramp from 0 at the left to 1 at the right.
std::shared_ptr<const Image> ramp(std::size_t width, std::size_t height) {
    auto image = std::make_shared<Image>(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image->at(x, y, 0) = static_cast<float>(x) / static_cast<float>(width - 1);
        }
    }
    return image;
}

/// A process for the tests of failures: adds "offset" to every sample, and fails when "fail" is
/// on.
class FailingProcess final : public starbench::Process {
  public:
    FailingProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset, bool fail) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        parameters.set("fail", fail);
        return parameters;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        if (parameters.boolean("fail")) {
            throw starbench::ProcessError("Test Failure: failing as the test asked");
        }
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        const auto in = input.samples();
        const auto out = output.samples();
        for (std::size_t i = 0; i < in.size(); ++i) {
            out[i] = in[i] + offset;
        }
        return output;
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_failure";
        declaration.label = "Test Failure";
        declaration.summary = "Adds a number to every sample, or fails.";
        declaration.description = "A process for the tests of failures.";
        declaration.parameters = {
            starbench::ParameterDeclaration{.identifier = "offset",
                                            .label = "Offset",
                                            .help = "Added to every sample.",
                                            .kind = starbench::RealParameter{.default_value = 0.0,
                                                                             .minimum = -1.0,
                                                                             .maximum = 1.0,
                                                                             .step = 0.001,
                                                                             .scale = {},
                                                                             .unit = "",
                                                                             .decimals = 3},
                                            .advanced = false},
            starbench::ParameterDeclaration{.identifier = "fail",
                                            .label = "Fail",
                                            .help = "Makes the process fail.",
                                            .kind =
                                                starbench::BooleanParameter{.default_value = false},
                                            .advanced = false},
        };
        return declaration;
    }
};

/// The largest difference between two images of the same size.
double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.samples().size() == b.samples().size());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

/// A main window with an image open, shown offscreen at 1366 × 768.
struct WindowFixture {
    explicit WindowFixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_layers_") + name)),
          settings(QStringLiteral("layers-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        const auto file = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3), file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
    }

    ImageSession& session() const { return window.active_image_window()->session(); }
    LayersPanel& panel() const { return window.layers_panel(); }
    LayerActions& actions() const { return window.layers_panel().actions(); }

    /// Triggers an action of the Layer menu and waits until its step has ended.
    void trigger(const char* name) {
        QAction* action = actions().action(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        const auto steps = session().document().history().size();
        const auto position = session().document().history_position();
        action->trigger();
        // A step after an undo replaces the steps that were undone: the position changes.
        REQUIRE(wait_until([&] {
            return !session().busy() && (session().document().history().size() != steps ||
                                         session().document().history_position() != position);
        }));
    }

    /// Triggers an action whose change is no step (Hide Layer, Show Layer) and waits until it
    /// has ended.
    void trigger_without_step(const char* name) {
        QAction* action = actions().action(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        const auto steps = session().document().history().size();
        const auto position = session().document().history_position();
        QSignalSpy finished(&session(), &ImageSession::step_finished);
        action->trigger();
        REQUIRE(wait_until([&] { return !finished.isEmpty() && !session().busy(); }));
        CHECK(session().document().history().size() == steps);
        CHECK(session().document().history_position() == position);
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
};

} // namespace

TEST_CASE("layers: every layer change is a step that undo and redo take back", "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(48, 32, 3));
    const auto document = [&]() -> const Document& { return session->document(); };
    const LayerId image = document().active_layer();
    const auto steps = [&] { return document().history().size(); };

    // A black pixel layer above the active one, which becomes active.
    StepResult result =
        run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, false); });
    CHECK(result.kind == StepResult::Kind::applied);
    REQUIRE(document().layer_count() == 2);
    const LayerId empty = document().active_layer();
    CHECK(result.layer == empty);
    CHECK(names(document()) == QStringList{QStringLiteral("Layer"), QStringLiteral("Image")});
    const Image& black = *document().layer(empty).pixels();
    CHECK(std::all_of(black.samples().begin(), black.samples().end(),
                      [](float sample) { return sample == 0.0F; }));
    CHECK(steps() == 1);
    undo(*session);
    CHECK(document().layer_count() == 1);
    CHECK(document().active_layer() == image);
    redo(*session);
    CHECK(document().layer_count() == 2);
    CHECK(document().active_layer() == empty);

    // A copy of the composite: what the image shows, the black layer on top.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId composite = document().active_layer();
    CHECK(names(document()) == QStringList{QStringLiteral("Composite"), QStringLiteral("Layer"),
                                           QStringLiteral("Image")});
    CHECK(document().layer(composite).pixels()->samples()[0] == 0.0F);

    // Rename, opacity, move, duplicate, remove: one step each, each undone and redone. Hiding
    // is no step (below).
    struct Change {
        const char* what;
        std::function<bool(QObject*)> start;
        std::function<bool()> done;
    };
    const std::vector<Change> changes{
        {"rename",
         [&](QObject* owner) {
             return session->rename_layer(owner, empty, QStringLiteral("Black"));
         },
         [&] { return document().layer(empty).name() == "Black"; }},
        {"opacity", [&](QObject* owner) { return session->set_layer_opacity(owner, empty, 0.25); },
         [&] { return document().layer(empty).opacity() == 0.25; }},
        {"blend mode",
         [&](QObject* owner) {
             return session->set_layer_blend_mode(owner, empty, starbench::BlendMode::screen);
         },
         [&] { return document().layer(empty).blend_mode() == starbench::BlendMode::screen; }},
        {"move", [&](QObject* owner) { return session->move_layer(owner, image, LayerId{}, 2); },
         [&] { return document().position_of(image) == 2; }},
        {"mask showing all",
         [&](QObject* owner) { return session->add_layer_mask(owner, empty, false); },
         [&] {
             const auto& mask = document().layer(empty).mask();
             return mask != nullptr && std::all_of(mask->samples().begin(), mask->samples().end(),
                                                   [](float m) { return m == 1.0F; });
         }},
        {"invert mask", [&](QObject* owner) { return session->invert_layer_mask(owner, empty); },
         [&] {
             const auto& mask = document().layer(empty).mask();
             return mask != nullptr && mask->samples()[0] == 0.0F;
         }},
        {"remove mask", [&](QObject* owner) { return session->remove_layer_mask(owner, empty); },
         [&] { return document().layer(empty).mask() == nullptr; }},
        {"duplicate", [&](QObject* owner) { return session->duplicate_layer(owner, empty); },
         [&] { return document().layer_count() == 4; }},
        {"remove", [&](QObject* owner) { return session->remove_layer(owner, composite); },
         [&] { return !document().contains(composite); }},
    };
    // Hidden: no step. Undo takes the layer away with the step that added it; redo brings it
    // back hidden, as it was when it left.
    const auto hidden_at = steps();
    result = run(*session, [&](QObject* owner) {
        return session->set_layer_visible(owner, composite, false);
    });
    CHECK(result.kind == StepResult::Kind::applied);
    CHECK(result.layer == composite);
    CHECK_FALSE(result.message.isEmpty());
    CHECK(steps() == hidden_at);
    CHECK_FALSE(document().layer(composite).visible());
    undo(*session);
    CHECK_FALSE(document().contains(composite));
    redo(*session);
    CHECK_FALSE(document().layer(composite).visible());
    CHECK(steps() == hidden_at);
    for (const Change& change : changes) {
        INFO(change.what);
        const auto before = steps();
        result = run(*session, change.start);
        CHECK(result.kind == StepResult::Kind::applied);
        CHECK_FALSE(result.message.isEmpty());
        CHECK(steps() == before + 1);
        CHECK(change.done());
        undo(*session);
        CHECK_FALSE(change.done());
        redo(*session);
        CHECK(change.done());
    }

    // A mask from the selection takes its weights.
    run(*session, [&](QObject* owner) {
        return session->set_selection_from_image(owner, ramp(48, 32), QStringLiteral("ramp"));
    });
    const auto before_mask = steps();
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, empty, true); });
    CHECK(steps() == before_mask + 1);
    CHECK_FALSE(document().selection());
    REQUIRE(document().layer(empty).mask());
    const Image& mask = *document().layer(empty).mask();
    CHECK(mask.at(0, 0, 0) == 0.0F);
    CHECK(mask.at(47, 0, 0) == 1.0F);
}

TEST_CASE("layers: a click on the eye adds no history entry, keeps redo and updates the picture",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    LayersPanel panel;
    panel.resize(270, 420);
    panel.show();
    REQUIRE(QTest::qWaitForWindowExposed(&panel));
    panel.set_session(session.get());
    starbench::app::HistoryModel history;
    history.set_session(session.get());
    const LayersModel& model = panel.model();
    const LayerId bottom = session->document().active_layer();

    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, false); });
    const LayerId top = session->document().active_layer();
    run(*session, [&](QObject* owner) { return session->set_layer_opacity(owner, top, 0.5); });
    const Image both = *session->shown().image;
    undo(*session);
    REQUIRE(session->document().history_position() == 1);
    REQUIRE(history.rowCount() == 3);
    const auto entries = [&] {
        QStringList result;
        for (int row = 0; row < history.rowCount(); ++row) {
            result << history.index(row).data(Qt::DisplayRole).toString();
        }
        return result;
    };
    const QStringList before = entries();
    const QString redo_before = session->redo_description().value_or(QString());
    CHECK_FALSE(redo_before.isEmpty());

    // The black layer on top hides the image; the eye hides the black layer.
    CHECK(model.layer_at(0) == top);
    CHECK(std::all_of(session->shown().image->samples().begin(),
                      session->shown().image->samples().end(),
                      [](float sample) { return sample == 0.0F; }));
    panel.toggle_visible(0);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(session->document().layer(top).visible());
    CHECK_FALSE(model.index(0).data(LayersModel::visible_role).toBool());
    CHECK(starbench::test::identical(*session->shown().image,
                                     *session->document().layer(bottom).pixels()));
    CHECK(history.rowCount() == 3);
    CHECK(entries() == before);
    CHECK(history.current_row() == 1);
    CHECK(session->document().history_position() == 1);
    CHECK(session->redo_description() == redo_before);

    // The step that was undone is redone; the layer stays hidden.
    redo(*session);
    CHECK_FALSE(session->document().layer(top).visible());
    CHECK(starbench::test::identical(*session->shown().image,
                                     *session->document().layer(bottom).pixels()));
    panel.toggle_visible(0);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(starbench::test::identical(*session->shown().image, both));
    CHECK(entries() == before);
}

TEST_CASE("layers: changes that would do nothing are refused, choosing a layer is no step",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const LayerId image = session->document().active_layer();
    // The only pixel layer stays.
    CHECK(refused(*session, [&](QObject* owner) {
              return session->remove_layer(owner, image);
          }).contains(QStringLiteral("only pixel layer")));
    refused(*session,
            [&](QObject* owner) { return session->set_layer_visible(owner, image, true); });
    refused(*session,
            [&](QObject* owner) { return session->set_layer_opacity(owner, image, 1.0); });
    refused(*session,
            [&](QObject* owner) { return session->set_layer_opacity(owner, image, 1.5); });
    refused(*session, [&](QObject* owner) {
        return session->set_layer_blend_mode(owner, image, starbench::BlendMode::normal);
    });
    refused(*session, [&](QObject* owner) {
        return session->set_layer_blend_mode(owner, image, static_cast<starbench::BlendMode>(99));
    });
    refused(*session, [&](QObject* owner) {
        return session->rename_layer(owner, image, QStringLiteral("  "));
    });
    refused(*session,
            [&](QObject* owner) { return session->move_layer(owner, image, LayerId{}, 1); });
    refused(*session, [&](QObject* owner) { return session->remove_layer_mask(owner, image); });
    refused(*session, [&](QObject* owner) { return session->invert_layer_mask(owner, image); });
    // Without a selection there is no mask to take from it.
    refused(*session, [&](QObject* owner) { return session->add_layer_mask(owner, image, true); });
    refused(*session, [&](QObject* owner) {
        return session->remove_layer(owner, static_cast<LayerId>(999));
    });
    refused(*session, [&](QObject* owner) {
        return session->set_adjustment_parameters(owner, image, midtone(0.3));
    });

    // Choosing the active layer, or its mask, is not a step.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, image, false); });
    const auto steps = session->document().history().size();
    QObject owner;
    int changed = 0;
    QObject::connect(session.get(), &ImageSession::active_layer_changed, &owner,
                     [&] { ++changed; });
    REQUIRE(session->set_active_layer(&owner, image, true));
    CHECK(session->document().active_layer() == image);
    CHECK(session->document().mask_selected());
    CHECK(changed == 1);
    CHECK(session->document().history().size() == steps);
    CHECK(starbench::app::target_name(session->document()) == QStringLiteral("Image › mask"));
    // A mask the layer does not have.
    const LayerId top = session->document().layer_at(1).id();
    refused(*session, [&](QObject* from) { return session->set_active_layer(from, top, true); });

    // Not while a step runs: its result would bring the old choice back.
    REQUIRE(session->apply(&owner, midtone_stretch(), midtone(0.3), cpu()));
    if (session->busy()) {
        refused(*session, [&](QObject* from) { return session->set_active_layer(from, top); });
    }
    REQUIRE(wait_until([&] { return !session->busy(); }));
}

TEST_CASE("layers: processes act on the target, an adjustment layer on the layers below",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3));
    const auto document = [&]() -> const Document& { return session->document(); };
    const LayerId image = document().active_layer();
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId top = document().active_layer();
    const Image before = *document().layer(image).pixels();

    // A process acts on the active layer only, and says so.
    StepResult result = run(*session, [&](QObject* owner) {
        return session->apply(owner, midtone_stretch(), midtone(0.2), cpu());
    });
    CHECK(result.kind == StepResult::Kind::applied);
    CHECK(result.message.contains(QStringLiteral("Composite")));
    CHECK(result.layer == top);
    CHECK(starbench::test::identical(*document().layer(image).pixels(), before));

    // An adjustment layer: the process with its parameters, live on what lies below.
    result = run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, midtone_stretch(), midtone(0.4));
    });
    const LayerId adjustment = document().active_layer();
    CHECK(result.layer == adjustment);
    CHECK(document().layer(adjustment).kind() == LayerKind::adjustment);
    CHECK(names(document()).first() == QStringLiteral("Histogram Stretch"));
    // Processes then act on the pixel layer below it.
    CHECK(starbench::app::target_name(document()) == QStringLiteral("Composite"));
    // New parameters are a step; undo brings the old ones back.
    run(*session, [&](QObject* owner) {
        return session->set_adjustment_parameters(owner, adjustment, midtone(0.1));
    });
    CHECK(*document().layer(adjustment).parameters() == midtone(0.1));
    undo(*session);
    CHECK(*document().layer(adjustment).parameters() == midtone(0.4));
    // Parameters of another process, and processes that cannot be adjustment layers.
    refused(*session, [&](QObject* owner) {
        return session->set_adjustment_parameters(
            owner, adjustment, starbench::app::test::process("auto_stretch").default_parameters());
    });
    for (const starbench::Process* process : starbench::all_processes()) {
        const starbench::ProcessDeclaration& declaration = process->declaration();
        INFO(declaration.identifier);
        CHECK(starbench::app::suits_adjustment_layer(declaration) ==
              (declaration.keeps_size && declaration.repeatable && !declaration.makes_selection &&
               !declaration.uses_catalogue &&
               (!declaration.uses_images || declaration.layer_without_images) &&
               declaration.external_tool.empty() && !declaration.header_only &&
               !declaration.every_layer && !declaration.defaults_incomplete));
    }
    CHECK(starbench::app::suits_adjustment_layer(midtone_stretch().declaration()));
    CHECK_FALSE(starbench::app::suits_adjustment_layer(
        starbench::app::test::process("star_selection").declaration()));
}

TEST_CASE("layers: the model and the panel follow the image through steps, undo and redo",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    LayersPanel panel;
    panel.resize(270, 420);
    panel.show();
    REQUIRE(QTest::qWaitForWindowExposed(&panel));
    CHECK(panel.empty_label()->isVisible());
    panel.set_session(session.get());
    const LayersModel& model = panel.model();
    // The header: the number of layers and the memory their pixels take, the image's name in
    // the tooltip.
    CHECK(panel.title_label()->text() == QStringLiteral("1 · 37 kB"));
    CHECK(panel.title_label()->toolTip().startsWith(QStringLiteral("test")));
    REQUIRE(model.rowCount() == 1);
    CHECK(model.index(0).data(LayersModel::details_role).toString() ==
          QStringLiteral("Pixel layer · 100 %"));
    CHECK_FALSE(model.index(0).data(LayersModel::thumbnail_role).value<QImage>().isNull());

    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, midtone_stretch(), midtone(0.3));
    });
    // From the top: the adjustment layer, the copy, the image.
    CHECK(rows(model) == QStringList{QStringLiteral("Histogram Stretch"),
                                     QStringLiteral("Composite"), QStringLiteral("Image")});
    CHECK(model.active_row() == 0);
    CHECK(model.index(0).data(LayersModel::adjustment_role).toBool());
    CHECK(model.index(0).data(LayersModel::details_role).toString() ==
          QStringLiteral("Adjustment: Histogram Stretch · 100 %"));
    // The pixel layer below the adjustment layer is what processes act on.
    CHECK(model.index(1).data(LayersModel::target_role).toBool());
    CHECK(model.index(1).data(LayersModel::editing_role).toString() ==
          QStringLiteral("Editing pixels"));
    CHECK(model.index(0).data(LayersModel::editing_role).toString().isEmpty());
    CHECK(model.position_of_row(0) == 2);
    undo(*session);
    CHECK(rows(model) == QStringList{QStringLiteral("Composite"), QStringLiteral("Image")});
    redo(*session);
    CHECK(model.rowCount() == 3);

    // A click on a row makes its layer active; not a step.
    const auto steps = session->document().history().size();
    panel.choose_row(2);
    CHECK(model.active_row() == 2);
    CHECK(session->document().active_layer() == model.layer_at(2));
    CHECK(session->document().history().size() == steps);

    // The eye hides and shows: no step.
    panel.toggle_visible(1);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(model.index(1).data(LayersModel::visible_role).toBool());
    CHECK(model.index(1)
              .data(LayersModel::details_role)
              .toString()
              .endsWith(QStringLiteral("hidden")));
    CHECK(session->document().history().size() == steps);

    // The opacity of the active layer, from its controls.
    panel.choose_row(1);
    CHECK(panel.opacity_box()->value() == 100);
    panel.set_opacity(0.4);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().layer(model.layer_at(1)).opacity() == 0.4);
    CHECK(panel.opacity_box()->value() == 40);
    undo(*session);
    CHECK(panel.opacity_box()->value() == 100);

    // The blend mode of the active layer, from its choice; the row's details name it.
    // Every mode in the engine's order, in its groups after separators, each with a tip.
    QComboBox* blend = panel.blend_box();
    const QStringList expected_list{QStringLiteral("Normal"),
                                    QString(),
                                    QStringLiteral("Darken"),
                                    QStringLiteral("Multiply"),
                                    QStringLiteral("Colour burn"),
                                    QStringLiteral("Linear burn"),
                                    QString(),
                                    QStringLiteral("Lighten"),
                                    QStringLiteral("Screen"),
                                    QStringLiteral("Colour dodge"),
                                    QStringLiteral("Add"),
                                    QString(),
                                    QStringLiteral("Overlay"),
                                    QStringLiteral("Soft light"),
                                    QStringLiteral("Hard light"),
                                    QStringLiteral("Vivid light"),
                                    QStringLiteral("Linear light"),
                                    QStringLiteral("Pin light"),
                                    QString(),
                                    QStringLiteral("Difference"),
                                    QStringLiteral("Exclusion"),
                                    QStringLiteral("Subtract"),
                                    QStringLiteral("Divide"),
                                    QString(),
                                    QStringLiteral("Hue"),
                                    QStringLiteral("Saturation"),
                                    QStringLiteral("Colour"),
                                    QStringLiteral("Luminosity")};
    REQUIRE(blend->count() == expected_list.size());
    std::size_t listed = 0;
    for (int i = 0; i < blend->count(); ++i) {
        CAPTURE(i);
        CHECK(blend->itemText(i) == expected_list[i]);
        const bool separator = expected_list[i].isEmpty();
        CHECK(blend->model()->index(i, 0).flags().testFlag(Qt::ItemIsEnabled) == !separator);
        if (!separator) {
            REQUIRE(listed < starbench::all_blend_modes().size());
            CHECK(blend->itemData(i).toInt() ==
                  static_cast<int>(starbench::all_blend_modes()[listed]));
            CHECK(blend->itemData(i, Qt::ToolTipRole).toString().endsWith(QLatin1Char('.')));
            ++listed;
        }
    }
    CHECK(listed == starbench::all_blend_modes().size());
    CHECK(blend->currentText() == QStringLiteral("Normal"));
    blend->setCurrentIndex(blend->findText(QStringLiteral("Soft light")));
    emit blend->activated(blend->currentIndex());
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().layer(model.layer_at(1)).blend_mode() ==
          starbench::BlendMode::soft_light);
    CHECK(model.index(1)
              .data(LayersModel::details_role)
              .toString()
              .contains(QStringLiteral("Soft light")));
    undo(*session);
    CHECK(blend->currentText() == QStringLiteral("Normal"));
    CHECK_FALSE(model.index(1)
                    .data(LayersModel::details_role)
                    .toString()
                    .contains(QStringLiteral("Soft light")));
    // One of the contrast modes added with the dodge and burn, chosen the same way.
    blend->setCurrentIndex(blend->findText(QStringLiteral("Vivid light")));
    emit blend->activated(blend->currentIndex());
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().layer(model.layer_at(1)).blend_mode() ==
          starbench::BlendMode::vivid_light);
    CHECK(blend->toolTip().startsWith(QStringLiteral("Blend mode: Vivid light.")));
    undo(*session);
    CHECK(blend->currentText() == QStringLiteral("Normal"));

    // Dropping the bottom row above the first one moves it to the top of the stack.
    const LayerId bottom = model.layer_at(2);
    panel.move_row(2, 0);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(model.layer_at(0) == bottom);
    CHECK(session->document().position_of(bottom) == 2);
    // A drop into the gap the row is in changes nothing.
    const auto before = session->document().history().size();
    panel.move_row(1, 1);
    panel.move_row(1, 2);
    QApplication::processEvents();
    CHECK(session->document().history().size() == before);
    // The gaps of the list: above the first row, between rows, below the last.
    const QRect first = panel.list()->visualRect(model.index(0));
    CHECK(panel.list()->gap_at(first.topLeft() + QPoint(4, 2)) == 0);
    CHECK(panel.list()->gap_at(first.bottomLeft() + QPoint(4, -2)) == 1);

    // The context menu has the actions of the row's layer, which it makes active.
    const auto menu = panel.context_menu(1);
    CHECK(model.active_row() == 1);
    QStringList entries;
    for (QAction* action : menu->actions()) {
        if (!action->isSeparator() && action->menu() == nullptr) {
            entries << action->objectName();
        }
    }
    for (const char* name : {"duplicate_layer", "rename_layer", "remove_layer", "hide_layer",
                             "add_mask_from_selection", "remove_mask"}) {
        INFO(name);
        CHECK(entries.contains(QString::fromLatin1(name)));
    }

    // Renaming in place goes through the model; the name changes with the step.
    QAbstractItemModel& editable = panel.model();
    editable.setData(model.index(1), QStringLiteral("Stars"), Qt::EditRole);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(model.index(1).data(Qt::DisplayRole).toString() == QStringLiteral("Stars"));

    // Without an image the panel says so.
    panel.set_session(nullptr);
    CHECK(model.rowCount() == 0);
    CHECK(panel.empty_label()->isVisible());
}

TEST_CASE("layers: the Layer menu and the layers panel in the main window", "[app][layers]") {
    WindowFixture fixture("menu");
    LayersPanel& panel = fixture.panel();
    CHECK(panel.isVisible());
    CHECK(panel.session() == &fixture.session());
    QMenu* menu = fixture.window.layer_menu();
    REQUIRE(menu != nullptr);
    CHECK(menu->title() == QStringLiteral("&Layer"));
    QAction* duplicate = fixture.actions().action(QStringLiteral("duplicate_layer"));
    REQUIRE(duplicate != nullptr);
    CHECK(duplicate->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_J));
    CHECK(menu->actions().contains(duplicate));
    // With a single pixel layer it cannot be removed or moved.
    CHECK_FALSE(fixture.actions().action(QStringLiteral("remove_layer"))->isEnabled());
    CHECK_FALSE(fixture.actions().action(QStringLiteral("move_layer_up"))->isEnabled());
    // The submenu of adjustment layers offers the processes that suit.
    QMenu* adjustments = fixture.actions().adjustment_menu();
    REQUIRE(adjustments != nullptr);
    CHECK(adjustments->findChild<QAction*>(QStringLiteral("adjustment_midtone_stretch")) !=
          nullptr);
    CHECK(adjustments->findChild<QAction*>(QStringLiteral("adjustment_star_selection")) == nullptr);
    // Nor a process whose defaults lack a value the user must give: its layer, made with them,
    // would be refused.
    CHECK(adjustments->findChild<QAction*>(QStringLiteral("adjustment_halo_removal")) == nullptr);

    fixture.trigger("new_pixel_layer");
    CHECK(panel.model().rowCount() == 2);
    fixture.trigger("duplicate_layer");
    CHECK(panel.model().rowCount() == 3);
    fixture.trigger("move_layer_down");
    CHECK(panel.model().active_row() == 1);
    fixture.trigger_without_step("hide_layer");
    CHECK_FALSE(panel.model().index(1).data(LayersModel::visible_role).toBool());
    fixture.trigger("add_mask_showing_all");
    CHECK(panel.model().index(1).data(LayersModel::mask_role).toBool());
    CHECK(fixture.actions().action(QStringLiteral("add_mask_showing_all"))->text() ==
          QStringLiteral("Reset Mask to Show &All"));
    fixture.actions().action(QStringLiteral("act_on_mask"))->trigger();
    CHECK(fixture.session().document().mask_selected());
    CHECK(panel.model().index(1).data(LayersModel::mask_selected_role).toBool());
    fixture.trigger("remove_layer");
    CHECK(panel.model().rowCount() == 2);

    // The image window says which layer processes act on.
    CHECK(fixture.window.active_image_window()->info_text().contains(QStringLiteral("2 layer")));

    // Undo in the Edit menu, and the panel follows.
    QObject owner;
    REQUIRE(fixture.session().undo(&owner));
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(panel.model().rowCount() == 3);

    // Folding: the history and the layers share the right edge and fold away together, and
    // come back together.
    auto* show_layers = fixture.window.findChild<QAction*>(QStringLiteral("show_layers"));
    REQUIRE(show_layers != nullptr);
    panel.set_expanded(false);
    CHECK_FALSE(fixture.window.history_panel().expanded());
    CHECK_FALSE(show_layers->isChecked());
    show_layers->trigger();
    CHECK(panel.expanded());
    CHECK(fixture.window.history_panel().expanded());
    // The View menu hides the layers alone.
    show_layers->trigger();
    CHECK_FALSE(panel.isVisible());
    CHECK(fixture.window.history_panel().expanded());
    show_layers->trigger();
    CHECK(panel.isVisible());
}

TEST_CASE("layers: process windows say which layer they act on", "[app][layers]") {
    WindowFixture fixture("process_window");
    ProcessWindow* window = fixture.window.open_process_window(midtone_stretch());
    REQUIRE(window != nullptr);
    // One layer: the texts stay as they are without layers.
    const auto line = [&] { return window->target_line()->text(); };
    CHECK_FALSE(line().contains(QStringLiteral("›")));
    fixture.trigger("new_pixel_layer");
    REQUIRE(wait_until([&] { return line().contains(QStringLiteral("›")); }));
    CHECK(line().contains(QStringLiteral("Composite")));
    // The button says what it does; its tooltip says it with the layer.
    CHECK(window->apply_button()->text() == QStringLiteral("Apply"));
    CHECK(window->apply_button()->toolTip().contains(QStringLiteral("› Composite")));
    // Choosing another layer changes it at once.
    fixture.panel().choose_row(1);
    CHECK(line().contains(QStringLiteral("Image")));
    // Applying acts on that layer only.
    const LayerId top = fixture.panel().model().layer_at(0);
    const Image before = *fixture.session().document().layer(top).pixels();
    window->apply();
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.session().document().history().size() == 2;
    }));
    CHECK(starbench::test::identical(*fixture.session().document().layer(top).pixels(), before));
}

TEST_CASE("layers: Histogram Stretch follows the process input and the selected mask",
          "[app][layers][stretch_editor]") {
    WindowFixture fixture("stretch_input");
    ImageSession& session = fixture.session();
    const Document& document = session.document();
    const LayerId base = document.active_layer();
    const auto pixels = document.layer(base).pixels();
    const auto& stretch = starbench::app::test::process("statistical_stretch");
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, stretch, stretch.default_parameters());
    });
    const LayerId adjustment = document.active_layer();
    REQUIRE(document.target().layer == base);
    REQUIRE(session.image()->at(0, 0) != pixels->at(0, 0));

    ProcessWindow* window = fixture.window.open_process_window(midtone_stretch());
    REQUIRE(window != nullptr);
    auto* editor = window->form().stretch_editor();
    REQUIRE(editor != nullptr);
    editor->set_marker_on(true);
    const auto check_input = [&](const Image& image) {
        REQUIRE(wait_until([&] { return !editor->histogram_pending(); }));
        REQUIRE(editor->histogram());
        const auto expected = starbench::app::fine_sample_histogram(image);
        CHECK((editor->histogram()->counts == expected.counts));
        window->show_pointer(&session, QPoint(0, 0));
        std::vector<float> samples;
        for (std::size_t c = 0; c < image.channels(); ++c) {
            samples.push_back(image.at(0, 0, c));
        }
        CHECK(editor->plot()->marker() == samples);
    };
    check_input(*pixels);

    run(session, [&](QObject* owner) { return session.add_layer_mask(owner, adjustment, false); });
    REQUIRE(session.set_active_layer(nullptr, adjustment, true));
    check_input(*document.layer(adjustment).mask());
    REQUIRE(session.set_active_layer(nullptr, base));
    check_input(*pixels);

    // A black layer covers the base. Choosing the base changes no document pixels.
    REQUIRE(session.set_active_layer(nullptr, adjustment));
    run(session, [&](QObject* owner) { return session.add_pixel_layer(owner, false); });
    const LayerId top = document.active_layer();
    check_input(*document.layer(top).pixels());
    REQUIRE(session.set_active_layer(nullptr, base));
    check_input(*pixels);
    REQUIRE(window->set_all_layers(true));
    check_input(*session.image());
    REQUIRE_FALSE(window->set_all_layers(false));
    check_input(*pixels);
}

TEST_CASE("layers: the window of an adjustment layer acts continuously, one step per editing run",
          "[app][layers]") {
    WindowFixture fixture("adjustment");
    ImageSession& session = fixture.session();
    const auto windows_before = fixture.window.process_windows().size();
    const QString image_name =
        QString::fromStdString(session.document().layer(session.document().active_layer()).name());

    // New Adjustment Layer > Histogram Stretch: the layer, then its window bound to it.
    QAction* entry = fixture.actions().adjustment_menu()->findChild<QAction*>(
        QStringLiteral("adjustment_midtone_stretch"));
    REQUIRE(entry != nullptr);
    entry->trigger();
    REQUIRE(wait_until([&] {
        return !session.busy() && fixture.window.process_windows().size() == windows_before + 1;
    }));
    const LayerId layer = session.document().active_layer();
    CHECK(session.document().layer(layer).kind() == LayerKind::adjustment);
    ProcessWindow* window = fixture.window.process_windows().back();
    CHECK(window->adjustment_layer() == layer);
    CHECK(window->target() == &session);
    // The layer acts continuously: nothing to apply, preview or pin; the target line says what
    // the window is bound to, and the window offers to flatten the layer into the pixels.
    CHECK(window->apply_button()->isHidden());
    CHECK(window->preview_box()->isHidden());
    CHECK(window->pin_button()->isHidden());
    CHECK(window->target_line()->isVisible());
    CHECK(window->target_line()->text().startsWith(QStringLiteral("Bound to ")));
    CHECK(window->target_line()->text().contains(QStringLiteral("Histogram Stretch")));
    CHECK(window->target_line()->note().contains(QStringLiteral("acts at once")));
    CHECK(window->flatten_button()->isVisible());
    CHECK(window->flatten_button()->isEnabled());
    CHECK(window->flatten_button()->text() == QStringLiteral("Flatten into %1").arg(image_name));
    CHECK_FALSE(window->change_pending());
    const ParameterSet defaults = *session.document().layer(layer).parameters();
    const auto parameters = [&] { return *session.document().layer(layer).parameters(); };
    const auto steps = session.document().history().size();
    const auto stored = [&] {
        return wait_until([&] { return !session.busy() && !window->change_pending(); });
    };

    // A change shows at once, and waits until it has settled.
    window->set_settle_delay(60'000);
    window->form().set_parameters(midtone(0.12));
    CHECK(window->change_pending());
    REQUIRE(wait_until([&] {
        const ImageSession::Shown shown = session.shown();
        return shown.preview && shown.preview_result && session.preview_owner() == window;
    }));
    // The image window marks it as a change that is stored once settled.
    CHECK(session.shown().layer_preview);
    CHECK(session.document().history().size() == steps);
    CHECK(parameters() == defaults);
    window->settle();
    REQUIRE(stored());
    CHECK(session.document().history().size() == steps + 1);
    CHECK(parameters() == midtone(0.12));
    CHECK(session.document().history().back().kind ==
          starbench::StepKind::set_adjustment_parameters);
    const std::string description = session.document().history().back().description;
    CHECK(description.find("Change the parameters of the layer") != std::string::npos);
    // The image shows the layer itself again.
    CHECK(session.preview_owner() != window);

    // The changes of one run continue its step; once settled, they are stored by themselves.
    window->form().set_parameters(midtone(0.15));
    window->settle();
    REQUIRE(stored());
    window->set_settle_delay(10);
    window->form().set_parameters(midtone(0.2));
    REQUIRE(stored());
    CHECK(parameters() == midtone(0.2));
    CHECK(session.document().history().size() == steps + 1);
    CHECK(session.document().history_position() == steps + 1);
    CHECK(session.document().history().back().description == description);
    // The console has one line for the run's step, not one per store.
    qsizetype lines = 0;
    for (const auto& line : fixture.window.log().entries()) {
        lines += line.text.contains(QStringLiteral("Change the parameters of the layer")) ? 1 : 0;
    }
    CHECK(lines == 1);

    // Undo goes back to the settings before the run, and the window shows them.
    undo(session);
    CHECK(parameters() == defaults);
    CHECK(window->form().parameters() == defaults);
    CHECK_FALSE(window->change_pending());
    // Redo, then a change: the undo ended the run, so the change is a step of its own.
    redo(session);
    CHECK(window->form().parameters() == midtone(0.2));
    window->form().set_parameters(midtone(0.25));
    REQUIRE(stored());
    CHECK(session.document().history().size() == steps + 2);
    // A different step in between ends the run as well.
    run(session, [&](QObject* owner) {
        return session.rename_layer(owner, layer, QStringLiteral("Stretch"));
    });
    CHECK(window->target_line()->text().contains(QStringLiteral("Stretch")));
    window->form().set_parameters(midtone(0.3));
    REQUIRE(stored());
    CHECK(session.document().history().size() == steps + 4);
    CHECK(session.document().history().back().description.find("'Stretch'") != std::string::npos);
    // Back to the settings before the run: the run's step goes away.
    window->form().set_parameters(midtone(0.25));
    REQUIRE(stored());
    CHECK(parameters() == midtone(0.25));
    CHECK(session.document().history().size() == steps + 3);
    CHECK(session.document().history().back().kind == starbench::StepKind::rename_layer);

    // Settings with a problem are not stored; the problem line says why, and the image shows the
    // layer as stored.
    ParameterSet wrong = midtone(0.25);
    wrong.set("black_point", 0.6);
    wrong.set("white_point", 0.5);
    window->form().set_parameters(wrong);
    CHECK_FALSE(window->problem_label()->isHidden());
    CHECK(window->problem_label()->text().contains(QStringLiteral("The layer keeps its settings")));
    CHECK(window->problem_label()->text().contains(QStringLiteral("white point")));
    window->settle();
    QTest::qWait(50);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(parameters() == midtone(0.25));
    CHECK(session.document().history().size() == steps + 3);
    CHECK(session.preview_owner() != window);

    // Reset gives the defaults, which are stored like any change.
    window->reset_button()->click();
    REQUIRE(stored());
    CHECK(window->problem_label()->isHidden());
    CHECK(parameters() == defaults);
    CHECK(session.document().history().size() == steps + 4);

    // Another change of the layer, such as an assistant's, shows in the window and ends the run.
    run(session, [&](QObject* owner) {
        return session.set_adjustment_parameters(owner, layer, midtone(0.4));
    });
    CHECK(window->form().parameters() == midtone(0.4));
    window->form().set_parameters(midtone(0.45));
    REQUIRE(stored());
    CHECK(session.document().history().size() == steps + 6);
}

TEST_CASE("layers: the window of an adjustment layer closes with the only image", "[app][layers]") {
    WindowFixture fixture("adjustment_only_image");
    ImageSession& session = fixture.session();
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.2));
    });
    const QPointer<ProcessWindow> window =
        fixture.window.open_adjustment_window(session, session.document().active_layer());
    REQUIRE(window != nullptr);
    // The window of the layer may be the active one or not.
    if (GENERATE(false, true)) {
        fixture.window.active_image_window()->setFocus();
    }
    fixture.window.close_all_images();
    CHECK(wait_until([&] { return window == nullptr; }));
    CHECK(fixture.window.image_windows().empty());
}

TEST_CASE("layers: an adjustment layer whose settings do not fit the image is refused",
          "[app][layers]") {
    WindowFixture fixture("adjustment_refused");
    ImageSession& session = fixture.session();
    const auto steps = session.document().history().size();
    // The points of the blue channel can only be checked against an image with three channels.
    ParameterSet crossed = midtone_stretch().default_parameters();
    crossed.set("black_point_blue", 0.6);
    crossed.set("white_point_blue", 0.4);
    REQUIRE_FALSE(midtone_stretch().check(crossed));
    const QString problem = session.adjustment_layer_problem(midtone_stretch(), crossed);
    CHECK(problem.contains(QStringLiteral("must be below its white point")));
    QObject owner;
    CHECK_FALSE(session.add_adjustment_layer(&owner, midtone_stretch(), crossed));
    CHECK_FALSE(session.busy());
    CHECK(session.document().history().size() == steps);

    run(session, [&](QObject* starter) {
        return session.add_adjustment_layer(starter, midtone_stretch(), midtone(0.2));
    });
    const LayerId layer = session.document().active_layer();
    CHECK_FALSE(session.set_adjustment_parameters(&owner, layer, crossed));
    CHECK_FALSE(session.busy());
    CHECK(*session.document().layer(layer).parameters() == midtone(0.2));
}

TEST_CASE("layers: a process that acts on every layer is no adjustment layer, and says why",
          "[app][layers][colour_profile]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3));
    const auto& convert = starbench::app::test::process("convert_to_srgb");
    const QString reason = refused(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, convert, convert.default_parameters());
    });
    CHECK(reason.contains(QStringLiteral("it acts on the pixels of every layer")));
}

TEST_CASE("layers: closing, reopening and flattening the window of an adjustment layer",
          "[app][layers]") {
    WindowFixture fixture("adjustment_flatten");
    ImageSession& session = fixture.session();
    const auto windows_before = fixture.window.process_windows().size();
    const LayerId image_layer = session.document().active_layer();
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.2));
    });
    const LayerId layer = session.document().active_layer();
    ProcessWindow* window = fixture.window.open_adjustment_window(session, layer);
    REQUIRE(window != nullptr);
    CHECK(window->form().parameters() == midtone(0.2));
    const auto steps = session.document().history().size();

    // Closing the window keeps what it showed: a change that waits is stored.
    window->set_settle_delay(60'000);
    window->form().set_parameters(midtone(0.1));
    window->parentWidget()->close();
    REQUIRE(wait_until([&] {
        return fixture.window.process_windows().size() == windows_before && !session.busy() &&
               *session.document().layer(layer).parameters() == midtone(0.1);
    }));
    CHECK(session.document().history().size() == steps + 1);

    // Opened again from the panel, with the parameters stored.
    LayersPanel& panel = fixture.panel();
    const int row = panel.model().row_of(layer);
    REQUIRE(row >= 0);
    panel.open_row(row);
    REQUIRE(fixture.window.process_windows().size() == windows_before + 1);
    ProcessWindow* reopened = fixture.window.process_windows().back();
    CHECK(reopened->adjustment_layer() == layer);
    CHECK(reopened->form().parameters() == midtone(0.1));
    CHECK(reopened->apply_button()->isHidden());
    // A second request activates the open window rather than opening another.
    CHECK(fixture.window.open_adjustment_window(session, layer) == reopened);
    CHECK(fixture.window.process_windows().size() == windows_before + 1);

    // Flatten into the pixels: a change that waits is stored first, then the layer goes into the
    // pixels as one more step, the image looks the same, and the window closes.
    reopened->set_settle_delay(60'000);
    reopened->form().set_parameters(midtone(0.05));
    const Image base = *session.document().layer(image_layer).pixels();
    // The display stretch is the user's switch: flattening and undo leave it as it is.
    starbench::app::ImageView& view = fixture.window.active_image_window()->view();
    view.set_display_stretch(true);
    // Only the automatic store is quiet. The explicit flatten has the same owner.
    std::vector<bool> quiet;
    QObject::connect(&session, &ImageSession::step_started, reopened, [&](QObject* owner) {
        if (owner == reopened) {
            quiet.push_back(
                owner->property(starbench::app::StepMark::quiet_ending_property).toBool());
        }
    });
    reopened->flatten_button()->click();
    REQUIRE(wait_until([&] {
        return fixture.window.process_windows().size() == windows_before && !session.busy();
    }));
    CHECK(quiet == std::vector<bool>{true, false});
    const Document& document = session.document();
    REQUIRE(document.layer_count() == 1);
    CHECK_FALSE(document.contains(layer));
    CHECK(document.history().size() == steps + 3);
    CHECK(document.history()[steps + 1].kind == starbench::StepKind::set_adjustment_parameters);
    CHECK(document.history().back().kind == starbench::StepKind::flatten_adjustment_layer);
    CHECK(document.history().back().description.find("Flatten the adjustment layer") !=
          std::string::npos);
    const Image expected = starbench::app::test::applied(base, midtone_stretch(), midtone(0.05));
    CHECK(starbench::test::identical(*document.layer(image_layer).pixels(), expected));
    CHECK(starbench::test::identical(*session.image(), expected));
    CHECK(view.display_stretch());

    // Undo brings the layer back with the stored settings.
    undo(session);
    REQUIRE(session.document().contains(layer));
    CHECK(*session.document().layer(layer).parameters() == midtone(0.05));
    CHECK(view.display_stretch());

    // Removing the layer: a window of it says that its layer is gone, and offers nothing.
    ProcessWindow* last = fixture.window.open_adjustment_window(session, layer);
    REQUIRE(last != nullptr);
    QObject owner;
    REQUIRE(session.remove_layer(&owner, layer));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(last->flatten_button()->isEnabled());
    CHECK(last->problem_label()->text().contains(QStringLiteral("adjustment layer")));
}

TEST_CASE("layers: a store that fails leaves the layer's settings and says why", "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const FailingProcess process;
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, process, process.with(0.1, false));
    });
    const LayerId layer = session->document().active_layer();
    const auto steps = session->document().history().size();
    starbench::app::ComputeDevices devices;
    devices.choose(std::nullopt);
    ProcessWindow window(process, devices);
    window.show();
    window.bind_to_adjustment_layer(*session, layer);
    window.set_settle_delay(60'000);

    // The preview fails and says so.
    window.form().set_parameters(process.with(0.2, true));
    REQUIRE(wait_until([&] {
        return window.message_label()->text().contains(QStringLiteral("failing as the test asked"));
    }));
    // Storing fails as well: the step is reported and the stored settings stay.
    window.settle();
    REQUIRE(wait_until([&] {
        return !session->busy() &&
               window.message_label()->text().contains(QStringLiteral("The image is unchanged"));
    }));
    CHECK(window.message_label()->text().contains(QStringLiteral("failing as the test asked")));
    CHECK(*session->document().layer(layer).parameters() == process.with(0.1, false));
    CHECK(session->document().history().size() == steps);
    CHECK(window.change_pending());
    // The next good change is stored.
    window.form().set_parameters(process.with(0.3, false));
    window.settle();
    REQUIRE(wait_until([&] { return !session->busy() && !window.change_pending(); }));
    CHECK(*session->document().layer(layer).parameters() == process.with(0.3, false));
    CHECK(session->document().history().size() == steps + 1);
}

TEST_CASE("layers: cancelling a queued rename preserves history", "[app][layers]") {
    SessionEnvironment environment;
    environment.pool.setMaxThreadCount(1);
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const auto id = session->document().active_layer();
    const auto name = session->document().layer(id).name();
    auto gate = std::make_shared<QSemaphore>();
    environment.pool.start([gate] { gate->acquire(); });
    QObject owner;
    CHECK(session->rename_layer(&owner, id, QStringLiteral("Sky")));
    CHECK(session->cancel_step());
    gate->release();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().layer(id).name() == name);
    CHECK(session->document().history().empty());
}

TEST_CASE("layers: closing during a store keeps Reset", "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const ParameterSet defaults = midtone_stretch().default_parameters();
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, midtone_stretch(), defaults);
    });
    const LayerId layer = session->document().active_layer();
    starbench::app::ComputeDevices devices;
    devices.choose(std::nullopt);
    auto editor = std::make_unique<ProcessWindow>(midtone_stretch(), devices);
    auto& window = *editor;
    window.show();
    window.bind_to_adjustment_layer(*session, layer);
    window.set_settle_delay(60'000);

    // A change is stored; while the store runs the layer still holds the defaults, and Reset
    // brings the form back to them.
    window.form().set_parameters(midtone(0.12));
    window.settle();
    REQUIRE(session->busy());
    window.reset_button()->click();
    CHECK(window.form().parameters() == defaults);
    CHECK(window.change_pending());
    editor.reset();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(*session->document().layer(layer).parameters() == defaults);
}

TEST_CASE("layers: Reset while a store runs keeps the defaults, also those the layer had before",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const ParameterSet defaults = midtone_stretch().default_parameters();
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, midtone_stretch(), defaults);
    });
    const LayerId layer = session->document().active_layer();
    starbench::app::ComputeDevices devices;
    devices.choose(std::nullopt);
    ProcessWindow window(midtone_stretch(), devices);
    window.show();
    window.bind_to_adjustment_layer(*session, layer);
    window.set_settle_delay(60'000);

    // A change is stored; while the store runs the layer still holds the defaults, and Reset
    // brings the form back to them.
    window.form().set_parameters(midtone(0.12));
    window.settle();
    REQUIRE(session->busy());
    window.reset_button()->click();
    CHECK(window.form().parameters() == defaults);
    CHECK(window.change_pending());
    // Once the store has ended the form keeps the defaults, and they are stored in turn.
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(*session->document().layer(layer).parameters() == midtone(0.12));
    CHECK(window.form().parameters() == defaults);
    CHECK(window.change_pending());
    window.settle();
    REQUIRE(wait_until([&] { return !session->busy() && !window.change_pending(); }));
    CHECK(window.form().parameters() == defaults);
    CHECK(*session->document().layer(layer).parameters() == defaults);
}

TEST_CASE("layers: Flatten Adjustment Layer, Merge Down and Flatten Image in the Layer menu",
          "[app][layers]") {
    WindowFixture fixture("merge");
    ImageSession& session = fixture.session();
    LayerActions& actions = fixture.actions();
    QMenu* menu = fixture.window.layer_menu();
    REQUIRE(menu != nullptr);
    QMenu context;
    actions.fill_context_menu(&context);
    QAction* flatten = actions.action(QStringLiteral("flatten_adjustment_layer"));
    QAction* merge = actions.action(QStringLiteral("merge_down"));
    QAction* flatten_image = actions.action(QStringLiteral("flatten_image"));
    for (QAction* action : {flatten, merge, flatten_image}) {
        REQUIRE(action != nullptr);
        CHECK(menu->actions().contains(action));
        CHECK(context.actions().contains(action));
    }
    CHECK(flatten->text() == QStringLiteral("&Flatten Adjustment Layer"));
    CHECK(merge->text() == QStringLiteral("Merge &Down"));
    CHECK(flatten_image->text() == QStringLiteral("Flatten &Image"));
    CHECK(merge->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_E));
    CHECK(flatten_image->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    CHECK(flatten_image->statusTip().contains(QStringLiteral("Hidden layers are dropped")));

    // A single layer: nothing to flatten or merge, and the tips say why.
    CHECK_FALSE(flatten->isEnabled());
    CHECK(flatten->toolTip().contains(QStringLiteral("not an adjustment layer")));
    CHECK_FALSE(merge->isEnabled());
    CHECK(merge->toolTip().contains(QStringLiteral("bottom")));
    CHECK_FALSE(flatten_image->isEnabled());
    CHECK(flatten_image->toolTip().contains(QStringLiteral("single layer")));

    // A copy of the image with an adjustment layer on top: flattened into the copy alone, which
    // covers everything below it, exactly.
    fixture.trigger("new_pixel_layer");
    const LayerId copy = session.document().active_layer();
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.1));
    });
    const LayerId adjustment = session.document().active_layer();
    CHECK(flatten->isEnabled());
    CHECK(merge->isEnabled());
    CHECK(flatten_image->isEnabled());
    Image before = *session.image();
    fixture.trigger("flatten_adjustment_layer");
    CHECK_FALSE(session.document().contains(adjustment));
    CHECK(session.document().layer_count() == 2);
    CHECK(session.document().active_layer() == copy);
    CHECK(starbench::test::identical(*session.image(), before));
    CHECK(session.document().history().back().kind ==
          starbench::StepKind::flatten_adjustment_layer);

    // The copy at half opacity, merged down into the image: the image looks the same.
    run(session, [&](QObject* owner) { return session.set_layer_opacity(owner, copy, 0.5); });
    before = *session.image();
    CHECK(merge->isEnabled());
    fixture.trigger("merge_down");
    CHECK(session.document().layer_count() == 1);
    CHECK_FALSE(session.document().contains(copy));
    CHECK(largest_difference(*session.image(), before) <= 1e-6);
    CHECK(session.document().history().back().kind == starbench::StepKind::merge_down);
    CHECK(session.document().history().back().description.find("Merge the layer") !=
          std::string::npos);

    // Merge Down refuses where the picture would change, and says why.
    fixture.trigger("new_pixel_layer");
    const LayerId screen = session.document().active_layer();
    run(session, [&](QObject* owner) { return session.set_layer_opacity(owner, screen, 0.5); });
    fixture.trigger("new_pixel_layer");
    const LayerId top = session.document().active_layer();
    run(session, [&](QObject* owner) {
        return session.set_layer_blend_mode(owner, top, starbench::BlendMode::screen);
    });
    CHECK_FALSE(merge->isEnabled());
    CHECK(merge->toolTip().contains(QStringLiteral("Screen")));
    CHECK(refused(session, [&](QObject* owner) {
              return session.merge_down(owner, top);
          }).contains(QStringLiteral("Screen")));

    // Flatten Image: one layer of what the image shows; hidden layers are dropped.
    fixture.trigger("new_pixel_layer");
    fixture.trigger_without_step("hide_layer");
    const auto layers = session.document().layer_count();
    before = *session.image();
    fixture.trigger("flatten_image");
    CHECK(session.document().layer_count() == 1);
    CHECK(largest_difference(*session.image(), before) <= 1e-6);
    CHECK(session.document().history().back().kind == starbench::StepKind::flatten_image);
    CHECK(session.document().history().back().description == "Flatten the image");
    CHECK_FALSE(flatten_image->isEnabled());
    CHECK(fixture.panel().model().rowCount() == 1);
    // One step: undo brings all layers back.
    undo(session);
    CHECK(session.document().layer_count() == layers);
    CHECK(fixture.panel().model().rowCount() == static_cast<int>(layers));
}

TEST_CASE("layers: the MCP tools flatten, merge down and flatten the image as steps",
          "[app][layers][mcp]") {
    WindowFixture fixture("mcp_merge");
    ImageSession& session = fixture.session();
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const int id = workspace.images().front().id;
    const auto call = [&](const QString& name, QJsonObject arguments) {
        arguments.insert(QStringLiteral("image"), id);
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(name, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value() && !session.busy(); }));
        return **result;
    };
    const auto text = [](const McpToolResult& result) {
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };
    const auto change = [&](const char* action, qint64 layer) {
        return call(QStringLiteral("change_layer"),
                    {{QStringLiteral("layer"), layer},
                     {QStringLiteral("action"), QString::fromLatin1(action)}});
    };
    const auto add_stretch = [&] {
        const McpToolResult added =
            call(QStringLiteral("add_adjustment_layer"),
                 {{QStringLiteral("process"), QStringLiteral("midtone_stretch")},
                  {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("midtone"), 0.2}}}});
        REQUIRE_FALSE(added.error);
        return added.structured.toObject().value(QStringLiteral("layer")).toInteger();
    };
    const qint64 image_layer = static_cast<qint64>(session.document().active_layer());

    // Flatten: the adjustment layer goes into the pixels; the image looks the same.
    qint64 adjustment = add_stretch();
    Image before = *session.image();
    McpToolResult result = change("flatten", adjustment);
    INFO(text(result).toStdString());
    REQUIRE_FALSE(result.error);
    CHECK(result.structured.toObject().value(QStringLiteral("layers")).toArray().size() == 1);
    CHECK(starbench::test::identical(*session.image(), before));
    CHECK(session.document().history().back().kind ==
          starbench::StepKind::flatten_adjustment_layer);
    const QJsonArray steps = call(QStringLiteral("history"), {})
                                 .structured.toObject()
                                 .value(QStringLiteral("steps"))
                                 .toArray();
    CHECK(steps.last().toObject().value(QStringLiteral("kind")) ==
          QStringLiteral("flatten_adjustment_layer"));
    // Refusals say why: a pixel layer, the bottom layer, a single layer.
    result = change("flatten", image_layer);
    CHECK(result.error);
    CHECK(text(result).contains(QStringLiteral("only an adjustment layer")));
    result = change("merge_down", image_layer);
    CHECK(result.error);
    CHECK(text(result).contains(QStringLiteral("bottom layer")));
    result = call(QStringLiteral("flatten_image"), {});
    CHECK(result.error);
    CHECK(text(result).contains(QStringLiteral("single layer")));

    // Merge down: an adjustment layer over a layer that covers everything is put into it.
    adjustment = add_stretch();
    before = *session.image();
    result = change("merge_down", adjustment);
    REQUIRE_FALSE(result.error);
    CHECK(session.document().layer_count() == 1);
    CHECK(starbench::test::identical(*session.image(), before));
    CHECK(session.document().history().back().kind == starbench::StepKind::merge_down);

    // Flatten the image: one layer of the composite, one step that undo takes back.
    add_stretch();
    add_stretch();
    before = *session.image();
    result = call(QStringLiteral("flatten_image"), {});
    REQUIRE_FALSE(result.error);
    CHECK(result.structured.toObject().value(QStringLiteral("layers")).toArray().size() == 1);
    CHECK(largest_difference(*session.image(), before) <= 1e-6);
    CHECK(session.document().history().back().kind == starbench::StepKind::flatten_image);
    REQUIRE_FALSE(call(QStringLiteral("undo"), {}).error);
    CHECK(session.document().layer_count() == 3);

    // set_parameters stays one step per call.
    const LayerId top = session.document().active_layer();
    REQUIRE(session.document().layer(top).kind() == LayerKind::adjustment);
    const auto count = session.document().history_position();
    for (const double midtone_value : {0.3, 0.35}) {
        result = call(QStringLiteral("change_layer"),
                      {{QStringLiteral("layer"), static_cast<qint64>(top)},
                       {QStringLiteral("action"), QStringLiteral("set_parameters")},
                       {QStringLiteral("parameters"),
                        QJsonObject{{QStringLiteral("midtone"), midtone_value}}}});
        REQUIRE_FALSE(result.error);
    }
    CHECK(session.document().history().size() == count + 2);
}

TEST_CASE("layers: renaming the bottom layer reuses the display even without a render cache",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(32, 24, 1));
    session->set_render_cache_limit(0);
    const auto bottom = session->document().active_layer();
    const auto& invert = starbench::app::test::process("invert");
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, invert, invert.default_parameters());
    });
    const auto before = session->image();
    run(*session, [&](QObject* owner) {
        return session->rename_layer(owner, bottom, QStringLiteral("Sky"));
    });
    CHECK(session->document().layer(bottom).name() == "Sky");
    CHECK(session->image() == before);
    CHECK(session->document().history().back().kind == starbench::StepKind::rename_layer);
}

TEST_CASE("layers: saving a layered image writes the composite and says so", "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(32, 24, 1));
    CHECK_FALSE(starbench::app::saving_flattens(session->document()));
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, false); });
    run(*session, [&](QObject* owner) {
        return session->set_layer_opacity(owner, session->document().active_layer(), 0.5);
    });
    CHECK(starbench::app::saving_flattens(session->document()));
    const auto directory = starbench::test::fresh_directory("app_layers_save");
    const auto path = directory / "flat.fits";
    const starbench::SaveOptions options;
    const StepResult result = run(*session, [&](QObject* owner) {
        return session->save_as(owner, QString::fromStdString(path.string()), options,
                                std::nullopt);
    });
    CHECK(result.kind == StepResult::Kind::saved);
    CHECK(result.message.contains(QStringLiteral("flattened")));
    const Image saved = starbench::load_image(path);
    CHECK(saved.at(5, 5, 0) == session->image()->at(5, 5, 0));
    // The layers stay in the program.
    CHECK(session->document().layer_count() == 2);
}

TEST_CASE("layers: the MCP tools list and change layers as steps", "[app][layers][mcp]") {
    WindowFixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& name, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(name, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const int id = workspace.images().front().id;
    const auto arguments = [&](QJsonObject more) {
        more.insert(QStringLiteral("image"), id);
        return more;
    };
    const auto success = [&](const QString& name, const QJsonObject& more) {
        const McpToolResult result = call(name, arguments(more));
        INFO(name.toStdString() << ": "
                                << result.content.last()
                                       .toObject()
                                       .value(QStringLiteral("text"))
                                       .toString()
                                       .toStdString());
        REQUIRE_FALSE(result.error);
        return result.structured.toObject();
    };
    const auto failure = [&](const QString& name, const QJsonObject& more) {
        const McpToolResult result = call(name, arguments(more));
        CHECK(result.error);
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };

    QJsonObject listed = success(QStringLiteral("list_layers"), {});
    REQUIRE(listed.value(QStringLiteral("layers")).toArray().size() == 1);
    const qint64 image_layer = listed.value(QStringLiteral("active_layer")).toInteger();
    CHECK(listed.value(QStringLiteral("target")).toObject().value(QStringLiteral("part")) ==
          QStringLiteral("pixels"));

    // An adjustment layer with parameters, as a step the user can undo.
    QJsonObject added =
        success(QStringLiteral("add_adjustment_layer"),
                {{QStringLiteral("process"), QStringLiteral("midtone_stretch")},
                 {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("midtone"), 0.2}}},
                 {QStringLiteral("name"), QStringLiteral("Stretch")}});
    const qint64 adjustment = added.value(QStringLiteral("layer")).toInteger();
    const QJsonArray layers = added.value(QStringLiteral("layers")).toArray();
    REQUIRE(layers.size() == 2);
    const QJsonObject top = layers[0].toObject();
    CHECK(top.value(QStringLiteral("id")).toInteger() == adjustment);
    CHECK(top.value(QStringLiteral("kind")) == QStringLiteral("adjustment"));
    CHECK(top.value(QStringLiteral("name")) == QStringLiteral("Stretch"));
    CHECK(top.value(QStringLiteral("process")) == QStringLiteral("midtone_stretch"));
    CHECK(top.value(QStringLiteral("parameters")).toObject().value(QStringLiteral("midtone")) ==
          0.2);
    CHECK(top.value(QStringLiteral("position")) == 1);
    CHECK(fixture.panel().model().rowCount() == 2);
    // Processes that cannot be adjustment layers, and parameters out of range.
    CHECK(failure(QStringLiteral("add_adjustment_layer"),
                  {{QStringLiteral("process"), QStringLiteral("star_selection")}})
              .contains(QStringLiteral("cannot be an adjustment layer")));
    failure(QStringLiteral("add_adjustment_layer"),
            {{QStringLiteral("process"), QStringLiteral("midtone_stretch")},
             {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("midtone"), 7}}}});

    const auto change = [&](const char* action, qint64 layer, QJsonObject more = {}) {
        more.insert(QStringLiteral("layer"), layer);
        more.insert(QStringLiteral("action"), QString::fromLatin1(action));
        return success(QStringLiteral("change_layer"), more);
    };
    // New parameters keep those not given.
    QJsonObject changed = change(
        "set_parameters", adjustment,
        {{QStringLiteral("parameters"), QJsonObject{{QStringLiteral("black_point"), 0.001}}}});
    const QJsonObject stored = changed.value(QStringLiteral("layers"))
                                   .toArray()[0]
                                   .toObject()
                                   .value(QStringLiteral("parameters"))
                                   .toObject();
    CHECK(stored.value(QStringLiteral("midtone")) == 0.2);
    CHECK(stored.value(QStringLiteral("black_point")) == 0.001);

    change("set_opacity", adjustment, {{QStringLiteral("opacity"), 0.5}});
    CHECK(fixture.session().document().layer(static_cast<LayerId>(adjustment)).opacity() == 0.5);
    changed = change("set_blend_mode", adjustment,
                     {{QStringLiteral("blend_mode"), QStringLiteral("multiply")}});
    CHECK(fixture.session().document().layer(static_cast<LayerId>(adjustment)).blend_mode() ==
          starbench::BlendMode::multiply);
    // Every mode by its identifier, read back from the layers the tool returns.
    for (const starbench::BlendMode mode : starbench::all_blend_modes()) {
        const QString identifier = QString::fromUtf8(starbench::blend_mode_identifier(mode));
        CAPTURE(identifier);
        changed =
            change("set_blend_mode", adjustment, {{QStringLiteral("blend_mode"), identifier}});
        CHECK(fixture.session().document().layer(static_cast<LayerId>(adjustment)).blend_mode() ==
              mode);
        CHECK(changed.value(QStringLiteral("layers"))
                  .toArray()[0]
                  .toObject()
                  .value(QStringLiteral("blend_mode")) == identifier);
    }
    change("set_blend_mode", adjustment,
           {{QStringLiteral("blend_mode"), QStringLiteral("multiply")}});
    CHECK(failure(QStringLiteral("change_layer"),
                  {{QStringLiteral("layer"), adjustment},
                   {QStringLiteral("action"), QStringLiteral("set_blend_mode")},
                   {QStringLiteral("blend_mode"), QStringLiteral("glow")}})
              .contains(QStringLiteral("multiply")));
    // Hiding is no step: the history keeps its steps.
    const auto before_hiding = fixture.session().document().history().size();
    changed = change("hide", adjustment);
    CHECK_FALSE(fixture.session().document().layer(static_cast<LayerId>(adjustment)).visible());
    CHECK(fixture.session().document().history().size() == before_hiding);
    CHECK(changed.value(QStringLiteral("history_position")) == static_cast<qint64>(before_hiding));
    CHECK(changed.value(QStringLiteral("layer")) == adjustment);
    change("rename", image_layer, {{QStringLiteral("name"), QStringLiteral("Base")}});
    changed = change("duplicate", image_layer);
    const qint64 copy = changed.value(QStringLiteral("layer")).toInteger();
    CHECK(copy != image_layer);
    change("move", adjustment, {{QStringLiteral("index"), 0}});
    CHECK(fixture.session().document().position_of(static_cast<LayerId>(adjustment)) == 0);
    change("add_mask_showing_all", copy);
    change("invert_mask", copy);
    // Choosing the mask is not a step.
    const auto steps = fixture.session().document().history().size();
    changed = change("set_active", copy, {{QStringLiteral("mask"), true}});
    CHECK(changed.value(QStringLiteral("mask_selected")).toBool());
    CHECK(changed.value(QStringLiteral("target")).toObject().value(QStringLiteral("part")) ==
          QStringLiteral("mask"));
    CHECK(fixture.session().document().history().size() == steps);
    change("remove_mask", copy);
    change("remove", copy);
    CHECK_FALSE(fixture.session().document().contains(static_cast<LayerId>(copy)));

    // Refusals: arguments that belong to another action, unknown layers, the only pixel layer.
    CHECK(
        failure(QStringLiteral("change_layer"), {{QStringLiteral("layer"), image_layer},
                                                 {QStringLiteral("action"), QStringLiteral("hide")},
                                                 {QStringLiteral("opacity"), 0.5}})
            .contains(QStringLiteral("set_opacity")));
    CHECK(failure(
              QStringLiteral("change_layer"),
              {{QStringLiteral("layer"), 999}, {QStringLiteral("action"), QStringLiteral("hide")}})
              .contains(QStringLiteral("no layer 999")));
    failure(QStringLiteral("change_layer"), {{QStringLiteral("layer"), image_layer},
                                             {QStringLiteral("action"), QStringLiteral("remove")}});
    failure(QStringLiteral("change_layer"),
            {{QStringLiteral("layer"), image_layer},
             {QStringLiteral("action"), QStringLiteral("set_parameters")},
             {QStringLiteral("parameters"), QJsonObject{}}});

    // Every change is in the history and the undo tool takes it back.
    const QJsonObject history = success(QStringLiteral("history"), {});
    const QJsonArray history_steps = history.value(QStringLiteral("steps")).toArray();
    CHECK(history_steps.first().toObject().value(QStringLiteral("kind")) ==
          QStringLiteral("add_layer"));
    for (const auto& step : history_steps) {
        CHECK(step.toObject().value(QStringLiteral("kind")) != QStringLiteral("set_visibility"));
    }
    success(QStringLiteral("undo"), {{QStringLiteral("count"), 2}});
    CHECK(fixture.session().document().contains(static_cast<LayerId>(copy)));

    // Showing a layer after an undo keeps the steps that can be redone.
    const auto length = fixture.session().document().history().size();
    const auto position = fixture.session().document().history_position();
    change("show", adjustment);
    CHECK(fixture.session().document().layer(static_cast<LayerId>(adjustment)).visible());
    CHECK(fixture.session().document().history().size() == length);
    CHECK(fixture.session().document().history_position() == position);
    CHECK(fixture.session().document().can_redo());
    success(QStringLiteral("redo"), {});
    CHECK(fixture.session().document().history_position() == position + 1);
    CHECK(fixture.session().document().layer(static_cast<LayerId>(adjustment)).visible());
}

TEST_CASE("layers: groups in the panel, the Layer menu and drag and drop",
          "[app][layers][groups]") {
    WindowFixture fixture("groups");
    ImageSession& session = fixture.session();
    LayersPanel& panel = fixture.panel();
    const LayersModel& model = panel.model();
    const auto document = [&]() -> const Document& { return session.document(); };
    const LayerId image = document().active_layer();
    fixture.trigger("new_pixel_layer");
    const LayerId composite = document().active_layer();
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.3));
    });
    const LayerId stretch = document().active_layer();
    const auto picture = [&] { return *session.image(); };

    // The shortcuts of grouping, and the menu entries.
    CHECK(fixture.actions().action(QStringLiteral("group_layer"))->shortcut() ==
          QKeySequence(Qt::CTRL | Qt::Key_G));
    CHECK(fixture.actions().action(QStringLiteral("ungroup"))->shortcut() ==
          QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    CHECK(fixture.actions()
              .action(QStringLiteral("ungroup"))
              ->toolTip()
              .contains(QStringLiteral("opacity and mask are dropped")));
    CHECK_FALSE(fixture.actions().action(QStringLiteral("ungroup"))->isEnabled());
    CHECK_FALSE(fixture.actions().action(QStringLiteral("merge_group"))->isEnabled());

    // Group Layer: the adjustment layer goes into a new group, which becomes active; the image
    // stays the same.
    const Image before = picture();
    fixture.trigger("group_layer");
    const LayerId group = document().active_layer();
    REQUIRE(document().layer(group).kind() == LayerKind::group);
    CHECK(document().layer(stretch).parent() == group);
    CHECK(starbench::test::identical(picture(), before));
    CHECK(rows(model) == QStringList{QStringLiteral("Group"), QStringLiteral("Histogram Stretch"),
                                     QStringLiteral("Composite"), QStringLiteral("Image")});
    CHECK(model.index(0).data(LayersModel::group_role).toBool());
    CHECK(model.index(0).data(LayersModel::expanded_role).toBool());
    CHECK(model.index(0).data(LayersModel::tree_role).toBool());
    CHECK(model.index(1).data(LayersModel::depth_role).toInt() == 1);
    CHECK(model.index(2).data(LayersModel::depth_role).toInt() == 0);
    CHECK(model.index(0).data(LayersModel::details_role).toString() ==
          QStringLiteral("Group of 1 layer · 100 %"));
    // Processes act on the pixel layer below the group, marked in its row.
    CHECK(model.index(2).data(LayersModel::target_role).toBool());
    CHECK(model.index(2)
              .data(Qt::ToolTipRole)
              .toString()
              .contains(QStringLiteral("the active layer above it is a group")));
    CHECK(fixture.actions().action(QStringLiteral("ungroup"))->isEnabled());
    CHECK(fixture.actions().action(QStringLiteral("merge_group"))->isEnabled());
    CHECK_FALSE(panel.blend_box()->isEnabled());
    // The tools refuse a group, with a reason for the hint line.
    CHECK(starbench::app::paint_problem(document(), false).contains(QStringLiteral("is a group")));
    CHECK(starbench::app::clone_problem(document()).contains(QStringLiteral("is a group")));
    CHECK(starbench::app::transform_problem(document(), group)
              .contains(QStringLiteral("is a group")));

    // Folding the group away is no step, and the active layer stays listed.
    const auto steps = document().history().size();
    panel.choose_row(1);
    CHECK(document().active_layer() == stretch);
    panel.set_row_expanded(0, false);
    CHECK(rows(model) == QStringList{QStringLiteral("Group"), QStringLiteral("Composite"),
                                     QStringLiteral("Image")});
    CHECK_FALSE(model.index(0).data(LayersModel::expanded_role).toBool());
    CHECK(document().active_layer() == group);
    CHECK(document().history().size() == steps);
    // Choosing a layer in it from elsewhere unfolds it.
    QObject chooser;
    REQUIRE(session.set_active_layer(&chooser, stretch));
    CHECK(model.rowCount() == 4);
    CHECK(model.active_row() == 1);

    // Dropping a row onto the group puts it in, at the top of its layers.
    QApplication::processEvents();
    const QRect group_rect = panel.list()->visualRect(model.index(0));
    const starbench::app::LayerDrop into = panel.list()->drop_at(group_rect.center());
    CHECK(into.into == 0);
    panel.drop_row(2, into);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(document().layer(composite).parent() == group);
    CHECK(document().children(group) == std::vector<LayerId>{stretch, composite});
    CHECK(rows(model) == QStringList{QStringLiteral("Group"), QStringLiteral("Composite"),
                                     QStringLiteral("Histogram Stretch"), QStringLiteral("Image")});
    CHECK(document().history().back().description ==
          "Move the layer 'Composite' into the group 'Group'");
    undo(session);
    CHECK(document().layer(composite).parent() == LayerId{});
    QApplication::processEvents();

    // A drag shows where the row goes: a frame for a drop into the group, a line for a gap; the
    // drop moves the layer.
    QMimeData mime;
    mime.setData(QString::fromLatin1(starbench::app::LayerList::mime_type),
                 QByteArray::number(static_cast<qulonglong>(image)));
    QWidget* viewport = panel.list()->viewport();
    QDragEnterEvent enter(group_rect.center(), Qt::MoveAction, &mime, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(viewport, &enter);
    CHECK(enter.isAccepted());
    QDragMoveEvent hover(group_rect.center(), Qt::MoveAction, &mime, Qt::LeftButton,
                         Qt::NoModifier);
    QApplication::sendEvent(viewport, &hover);
    CHECK(panel.list()->drop_shown().into == 0);
    const QRect stretch_rect = panel.list()->visualRect(model.index(1));
    QDragMoveEvent between(stretch_rect.topLeft() + QPoint(60, 3), Qt::MoveAction, &mime,
                           Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &between);
    CHECK(panel.list()->drop_shown() ==
          starbench::app::LayerDrop{.gap = 1, .depth = 1, .into = -1});
    // Rendered with the line, which the tour shows.
    CHECK_FALSE(viewport->grab().isNull());
    QDropEvent drop(QPointF(stretch_rect.topLeft() + QPoint(60, 3)), Qt::MoveAction, &mime,
                    Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &drop);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(panel.list()->drop_shown().gap == -1);
    // The image layer is the top layer of the group now: above the stretch.
    REQUIRE(document().children(group) == std::vector<LayerId>{stretch, image});
    undo(session);
    CHECK(document().layer(image).parent() == LayerId{});
    QApplication::processEvents();
    // In the lower half of the last row of a group, the distance from the left chooses the level.
    const QRect last_inside = panel.list()->visualRect(model.index(1));
    CHECK(panel.list()->drop_at(last_inside.bottomLeft() + QPoint(200, -2)).depth == 1);
    CHECK(panel.list()->drop_at(last_inside.bottomLeft() + QPoint(8, -2)).depth == 0);
    // Below the last row: the bottom of the stack.
    const QRect bottom = panel.list()->visualRect(model.index(model.rowCount() - 1));
    CHECK(panel.list()->drop_at(bottom.bottomLeft() + QPoint(8, 20)) ==
          starbench::app::LayerDrop{.gap = 4, .depth = 0, .into = -1});

    // Move Up at the top of a group moves the layer out, above the group; Move Down at the
    // bottom of the stack's top level is disabled.
    panel.choose_row(1);
    fixture.trigger("move_layer_up");
    CHECK(document().layer(stretch).parent() == LayerId{});
    CHECK(document().position_of(stretch) == document().position_of(group) + 1);
    undo(session);
    CHECK(document().layer(stretch).parent() == group);
    panel.choose_row(3);
    CHECK_FALSE(fixture.actions().action(QStringLiteral("move_layer_down"))->isEnabled());
    // Move Up past the group steps over it as a whole.
    panel.choose_row(2);
    fixture.trigger("move_layer_up");
    CHECK(document().position_of(composite) == 3);
    CHECK(document().layer(composite).parent() == LayerId{});
    undo(session);

    // A hidden group: its layers are drawn as hidden. Hiding is no step; the eye shows it again.
    panel.toggle_visible(0);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(model.index(1).data(LayersModel::shown_role).toBool());
    CHECK(model.index(1)
              .data(LayersModel::details_role)
              .toString()
              .contains(QStringLiteral("in a hidden group")));
    panel.toggle_visible(0);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(model.index(1).data(LayersModel::shown_role).toBool());

    // Ungroup drops the group's opacity.
    panel.choose_row(0);
    panel.set_opacity(0.5);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const Image half = picture();
    CHECK_FALSE(starbench::test::identical(half, before));
    // Merge Group keeps the picture.
    fixture.trigger("merge_group");
    CHECK(document().layer(group).kind() == LayerKind::pixel);
    CHECK(document().layer(group).opacity() == 0.5);
    CHECK(starbench::test::identical(picture(), half));
    undo(session);
    fixture.trigger("ungroup");
    CHECK_FALSE(document().contains(group));
    CHECK(document().layer(stretch).parent() == LayerId{});
    CHECK(starbench::test::identical(picture(), before));
    CHECK_FALSE(model.index(0).data(LayersModel::tree_role).toBool());
    undo(session);
    CHECK(document().contains(group));

    // New Group: empty, above the active layer.
    panel.choose_row(model.row_of(image));
    fixture.trigger("new_group");
    const LayerId empty = document().active_layer();
    CHECK(document().layer(empty).kind() == LayerKind::group);
    CHECK(document().position_of(empty) == document().position_of(image) + 1);
    CHECK(document().children(empty).empty());
    CHECK_FALSE(fixture.actions().action(QStringLiteral("merge_group"))->isEnabled());
    // Removing a group takes what is in it.
    panel.choose_row(model.row_of(group));
    CHECK(fixture.actions().action(QStringLiteral("remove_layer"))->text() ==
          QStringLiteral("&Remove Group"));
    fixture.trigger("remove_layer");
    CHECK_FALSE(document().contains(stretch));

    // The context menu has the group actions.
    const auto menu = panel.context_menu(model.row_of(empty));
    QStringList entries;
    for (QAction* action : menu->actions()) {
        entries << action->objectName();
    }
    for (const char* name : {"group_layer", "ungroup", "merge_group"}) {
        INFO(name);
        CHECK(entries.contains(QString::fromLatin1(name)));
    }
}

TEST_CASE("layers: the MCP tools make, list, fill and undo groups", "[app][layers][mcp][groups]") {
    WindowFixture fixture("mcp_groups");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const int id = workspace.images().front().id;
    const auto call = [&](const QString& name, QJsonObject arguments) {
        arguments.insert(QStringLiteral("image"), id);
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(name, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto success = [&](const QString& name, const QJsonObject& arguments) {
        const McpToolResult result = call(name, arguments);
        INFO(name.toStdString() << ": "
                                << result.content.last()
                                       .toObject()
                                       .value(QStringLiteral("text"))
                                       .toString()
                                       .toStdString());
        REQUIRE_FALSE(result.error);
        return result.structured.toObject();
    };
    const Document& document = fixture.session().document();
    const LayerId image = document.active_layer();
    QJsonObject added = success(QStringLiteral("add_adjustment_layer"),
                                {{QStringLiteral("process"), QStringLiteral("midtone_stretch")}});
    const qint64 stretch = added.value(QStringLiteral("layer")).toInteger();

    // A group around the adjustment layer, then one empty group.
    added =
        success(QStringLiteral("add_group"), {{QStringLiteral("layer"), stretch},
                                              {QStringLiteral("name"), QStringLiteral("Glow")}});
    const qint64 glow = added.value(QStringLiteral("active_layer")).toInteger();
    const QJsonArray listed = added.value(QStringLiteral("layers")).toArray();
    REQUIRE(listed.size() == 3);
    const QJsonObject group_entry = listed[0].toObject();
    CHECK(group_entry.value(QStringLiteral("kind")) == QStringLiteral("group"));
    CHECK(group_entry.value(QStringLiteral("name")) == QStringLiteral("Glow"));
    CHECK(group_entry.value(QStringLiteral("layers")) == 1);
    CHECK(group_entry.value(QStringLiteral("depth")) == 0);
    const QJsonObject inside = listed[1].toObject();
    CHECK(inside.value(QStringLiteral("id")).toInteger() == stretch);
    CHECK(inside.value(QStringLiteral("parent")).toInteger() == glow);
    CHECK(inside.value(QStringLiteral("depth")) == 1);
    CHECK(inside.value(QStringLiteral("index")) == 0);
    CHECK(listed[2].toObject().value(QStringLiteral("parent")) == 0);
    CHECK(document.history().back().kind == starbench::StepKind::group_layer);

    // Move the image layer into the group, below the stretch, and out again.
    const auto change = [&](const char* action, qint64 layer, QJsonObject more = {}) {
        more.insert(QStringLiteral("layer"), layer);
        more.insert(QStringLiteral("action"), QString::fromLatin1(action));
        return success(QStringLiteral("change_layer"), more);
    };
    const auto image_id = static_cast<qint64>(image);
    change("move", image_id, {{QStringLiteral("parent"), glow}, {QStringLiteral("index"), 0}});
    CHECK(document.children(static_cast<LayerId>(glow)) ==
          std::vector<LayerId>{image, static_cast<LayerId>(stretch)});
    const McpToolResult outside =
        call(QStringLiteral("change_layer"), {{QStringLiteral("layer"), image_id},
                                              {QStringLiteral("action"), QStringLiteral("move")},
                                              {QStringLiteral("parent"), stretch},
                                              {QStringLiteral("index"), 0}});
    CHECK(outside.error);
    change("move", image_id, {{QStringLiteral("parent"), 0}, {QStringLiteral("index"), 0}});
    CHECK(document.layer(image).parent() == LayerId{});
    change("set_opacity", glow, {{QStringLiteral("opacity"), 0.5}});
    CHECK(document.layer(static_cast<LayerId>(glow)).opacity() == 0.5);
    const McpToolResult blend = call(QStringLiteral("change_layer"),
                                     {{QStringLiteral("layer"), glow},
                                      {QStringLiteral("action"), QStringLiteral("set_blend_mode")},
                                      {QStringLiteral("blend_mode"), QStringLiteral("screen")}});
    CHECK(blend.error);

    const Image shown = *fixture.session().image();
    change("merge_group", glow);
    CHECK(document.layer(static_cast<LayerId>(glow)).kind() == LayerKind::pixel);
    CHECK(starbench::test::identical(*fixture.session().image(), shown));
    success(QStringLiteral("undo"), {});
    change("ungroup", glow);
    CHECK_FALSE(document.contains(static_cast<LayerId>(glow)));
    const QJsonObject history = success(QStringLiteral("history"), {});
    CHECK(history.value(QStringLiteral("steps"))
              .toArray()
              .last()
              .toObject()
              .value(QStringLiteral("kind")) == QStringLiteral("ungroup"));
    success(QStringLiteral("undo"), {});
    CHECK(document.contains(static_cast<LayerId>(glow)));

    // An empty group above the active layer.
    added = success(QStringLiteral("add_group"), {});
    const auto empty =
        static_cast<LayerId>(added.value(QStringLiteral("active_layer")).toInteger());
    CHECK(document.layer(empty).name() == "Group");
    CHECK(document.children(empty).empty());
    CHECK(call(QStringLiteral("change_layer"),
               {{QStringLiteral("layer"), static_cast<qint64>(empty)},
                {QStringLiteral("action"), QStringLiteral("merge_group")}})
              .error);
}

TEST_CASE("layers: clipping in the layers panel, the Layer menu and with Alt+click",
          "[app][layers][clip]") {
    WindowFixture fixture("clip");
    ImageSession& session = fixture.session();
    LayersPanel& panel = fixture.panel();
    const Document& document = session.document();
    const LayerId image = document.active_layer();
    QAction* clip = fixture.actions().action(QStringLiteral("clip_layer"));
    REQUIRE(clip != nullptr);
    CHECK(clip->shortcut() == QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_G));
    // No other action of the main window has the shortcut.
    for (const QAction* other : fixture.window.findChildren<QAction*>()) {
        if (other != clip) {
            CHECK(other->shortcut() != clip->shortcut());
        }
    }
    CHECK(fixture.window.layer_menu()->actions().contains(clip));
    // The bottom layer cannot be clipped: the action says why.
    CHECK(clip->text() == QStringLiteral("&Clip to Layer Below"));
    CHECK_FALSE(clip->isEnabled());
    CHECK(clip->toolTip().contains(QStringLiteral("bottom layer")));

    // A copy of the image above it, then a new adjustment layer, which starts unclipped.
    fixture.trigger("new_pixel_layer");
    const LayerId base = document.active_layer();
    run(session, [&](QObject* owner) { return session.set_layer_opacity(owner, base, 0.5); });
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.2));
    });
    const LayerId stretch = document.active_layer();
    CHECK_FALSE(document.layer(stretch).clipped());
    REQUIRE(panel.model().row_of(stretch) == 0);
    CHECK_FALSE(panel.model().index(0).data(LayersModel::clipped_role).toBool());
    const QRect stretch_rect = panel.list()->visualRect(panel.model().index(0));
    const QImage unclipped_row = panel.list()->viewport()->grab(stretch_rect).toImage();

    // Clip to Layer Below in the context menu of the row, as one step.
    const std::unique_ptr<QMenu> menu = panel.context_menu(0);
    REQUIRE(menu != nullptr);
    CHECK(menu->actions().contains(clip));
    REQUIRE(clip->isEnabled());
    const Image before = *session.image();
    fixture.trigger("clip_layer");
    CHECK(document.layer(stretch).clipped());
    CHECK(document.clip_base(stretch) == base);
    CHECK(document.history().back().kind == starbench::StepKind::clip_layer);
    CHECK(document.history().back().description == "Clip the layer '" +
                                                       document.layer(stretch).name() + "' to '" +
                                                       document.layer(base).name() + "'");
    CHECK(clip->text() == QStringLiteral("&Release from Layer Below"));
    CHECK(clip->isEnabled());
    // The row is marked: indented by the bent arrow, and its tooltip names the base.
    CHECK(panel.model().index(0).data(LayersModel::clipped_role).toBool());
    CHECK(panel.model()
              .index(0)
              .data(Qt::ToolTipRole)
              .toString()
              .contains(QStringLiteral("clipped to '%1'")
                            .arg(QString::fromStdString(document.layer(base).name()))));
    panel.list()->viewport()->repaint();
    CHECK(panel.list()->viewport()->grab(stretch_rect).toImage() != unclipped_row);
    // The picture changes: the stretch acts on the base alone, which mixes in at its opacity.
    CHECK_FALSE(starbench::test::identical(*session.image(), before));
    Document by_hand = document;
    by_hand.set_layer_clipped(stretch, false);
    CHECK_FALSE(starbench::test::identical(*by_hand.render(), *session.image()));

    // A hidden base dims its clipped layers and gives the image below it.
    run(session, [&](QObject* owner) { return session.set_layer_visible(owner, base, false); });
    CHECK_FALSE(panel.model().index(0).data(LayersModel::shown_role).toBool());
    CHECK(panel.model()
              .index(0)
              .data(LayersModel::details_role)
              .toString()
              .contains(QStringLiteral("its base is hidden")));
    Document below = document;
    below.remove_layer(stretch);
    below.remove_layer(base);
    CHECK(starbench::test::identical(*session.image(), *below.render()));
    run(session, [&](QObject* owner) { return session.set_layer_visible(owner, base, true); });
    CHECK(panel.model().index(0).data(LayersModel::shown_role).toBool());

    // Alt+click on the line between the two rows releases the upper layer, and clips it again.
    QWidget* viewport = panel.list()->viewport();
    const QPoint line(stretch_rect.center().x(), stretch_rect.bottom() + 1);
    CHECK(panel.clip_line_at(line) == 0);
    CHECK(panel.clip_line_at(stretch_rect.center()) == -1);
    const auto steps = document.history().size();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::AltModifier, line);
    REQUIRE(wait_until([&] { return !session.busy() && document.history().size() == steps + 1; }));
    CHECK_FALSE(document.layer(stretch).clipped());
    CHECK(document.history().back().kind == starbench::StepKind::release_layer);
    CHECK(document.history().back().description.starts_with("Release the layer '"));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::AltModifier, line);
    REQUIRE(wait_until([&] { return !session.busy() && document.history().size() == steps + 2; }));
    CHECK(document.layer(stretch).clipped());
    // Alt+click on the line above the bottom row: the bottom layer has nothing below it.
    const QRect bottom_rect = panel.list()->visualRect(panel.model().index(2));
    CHECK(panel.clip_line_at(QPoint(bottom_rect.center().x(), bottom_rect.bottom() + 1)) == -1);
    CHECK(panel.model().layer_at(2) == image);

    // Undo and redo take the steps back, and the panel follows.
    undo(session);
    CHECK_FALSE(document.layer(stretch).clipped());
    CHECK_FALSE(panel.model().index(0).data(LayersModel::clipped_role).toBool());
    redo(session);
    CHECK(panel.model().index(0).data(LayersModel::clipped_role).toBool());

    // A group cannot be clipped.
    fixture.trigger("new_group");
    CHECK_FALSE(clip->isEnabled());
    CHECK(clip->toolTip().contains(QStringLiteral("cannot be clipped")));
}

TEST_CASE("layers: the window of a clipped adjustment layer previews what the image becomes",
          "[app][layers][clip]") {
    WindowFixture fixture("clip_window");
    ImageSession& session = fixture.session();
    const Document& document = session.document();
    fixture.trigger("new_pixel_layer");
    const LayerId base = document.active_layer();
    run(session, [&](QObject* owner) { return session.set_layer_opacity(owner, base, 0.5); });
    const auto windows_before = fixture.window.process_windows().size();
    QAction* entry = fixture.actions().adjustment_menu()->findChild<QAction*>(
        QStringLiteral("adjustment_midtone_stretch"));
    REQUIRE(entry != nullptr);
    entry->trigger();
    REQUIRE(wait_until([&] {
        return !session.busy() && fixture.window.process_windows().size() == windows_before + 1;
    }));
    const LayerId layer = document.active_layer();
    CHECK_FALSE(document.layer(layer).clipped());
    fixture.trigger("clip_layer");
    REQUIRE(document.clip_base(layer) == base);
    ProcessWindow* window = fixture.window.process_windows().back();
    REQUIRE(window->adjustment_layer() == layer);

    window->set_settle_delay(60'000);
    window->form().set_parameters(midtone(0.15));
    REQUIRE(wait_until([&] {
        const ImageSession::Shown shown = session.shown();
        return shown.preview && shown.preview_result && !shown.quick &&
               session.preview_owner() == window;
    }));
    const Image previewed = *session.shown().image;
    window->settle();
    REQUIRE(wait_until([&] { return !session.busy() && !window->change_pending(); }));
    CHECK(*document.layer(layer).parameters() == midtone(0.15));
    // The preview went through the unit: it is the picture the stored settings give.
    CHECK(starbench::test::identical(previewed, *session.image()));
    Document unclipped = document;
    unclipped.set_layer_clipped(layer, false);
    CHECK_FALSE(starbench::test::identical(previewed, *unclipped.render()));
}

TEST_CASE("layers: the MCP tools list, clip and release layers", "[app][layers][mcp][clip]") {
    WindowFixture fixture("mcp_clip");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const int id = workspace.images().front().id;
    const auto call = [&](const QString& name, QJsonObject arguments) {
        arguments.insert(QStringLiteral("image"), id);
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(name, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto success = [&](const QString& name, const QJsonObject& arguments) {
        const McpToolResult result = call(name, arguments);
        INFO(name.toStdString() << ": "
                                << result.content.last()
                                       .toObject()
                                       .value(QStringLiteral("text"))
                                       .toString()
                                       .toStdString());
        REQUIRE_FALSE(result.error);
        return result.structured.toObject();
    };
    const Document& document = fixture.session().document();
    const auto image = static_cast<qint64>(document.active_layer());

    // The descriptions say what clipping does.
    QString list_text;
    QString change_text;
    QString adjustment_text;
    for (const QJsonValue& definition : tools.definitions()) {
        const QJsonObject object = definition.toObject();
        const QString name = object.value(QStringLiteral("name")).toString();
        const QString text = object.value(QStringLiteral("description")).toString();
        if (name == QStringLiteral("list_layers")) {
            list_text = text;
        } else if (name == QStringLiteral("change_layer")) {
            change_text = text;
        } else if (name == QStringLiteral("add_adjustment_layer")) {
            adjustment_text = text;
            CHECK(object.value(QStringLiteral("inputSchema"))
                      .toObject()
                      .value(QStringLiteral("properties"))
                      .toObject()
                      .contains(QStringLiteral("clipped")));
        }
    }
    CHECK(list_text.contains(QStringLiteral("shows only where the base shows")));
    CHECK(change_text.contains(QStringLiteral("clip (clips a pixel or adjustment layer")));
    CHECK(adjustment_text.contains(QStringLiteral("clipped true")));

    // An adjustment layer clipped to the active layer, the image's only layer.
    const qint64 base = image;
    QJsonObject added = success(QStringLiteral("add_adjustment_layer"),
                                {{QStringLiteral("process"), QStringLiteral("midtone_stretch")},
                                 {QStringLiteral("clipped"), true}});
    const qint64 stretch = added.value(QStringLiteral("layer")).toInteger();
    CHECK(document.layer(static_cast<LayerId>(stretch)).clipped());
    QJsonArray listed = added.value(QStringLiteral("layers")).toArray();
    REQUIRE(listed.size() == 2);
    CHECK(listed[0].toObject().value(QStringLiteral("clipped")) == true);
    CHECK(listed[0].toObject().value(QStringLiteral("base")).toInteger() == base);
    CHECK(listed[1].toObject().value(QStringLiteral("clipped")) == false);
    CHECK_FALSE(listed[1].toObject().contains(QStringLiteral("base")));

    // release and clip are steps with names in the history.
    const auto change = [&](const char* action, qint64 layer) {
        return success(QStringLiteral("change_layer"),
                       {{QStringLiteral("layer"), layer},
                        {QStringLiteral("action"), QString::fromLatin1(action)}});
    };
    listed = change("release", stretch).value(QStringLiteral("layers")).toArray();
    CHECK(listed[0].toObject().value(QStringLiteral("clipped")) == false);
    const auto last_kind = [&] {
        return success(QStringLiteral("history"), {})
            .value(QStringLiteral("steps"))
            .toArray()
            .last()
            .toObject()
            .value(QStringLiteral("kind"))
            .toString();
    };
    CHECK(last_kind() == QStringLiteral("release_layer"));
    change("clip", stretch);
    CHECK(document.layer(static_cast<LayerId>(stretch)).clipped());
    CHECK(last_kind() == QStringLiteral("clip_layer"));
    // Clipping a clipped layer or the bottom layer is refused with the reason.
    CHECK(call(QStringLiteral("change_layer"), {{QStringLiteral("layer"), stretch},
                                                {QStringLiteral("action"), QStringLiteral("clip")}})
              .error);
    const McpToolResult refused_bottom =
        call(QStringLiteral("change_layer"), {{QStringLiteral("layer"), image},
                                              {QStringLiteral("action"), QStringLiteral("clip")}});
    CHECK(refused_bottom.error);
    CHECK(refused_bottom.content.last()
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .contains(QStringLiteral("bottom layer")));
    success(QStringLiteral("undo"), {});
    CHECK_FALSE(document.layer(static_cast<LayerId>(stretch)).clipped());
}

// Qt builds the functions that stream a signal's argument types; a layer's id is one of them.
TEST_CASE("layers: a layer's id is streamed as its 64-bit number", "[app][layers]") {
    const auto id = static_cast<LayerId>(0x0123'4567'89ab'cdefULL);
    const QMetaType type = QMetaType::fromType<LayerId>();
    REQUIRE(type.hasRegisteredDataStreamOperators());

    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    REQUIRE(type.save(out, &id));
    CHECK(bytes.size() == 8);

    QDataStream in(bytes);
    auto read = static_cast<LayerId>(0);
    REQUIRE(type.load(in, &read));
    CHECK(read == id);
}

TEST_CASE("layers: the facts at the right of the rows, the kind of a layer and the header",
          "[app][layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    LayersPanel panel;
    panel.resize(240, 420);
    panel.show();
    REQUIRE(QTest::qWaitForWindowExposed(&panel));
    panel.set_session(session.get());
    const LayersModel& model = panel.model();
    const auto facts = [&](int row) {
        return model.index(row).data(LayersModel::facts_role).toString();
    };
    const auto kind = [&](int row) {
        return model.index(row).data(LayersModel::kind_role).toString();
    };

    // A plain pixel layer: nothing at the right, no second line.
    CHECK(facts(0).isEmpty());
    CHECK(kind(0).isEmpty());
    // The header: one layer of 64 × 48 × 3 samples of four bytes.
    CHECK(starbench::app::layers_memory(session->document()) == std::size_t{64 * 48 * 3 * 4});
    CHECK(panel.title_label()->text() == QStringLiteral("1 · 37 kB"));
    CHECK(panel.title_label()->alignment().testFlag(Qt::AlignRight));
    CHECK(panel.title_label()->toolTip().contains(
        QStringLiteral("1 layer, whose pixels and mask take 37 kB.")));

    // The opacity when it is not 100 %, the blend mode when it is not Normal, both when both.
    const LayerId image = session->document().active_layer();
    run(*session, [&](QObject* owner) { return session->set_layer_opacity(owner, image, 0.8); });
    CHECK(facts(0) == QStringLiteral("80 %"));
    run(*session, [&](QObject* owner) {
        return session->set_layer_blend_mode(owner, image, starbench::BlendMode::screen);
    });
    CHECK(facts(0) == QStringLiteral("Screen · 80 %"));
    run(*session, [&](QObject* owner) { return session->set_layer_opacity(owner, image, 1.0); });
    CHECK(facts(0) == QStringLiteral("Screen"));
    // The tooltip says everything, as before.
    CHECK(model.index(0).data(LayersModel::details_role).toString() ==
          QStringLiteral("Pixel layer · 100 % · Screen"));

    // A copy of the composite is a second image: the header counts it too.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    CHECK(panel.title_label()->text() ==
          QStringLiteral("2 · ") + starbench::app::memory_text(std::size_t{2 * 64 * 48 * 3 * 4}));
    CHECK(panel.title_label()->toolTip().contains(QStringLiteral("2 layers, whose pixels")));

    // An adjustment layer says what it is on its second line, with its mask, and the process
    // once its name no longer says it.
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, midtone_stretch(), midtone(0.3));
    });
    const LayerId adjustment = session->document().active_layer();
    CHECK(kind(0) == QStringLiteral("Adjustment layer"));
    CHECK(facts(0).isEmpty());
    run(*session,
        [&](QObject* owner) { return session->add_layer_mask(owner, adjustment, false); });
    CHECK(kind(0) == QStringLiteral("Adjustment layer, mask"));
    run(*session, [&](QObject* owner) {
        return session->rename_layer(owner, adjustment, QStringLiteral("Lift"));
    });
    CHECK(kind(0) == QStringLiteral("Adjustment layer: Histogram Stretch, mask"));
    // The mask takes memory too: one white mask of 64 × 48.
    CHECK(starbench::app::layers_memory(session->document()) ==
          std::size_t{2 * 64 * 48 * 3 * 4 + 64 * 48 * 4});
    CHECK(kind(1).isEmpty());

    // A group says how many layers it holds.
    run(*session,
        [&](QObject* owner) { return session->group_layer(owner, adjustment, QString()); });
    CHECK(kind(0) == QStringLiteral("Group of 1 layer"));

    // The numbers as the header writes them.
    CHECK(starbench::app::memory_text(36'864) == QStringLiteral("37 kB"));
    CHECK(starbench::app::memory_text(420'000'000) == QStringLiteral("420 MB"));
    CHECK(starbench::app::memory_text(1'250'000'000) == QStringLiteral("1.25 GB"));
}

namespace {

/// Where a widget lies in another that holds it.
QRect in_widget(const QWidget& widget, const QWidget& outer) {
    return {widget.mapTo(&outer, QPoint(0, 0)), widget.size()};
}

/// Checks the layers and the history panel of the window as they are: the blend mode and the
/// opacity in one row above the list, every control and button whole and inside the panel, the
/// buttons in their order with the removal at the right end, and room in the history's rows for
/// the number, the step and the time.
void check_right_side(MainWindow& window) {
    LayersPanel& layers = window.layers_panel();
    const QRect properties = in_widget(*layers.properties(), layers);
    const QRect list = in_widget(*layers.list(), layers);
    CAPTURE(layers.width());
    const QRect tint = in_widget(*layers.tint_slider(), layers);
    CHECK(properties.bottom() < tint.top());
    CHECK(tint.bottom() < list.top());
    CHECK(tint.width() >= layers.tint_slider()->minimumSizeHint().width());
    CHECK(list.height() >= 3 * layers.list()->sizeHintForRow(0));
    const QRect blend = in_widget(*layers.blend_box(), layers);
    const auto* label = layers.findChild<QLabel*>(QStringLiteral("layers_opacity_label"));
    REQUIRE(label != nullptr);
    const QRect words = in_widget(*label, layers);
    const QRect opacity = in_widget(*layers.opacity_box(), layers);
    // One line: the blend mode at the left, the opacity with its number field at the right.
    CHECK(std::abs(blend.center().y() - opacity.center().y()) <= 2);
    CHECK(std::abs(words.center().y() - opacity.center().y()) <= 2);
    CHECK(blend.left() >= 0);
    CHECK(blend.right() < words.left());
    CHECK(words.right() < opacity.left());
    CHECK(opacity.right() < layers.width());
    // Whole: each at least as wide as it needs.
    CHECK(blend.width() >= layers.blend_box()->minimumSizeHint().width());
    CHECK(words.width() >= label->sizeHint().width());
    CHECK(opacity.width() >= layers.opacity_box()->minimumSizeHint().width());
    // The panel's layout fits its stated minimum width.
    CHECK(layers.minimumSizeHint().width() <= layers.minimumWidth());

    // The buttons below the list, in their order, inside the panel and apart.
    QRect previous;
    for (const char* name : {"layers_new", "layers_adjustment", "layers_mask", "layers_group",
                             "layers_up", "layers_down", "layers_remove"}) {
        CAPTURE(name);
        const auto* button = layers.findChild<QToolButton*>(QString::fromLatin1(name));
        REQUIRE(button != nullptr);
        CHECK(button->isVisible());
        const QRect rect = in_widget(*button, layers);
        CHECK(rect.top() > list.bottom());
        CHECK(rect.left() >= 0);
        CHECK(rect.right() < layers.width());
        if (!previous.isNull()) {
            CHECK(rect.left() > previous.right());
        }
        previous = rect;
    }
    CHECK(previous.right() >= layers.width() - 8);

    // The history: the number, the mark of where the state is kept, room for a step's name and
    // the time, in a row of the list (the measures of history_panel.cpp).
    const auto& history = window.history_panel();
    const QWidget& viewport = *history.list()->viewport();
    const QFontMetrics metrics(history.list()->font());
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed.setPointSizeF(history.list()->font().pointSizeF());
    const int needed = 3 + 4 + metrics.horizontalAdvance(QStringLiteral("00")) + 6 + 16 + 5 +
                       metrics.horizontalAdvance(QStringLiteral("Histogram")) + 8 +
                       QFontMetrics(fixed).horizontalAdvance(QStringLiteral("00:00:00")) + 6;
    CAPTURE(viewport.width(), needed);
    CHECK(viewport.width() >= needed);
    CHECK(history.minimumSizeHint().width() <= history.minimumWidth());
}

} // namespace

TEST_CASE("layers: the right side at 1366 × 768 and at its narrowest, with nothing cut",
          "[app][layers]") {
    WindowFixture fixture("right_side");
    ImageSession& session = fixture.session();
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, midtone_stretch(), midtone(0.3));
    });
    QApplication::processEvents();
    LayersPanel& layers = fixture.panel();
    const auto& history = fixture.window.history_panel();
    // The layers above the history, in one column at the right.
    const QRect layers_rect = in_widget(layers, fixture.window);
    const QRect history_rect = in_widget(history, fixture.window);

    CHECK(layers_rect.bottom() < history_rect.top());
    CHECK(layers_rect.left() == history_rect.left());
    CHECK(layers.width() >= 230);
    check_right_side(fixture.window);

    // As narrow as the column goes.
    auto* dock = fixture.window.arrangement().dock(QStringLiteral("layers_dock"));
    REQUIRE(dock != nullptr);
    fixture.window.resizeDocks({static_cast<QDockWidget*>(dock)}, {1}, Qt::Horizontal);
    QApplication::processEvents();
    CHECK(layers.width() == layers.minimumWidth());
    CHECK(history.width() == layers.width());
    check_right_side(fixture.window);
}
