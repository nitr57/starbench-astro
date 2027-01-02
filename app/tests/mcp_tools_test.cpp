// SPDX-License-Identifier: GPL-3.0-or-later

// The tools of the MCP server against a real main window on the offscreen platform, without
// sockets: opening, looking, measuring, every process, undo and redo, saving and closing, and
// the refusals that keep the user in charge.

#include "app_test_support.h"
#include "background.h"
#include "catalogue_settings.h"
#include "colour_profile_support.h"
#include "compute_devices.h"
#include "gpu/gpu_common.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_schema.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "mosaic_test_support.h"
#include "preprocessing/preprocessing_journal_detail.h"
#include "preprocessing_test_frames.h"
#include "preprocessing_test_sky.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "source_texts.h"
#include "star_image_support.h"
#include "survey_test_support.h"
#include "test_support.h"

#include <starbench/annotation.h>
#include <starbench/channels.h>
#include <starbench/document.h>
#include <starbench/dual_band.h>
#include <starbench/external_tools.h>
#include <starbench/frame_commands.h>
#include <starbench/gpu.h>
#include <starbench/illumination.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>
#include <starbench/project_file.h>
#include <starbench/sky_mosaic.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_field.h>
#include <starbench/statistics.h>
#include <starbench/stretch_curve.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSignalSpy>
#include <QThread>
#include <QThreadPool>
#include <QTranslator>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::app::ImageSession;
using starbench::app::MainWindow;
using starbench::app::MainWindowWorkspace;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::to_qstring;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// A main window with the tools over it, as the program has them.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_mcp_tools_") + name)),
          settings(QStringLiteral("mcp-tools-") + QString::fromLatin1(name)) {
        window.resize(1366, 768);
        window.show();
    }

    /// Writes an image file into the test's directory.
    QString write(const Image& image, const char* file_name) {
        const auto path = directory / file_name;
        starbench::save_image(image, path);
        return text_of(path);
    }

    /// Calls a tool and waits for its result.
    McpToolResult call(const QString& tool, const QJsonObject& arguments = {}) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(tool, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    }

    /// Calls a tool that must succeed, and returns its structured content.
    QJsonObject success(const QString& tool, const QJsonObject& arguments = {}) {
        const McpToolResult result = call(tool, arguments);
        INFO(tool.toStdString() << ": " << text(result).toStdString());
        REQUIRE_FALSE(result.error);
        return result.structured.toObject();
    }

    /// Calls a tool that must fail, and returns its text.
    QString failure(const QString& tool, const QJsonObject& arguments = {}) {
        const McpToolResult result = call(tool, arguments);
        INFO(tool.toStdString() << ": " << text(result).toStdString());
        REQUIRE(result.error);
        return text(result);
    }

    /// Opens a file through the tool; returns the image's id.
    int open(const QString& path) {
        return success(QStringLiteral("open_image"), {{QStringLiteral("path"), path}})
            .value(QStringLiteral("id"))
            .toInt();
    }

    ImageSession& session(int id) {
        for (const auto& image : workspace.images()) {
            if (image.id == id) {
                return *image.session;
            }
        }
        FAIL("no image " << id);
        throw std::logic_error("unreachable");
    }

    /// The sentence of a result, without the JSON text that follows it.
    static QString summary(const McpToolResult& result) {
        return text(result).section(QLatin1Char('\n'), 0, 0);
    }

    static QString text(const McpToolResult& result) {
        return result.content.isEmpty()
                   ? QString()
                   : result.content.last().toObject().value(QStringLiteral("text")).toString();
    }

    /// Whether the console has an entry that contains the text.
    bool logged(const QString& part) const {
        const auto& entries = window.log().entries();
        return std::any_of(entries.begin(), entries.end(),
                           [&](const auto& entry) { return entry.text.contains(part); });
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    MainWindowWorkspace workspace{window, pool};
    McpTools tools{workspace};
    McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"), QStringLiteral("2026-07-28")};
};

QJsonObject image_arguments(int id, QJsonObject more = {}) {
    more.insert(QStringLiteral("image"), id);
    return more;
}

QJsonObject apply_arguments(int id, const QString& process, QJsonObject parameters = {},
                            const QString& device = QStringLiteral("cpu")) {
    QJsonObject arguments{{QStringLiteral("image"), id}, {QStringLiteral("process"), process}};
    if (!parameters.isEmpty()) {
        arguments.insert(QStringLiteral("parameters"), parameters);
    }
    if (!device.isEmpty()) {
        arguments.insert(QStringLiteral("device"), device);
    }
    return arguments;
}

} // namespace

TEST_CASE("mcp tools: the table of docs/developer/mcp-server.md names every tool", "[app][mcp]") {
    Fixture fixture("documented");
    QFile file(QStringLiteral(STARBENCH_SOURCE_ROOT "/docs/developer/mcp-server.md"));
    REQUIRE(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    // The rows of the table that begins with "| Tool | What it does |": the names in backticks
    // in its first column.
    const auto header =
        std::find(lines.begin(), lines.end(), QStringLiteral("| Tool | What it does |"));
    REQUIRE(header != lines.end());
    QStringList documented;
    const QRegularExpression name(QStringLiteral("`([a-z_]+)`"));
    for (auto line = header + 2; line != lines.end() && line->startsWith(QLatin1Char('|'));
         ++line) {
        const QString first = line->section(QLatin1Char('|'), 1, 1);
        for (auto match = name.globalMatch(first); match.hasNext();) {
            documented << match.next().captured(1);
        }
    }
    QStringList tools;
    for (const QJsonValue& value : fixture.tools.definitions()) {
        tools << value.toObject().value(QStringLiteral("name")).toString();
    }
    documented.sort();
    tools.sort();
    CHECK(documented == tools);
}

TEST_CASE("mcp tools: definitions with JSON Schemas generated from the declarations",
          "[app][mcp]") {
    Fixture fixture("definitions");
    const QJsonArray definitions = fixture.tools.definitions();
    QStringList names;
    for (const QJsonValue& value : definitions) {
        const QJsonObject tool = value.toObject();
        names << tool.value(QStringLiteral("name")).toString();
        INFO(names.back().toStdString());
        CHECK_FALSE(tool.value(QStringLiteral("description")).toString().isEmpty());
        CHECK_FALSE(tool.value(QStringLiteral("title")).toString().isEmpty());
        const QJsonObject schema = tool.value(QStringLiteral("inputSchema")).toObject();
        CHECK(schema.value(QStringLiteral("type")) == QStringLiteral("object"));
        CHECK(schema.value(QStringLiteral("additionalProperties")) == false);
        for (const QJsonValue& required : schema.value(QStringLiteral("required")).toArray()) {
            CHECK(schema.value(QStringLiteral("properties"))
                      .toObject()
                      .contains(required.toString()));
        }
        CHECK(tool.value(QStringLiteral("annotations"))
                  .toObject()
                  .contains(QStringLiteral("readOnlyHint")));
    }
    CHECK(names == QStringList{QStringLiteral("list_images"),
                               QStringLiteral("open_image"),
                               QStringLiteral("save_image"),
                               QStringLiteral("close_image"),
                               QStringLiteral("cancel_step"),
                               QStringLiteral("step_result"),
                               QStringLiteral("rename_image"),
                               QStringLiteral("duplicate_image"),
                               QStringLiteral("image_statistics"),
                               QStringLiteral("image_header"),
                               QStringLiteral("edit_image_header"),
                               QStringLiteral("inspect_stars"),
                               QStringLiteral("inspect_illumination"),
                               QStringLiteral("list_processes"),
                               QStringLiteral("describe_process"),
                               QStringLiteral("apply_process"),
                               QStringLiteral("make_selection"),
                               QStringLiteral("selection_as_image"),
                               QStringLiteral("change_selection"),
                               QStringLiteral("select_shape"),
                               QStringLiteral("history"),
                               QStringLiteral("undo"),
                               QStringLiteral("redo"),
                               QStringLiteral("render_view"),
                               QStringLiteral("get_sample_values"),
                               QStringLiteral("line_profile"),
                               QStringLiteral("list_layers"),
                               QStringLiteral("add_adjustment_layer"),
                               QStringLiteral("add_group"),
                               QStringLiteral("add_layer_from_image"),
                               QStringLiteral("set_mask_from_image"),
                               QStringLiteral("change_layer"),
                               QStringLiteral("flatten_image"),
                               QStringLiteral("new_image_from_layer"),
                               QStringLiteral("combine_channels"),
                               QStringLiteral("join_fields"),
                               QStringLiteral("match_fields"),
                               QStringLiteral("paint_stroke"),
                               QStringLiteral("clone_stroke"),
                               QStringLiteral("paint_gradient"),
                               QStringLiteral("fill"),
                               QStringLiteral("select_similar"),
                               QStringLiteral("transform_layer"),
                               QStringLiteral("plate_solve"),
                               QStringLiteral("combine_frames"),
                               QStringLiteral("make_superbias"),
                               QStringLiteral("calibrate_frames"),
                               QStringLiteral("cosmetic_correct_frames"),
                               QStringLiteral("debayer_frames"),
                               QStringLiteral("register_frames"),
                               QStringLiteral("normalise_frames"),
                               QStringLiteral("integrate_frames"),
                               QStringLiteral("drizzle_frames"),
                               QStringLiteral("preprocessing_arrangement"),
                               QStringLiteral("preprocessing_check"),
                               QStringLiteral("preprocessing_run"),
                               QStringLiteral("run_result"),
                               QStringLiteral("cancel_run")});

    const auto check_limit = [&](const char* tool, const char* limit) {
        CAPTURE(tool, limit);
        const auto schema = definitions[names.indexOf(QString::fromLatin1(tool))]
                                .toObject()
                                .value(QStringLiteral("inputSchema"))
                                .toObject()
                                .value(QStringLiteral("properties"))
                                .toObject()
                                .value(QString::fromLatin1(limit))
                                .toObject();
        const auto alternatives = schema.value(QStringLiteral("anyOf")).toArray();
        REQUIRE(alternatives.size() == 2);
        CHECK(alternatives[0].toObject().value(QStringLiteral("const")) == 0);
        CHECK(alternatives[1].toObject().value(QStringLiteral("minimum")) == 1);
        return schema;
    };
    const auto cutoff = check_limit("integrate_frames", "winsorisation_cutoff");
    CHECK_FALSE(cutoff.contains(QStringLiteral("title")));
    CHECK(cutoff.value(QStringLiteral("description"))
              .toString()
              .contains(QStringLiteral("for winsorised_sigma_clipping")));
    check_limit("register_frames", "maximum_fwhm_ratio");
    check_limit("register_frames", "maximum_elongation");

    // The blend modes of add_layer_from_image and change_layer: every identifier, in the
    // engine's order.
    QJsonArray identifiers;
    for (const starbench::BlendMode mode : starbench::all_blend_modes()) {
        identifiers.append(QString::fromUtf8(starbench::blend_mode_identifier(mode)));
    }
    REQUIRE(identifiers.size() == 23);
    for (const char* name : {"add_layer_from_image", "change_layer"}) {
        CAPTURE(name);
        const QJsonObject blend_mode =
            definitions[static_cast<qsizetype>(names.indexOf(QString::fromLatin1(name)))]
                .toObject()
                .value(QStringLiteral("inputSchema"))
                .toObject()
                .value(QStringLiteral("properties"))
                .toObject()
                .value(QStringLiteral("blend_mode"))
                .toObject();
        CHECK(blend_mode.value(QStringLiteral("enum")).toArray() == identifiers);
    }

    // apply_process: one branch per process, with the parameters of its declaration.
    const QJsonObject apply =
        definitions[static_cast<qsizetype>(names.indexOf(QStringLiteral("apply_process")))]
            .toObject()
            .value(QStringLiteral("inputSchema"))
            .toObject();
    const QJsonArray branches = apply.value(QStringLiteral("allOf")).toArray();
    REQUIRE(branches.size() == static_cast<qsizetype>(starbench::all_processes().size()));
    for (std::size_t i = 0; i < starbench::all_processes().size(); ++i) {
        const starbench::ProcessDeclaration& declaration =
            starbench::all_processes()[i]->declaration();
        INFO(declaration.identifier);
        const QJsonObject branch = branches[static_cast<qsizetype>(i)].toObject();
        CHECK(branch.value(QStringLiteral("if"))
                  .toObject()
                  .value(QStringLiteral("properties"))
                  .toObject()
                  .value(QStringLiteral("process"))
                  .toObject()
                  .value(QStringLiteral("const")) == to_qstring(declaration.identifier));
        const QJsonObject parameters = branch.value(QStringLiteral("then"))
                                           .toObject()
                                           .value(QStringLiteral("properties"))
                                           .toObject()
                                           .value(QStringLiteral("parameters"))
                                           .toObject();
        CHECK(parameters == starbench::app::mcp_parameters_schema(declaration));
        CHECK(parameters.value(QStringLiteral("additionalProperties")) == false);
        const QJsonObject properties = parameters.value(QStringLiteral("properties")).toObject();
        REQUIRE(properties.size() == static_cast<qsizetype>(declaration.parameters.size()));
        for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
            const QJsonObject property =
                properties.value(to_qstring(parameter.identifier)).toObject();
            CHECK(property.value(QStringLiteral("default")) ==
                  starbench::app::mcp_parameter_value(parameter.default_value()));
            CHECK_FALSE(property.value(QStringLiteral("description")).toString().isEmpty());
            if (const auto* real = std::get_if<starbench::RealParameter>(&parameter.kind)) {
                CHECK(property.value(QStringLiteral("type")) == QStringLiteral("number"));
                CHECK(property.value(QStringLiteral("minimum")).toDouble() == real->minimum);
                CHECK(property.value(QStringLiteral("maximum")).toDouble() == real->maximum);
            } else if (const auto* integer =
                           std::get_if<starbench::IntegerParameter>(&parameter.kind)) {
                CHECK(property.value(QStringLiteral("type")) == QStringLiteral("integer"));
                CHECK(property.value(QStringLiteral("minimum")).toInteger() == integer->minimum);
                CHECK(property.value(QStringLiteral("maximum")).toInteger() == integer->maximum);
            } else if (const auto* choice =
                           std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
                CHECK(property.value(QStringLiteral("type")) == QStringLiteral("string"));
                CHECK(property.value(QStringLiteral("enum")).toArray().size() ==
                      static_cast<qsizetype>(starbench::choice_options(*choice).size()));
            } else if (std::holds_alternative<starbench::BooleanParameter>(parameter.kind)) {
                CHECK(property.value(QStringLiteral("type")) == QStringLiteral("boolean"));
            } else if (const auto* points =
                           std::get_if<starbench::PointListParameter>(&parameter.kind)) {
                // An array of [x, y] pairs within the ranges, or the engine's text form.
                const QJsonArray forms = property.value(QStringLiteral("anyOf")).toArray();
                REQUIRE(forms.size() == 2);
                const QJsonObject list = forms[0].toObject();
                CHECK(list.value(QStringLiteral("type")) == QStringLiteral("array"));
                CHECK(list.value(QStringLiteral("minItems")).toInteger() ==
                      static_cast<qint64>(points->minimum_count));
                CHECK(list.value(QStringLiteral("maxItems")).toInteger() ==
                      static_cast<qint64>(points->maximum_count));
                const QJsonObject pair = list.value(QStringLiteral("items")).toObject();
                CHECK(pair.value(QStringLiteral("minItems")) == 2);
                CHECK(pair.value(QStringLiteral("maxItems")) == 2);
                CHECK(pair.value(QStringLiteral("items")) == false);
                const QJsonArray xy = pair.value(QStringLiteral("prefixItems")).toArray();
                REQUIRE(xy.size() == 2);
                CHECK(xy[0].toObject().value(QStringLiteral("minimum")).toDouble() ==
                      points->x_minimum);
                CHECK(xy[0].toObject().value(QStringLiteral("maximum")).toDouble() ==
                      points->x_maximum);
                CHECK(xy[1].toObject().value(QStringLiteral("minimum")).toDouble() ==
                      points->y_minimum);
                CHECK(xy[1].toObject().value(QStringLiteral("maximum")).toDouble() ==
                      points->y_maximum);
                CHECK(forms[1].toObject().value(QStringLiteral("type")) ==
                      QStringLiteral("string"));
                CHECK(property.value(QStringLiteral("examples")).toArray().size() ==
                      static_cast<qsizetype>(points->examples.size()));
                CHECK(property.value(QStringLiteral("default")).isArray());
            } else if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
                CHECK(property.value(QStringLiteral("type")) == QStringLiteral("string"));
                CHECK(property.value(QStringLiteral("maxLength")).toInteger() ==
                      static_cast<qint64>(text->maximum_length));
                CHECK(property.value(QStringLiteral("examples")).toArray().size() ==
                      static_cast<qsizetype>(text->examples.size()));
            }
        }
    }

    // describe_process gives the limits, examples and reference of point lists and texts.
    const QJsonObject curves = fixture.success(
        QStringLiteral("describe_process"), {{QStringLiteral("process"), QStringLiteral("curves")},
                                             {QStringLiteral("detail"), QStringLiteral("full")}});
    QJsonObject points_entry;
    for (const QJsonValue& value : curves.value(QStringLiteral("parameters")).toArray()) {
        if (value.toObject().value(QStringLiteral("identifier")) == QStringLiteral("points")) {
            points_entry = value.toObject();
        }
    }
    const auto& curve_kind = std::get<starbench::PointListParameter>(
        starbench::app::test::process("curves").declaration().find_parameter("points")->kind);
    CHECK(points_entry.value(QStringLiteral("minimum_count")).toInteger() ==
          static_cast<qint64>(curve_kind.minimum_count));
    CHECK(points_entry.value(QStringLiteral("maximum_count")).toInteger() ==
          static_cast<qint64>(curve_kind.maximum_count));
    CHECK(points_entry.value(QStringLiteral("x_maximum")).toDouble() == curve_kind.x_maximum);
    CHECK(points_entry.value(QStringLiteral("decimals")).toInteger() == curve_kind.decimals);
    // Akima, the default; each target's list has its place in the order of application.
    CHECK(points_entry.value(QStringLiteral("curve")) == QStringLiteral("akima_cubic"));
    CHECK(points_entry.value(QStringLiteral("stage")).toInteger() == 1);
    for (const QJsonValue& value : curves.value(QStringLiteral("parameters")).toArray()) {
        const QJsonObject entry = value.toObject();
        if (entry.value(QStringLiteral("identifier")) == QStringLiteral("points_red")) {
            CHECK(entry.value(QStringLiteral("stage")).toInteger() == 0);
        }
        if (entry.value(QStringLiteral("identifier")) == QStringLiteral("interpolation")) {
            CHECK_FALSE(entry.contains(QStringLiteral("stage")));
            CHECK(entry.value(QStringLiteral("default")) == QStringLiteral("akima"));
        }
    }
    // Several curves in one call, without the shape: Akima, as a call without it takes.
    const auto from_json = starbench::app::mcp_parameters_from(
        starbench::app::test::process("curves"),
        QJsonObject{
            {QStringLiteral("points_lightness"),
             QJsonArray{QJsonArray{0.0, 0.0}, QJsonArray{0.5, 0.6}, QJsonArray{1.0, 1.0}}},
            {QStringLiteral("points_relative_chroma"), QStringLiteral("0,0; 0.2,0.3; 1,1")}});
    REQUIRE(std::holds_alternative<starbench::ParameterSet>(from_json));
    const auto& several = std::get<starbench::ParameterSet>(from_json);
    CHECK(several.choice("interpolation") == "akima");
    CHECK(several.points("points_lightness") ==
          starbench::PointList{{0.0, 0.0}, {0.5, 0.6}, {1.0, 1.0}});
    CHECK(several.points("points_relative_chroma") ==
          starbench::PointList{{0.0, 0.0}, {0.2, 0.3}, {1.0, 1.0}});
    // acts_on naming a target whose own list is given too is refused with the reason.
    const auto refused = starbench::app::mcp_parameters_from(
        starbench::app::test::process("curves"),
        QJsonObject{{QStringLiteral("points"), QStringLiteral("0,0; 0.5,0.6; 1,1")},
                    {QStringLiteral("acts_on"), QStringLiteral("hue")},
                    {QStringLiteral("points_hue"), QStringLiteral("0,0; 0.5,0.6; 1,1")}});
    REQUIRE(std::holds_alternative<QString>(refused));
    CHECK(std::get<QString>(refused).contains(QStringLiteral("points_hue")));
    // The choice parameter that chooses the curve, with the curve of each option.
    const QJsonObject curve_choice = points_entry.value(QStringLiteral("curve_choice")).toObject();
    CHECK(curve_choice.value(QStringLiteral("parameter")) == QStringLiteral("interpolation"));
    CHECK(curve_choice.value(QStringLiteral("curves")).toObject() ==
          QJsonObject{{QStringLiteral("monotone"), QStringLiteral("monotone_cubic")},
                      {QStringLiteral("akima"), QStringLiteral("akima_cubic")},
                      {QStringLiteral("spline"), QStringLiteral("natural_cubic")},
                      {QStringLiteral("linear"), QStringLiteral("straight")}});
    CHECK(points_entry.value(QStringLiteral("examples")).toArray().size() ==
          static_cast<qsizetype>(curve_kind.examples.size()));
    const QJsonObject pixel_math =
        fixture.success(QStringLiteral("describe_process"),
                        {{QStringLiteral("process"), QStringLiteral("pixel_math")},
                         {QStringLiteral("detail"), QStringLiteral("full")}});
    QJsonObject expression_entry;
    for (const QJsonValue& value : pixel_math.value(QStringLiteral("parameters")).toArray()) {
        if (value.toObject().value(QStringLiteral("identifier")) == QStringLiteral("expression")) {
            expression_entry = value.toObject();
        }
    }
    const auto& text_kind =
        std::get<starbench::TextParameter>(starbench::app::test::process("pixel_math")
                                               .declaration()
                                               .find_parameter("expression")
                                               ->kind);
    CHECK(expression_entry.value(QStringLiteral("maximum_length")).toInteger() ==
          static_cast<qint64>(text_kind.maximum_length));
    const QJsonArray reference = expression_entry.value(QStringLiteral("reference")).toArray();
    REQUIRE(reference.size() == static_cast<qsizetype>(text_kind.reference.size()));
    CHECK(reference[0].toObject().value(QStringLiteral("usage")) ==
          to_qstring(text_kind.reference[0].usage));
    CHECK(reference[0].toObject().value(QStringLiteral("group")) ==
          to_qstring(text_kind.reference[0].group));
    CHECK_FALSE(reference[0].toObject().value(QStringLiteral("help")).toString().isEmpty());

    // The group of every parameter, empty for none.
    const QJsonObject hyperbolic = fixture.success(
        QStringLiteral("describe_process"),
        {{QStringLiteral("process"), QStringLiteral("generalised_hyperbolic_stretch")},
         {QStringLiteral("detail"), QStringLiteral("full")}});
    for (const QJsonValue& value : hyperbolic.value(QStringLiteral("parameters")).toArray()) {
        const QJsonObject entry = value.toObject();
        const QString identifier = entry.value(QStringLiteral("identifier")).toString();
        CAPTURE(identifier);
        CHECK(entry.value(QStringLiteral("group")).toString() ==
              to_qstring(starbench::app::test::process("generalised_hyperbolic_stretch")
                             .declaration()
                             .find_parameter(identifier.toStdString())
                             ->group));
    }
    CHECK(points_entry.value(QStringLiteral("group")) == QString());

    // list_processes and describe_process tell the same.
    const QJsonArray processes = fixture.success(QStringLiteral("list_processes"))
                                     .value(QStringLiteral("processes"))
                                     .toArray();
    REQUIRE(processes.size() == static_cast<qsizetype>(starbench::all_processes().size()));
    for (const QJsonValue& entry : processes) {
        const QString identifier = entry.toObject().value(QStringLiteral("identifier")).toString();
        const QJsonObject description =
            fixture.success(QStringLiteral("describe_process"),
                            {{QStringLiteral("process"), identifier},
                             {QStringLiteral("detail"), QStringLiteral("full")}});
        CHECK(description.value(QStringLiteral("identifier")) == identifier);
        // Whether the process always acts on every layer, in the list and in both descriptions.
        const QJsonObject compact = fixture.success(QStringLiteral("describe_process"),
                                                    {{QStringLiteral("process"), identifier}});
        CHECK(compact.value(QStringLiteral("detail")) == QStringLiteral("compact"));
        const QJsonValue every_layer(identifier == QStringLiteral("convert_to_srgb"));
        for (const QJsonObject& told : {entry.toObject(), description, compact}) {
            CHECK(told.value(QStringLiteral("every_layer")) == every_layer);
        }
        CHECK(description.value(QStringLiteral("parameters_schema")).toObject() ==
              starbench::app::mcp_parameters_schema(
                  starbench::find_process(identifier.toStdString())->declaration()));
    }
    CHECK(fixture
              .failure(QStringLiteral("describe_process"),
                       {{QStringLiteral("process"), QStringLiteral("nope")}})
              .contains(QStringLiteral("list_processes")));
    CHECK(fixture.failure(QStringLiteral("list_processes"), {{QStringLiteral("x"), 1}})
              .contains(QStringLiteral("unknown argument")));
    CHECK(fixture.logged(QStringLiteral("Assistant tester lists the processes.")));

    // A tool the list does not have.
    const McpToolResult unknown = fixture.call(QStringLiteral("frobnicate"));
    CHECK(unknown.error);
}

TEST_CASE("mcp tools: the credits of a process and of the frame tools", "[app][mcp][credits]") {
    Fixture fixture("credits");
    // describe_process lists them with their parts and in one line; none for most.
    const QJsonArray credits =
        fixture
            .success(QStringLiteral("describe_process"),
                     {{QStringLiteral("process"), QStringLiteral("star_stretch")},
                      {QStringLiteral("detail"), QStringLiteral("full")}})
            .value(QStringLiteral("credits"))
            .toArray();
    REQUIRE(credits.size() == 2);
    CHECK(credits.at(1).toObject().value(QStringLiteral("part")) ==
          QStringLiteral("colour settings"));
    const QJsonObject credit = credits.at(0).toObject();
    CHECK(credit.value(QStringLiteral("kind")) == QStringLiteral("method"));
    CHECK(credit.value(QStringLiteral("work")) == QStringLiteral("Star Stretch"));
    CHECK(credit.value(QStringLiteral("program")) == QStringLiteral("Seti Astro Suite Pro"));
    CHECK(credit.value(QStringLiteral("author")) == QStringLiteral("Franklin Marek"));
    CHECK(credit.value(QStringLiteral("licence")) == QStringLiteral("GPL-3.0"));
    CHECK(credit.value(QStringLiteral("address")) ==
          QStringLiteral("https://github.com/setiastro/setiastrosuitepro"));
    CHECK(credit.value(QStringLiteral("part")) == QString());
    CHECK(credit.value(QStringLiteral("text")) ==
          QStringLiteral("Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek (GPL-3.0, "
                         "https://github.com/setiastro/setiastrosuitepro)"));
    CHECK(fixture
              .success(QStringLiteral("describe_process"),
                       {{QStringLiteral("process"), QStringLiteral("midtone_stretch")},
                        {QStringLiteral("detail"), QStringLiteral("full")}})
              .value(QStringLiteral("credits"))
              .toArray()
              .isEmpty());
    const QJsonArray lines =
        fixture
            .success(QStringLiteral("describe_process"),
                     {{QStringLiteral("process"), QStringLiteral("annotate")},
                      {QStringLiteral("detail"), QStringLiteral("full")}})
            .value(QStringLiteral("credits"))
            .toArray();
    REQUIRE(lines.size() == 2);
    CHECK(lines.at(0).toObject().value(QStringLiteral("licence")) ==
          QStringLiteral("BSD-3-Clause"));
    const QJsonObject charts = lines.at(1).toObject();
    CHECK(charts.value(QStringLiteral("licence")) == QStringLiteral("CC-BY-4.0"));
    CHECK(charts.value(QStringLiteral("author")).toString().contains(
        QStringLiteral("IAU and Sky & Telescope")));
    // The frame tools say theirs at the end of their descriptions.
    for (const QJsonValue& value : fixture.tools.definitions()) {
        const QJsonObject tool = value.toObject();
        const QString name = tool.value(QStringLiteral("name")).toString();
        const QString description = tool.value(QStringLiteral("description")).toString();
        if (name == QStringLiteral("debayer_frames")) {
            CHECK(description.endsWith(QStringLiteral(
                "Code: VNG of librtprocess, Ingo Weyrich, after dcraw by Dave Coffin "
                "(GPL-3.0-or-later, https://github.com/CarVac/librtprocess).")));
        } else if (name == QStringLiteral("cosmetic_correct_frames") ||
                   name == QStringLiteral("calibrate_frames")) {
            CHECK(description.endsWith(
                QStringLiteral("(GPL-3.0, https://github.com/setiastro/setiastrosuitepro).")));
        }
    }
}

TEST_CASE("mcp tools: open, list, measure, read samples and close", "[app][mcp]") {
    Fixture fixture("open");
    const Image image = starbench::app::test::linear_image(90, 60, 3);
    const QString path = fixture.write(image, "input.fits");

    CHECK(fixture.success(QStringLiteral("list_images"))
              .value(QStringLiteral("images"))
              .toArray()
              .isEmpty());

    // Paths must be absolute and name a readable file.
    CHECK(fixture
              .failure(QStringLiteral("open_image"),
                       {{QStringLiteral("path"), QStringLiteral("input.fits")}})
              .contains(QStringLiteral("absolute")));
    CHECK(fixture
              .failure(QStringLiteral("open_image"),
                       {{QStringLiteral("path"), text_of(fixture.directory / "missing.fits")}})
              .contains(QStringLiteral("no file")));
    CHECK(fixture
              .failure(QStringLiteral("open_image"),
                       {{QStringLiteral("path"), text_of(fixture.directory)}})
              .contains(QStringLiteral("not a file")));
    CHECK(fixture.failure(QStringLiteral("open_image"), {}).contains(QStringLiteral("missing")));
    CHECK(fixture.failure(QStringLiteral("open_image"), {{QStringLiteral("path"), 3}})
              .contains(QStringLiteral("string")));
    {
        // A file that is not an image: the program's own message.
        const auto junk = fixture.directory / "junk.fits";
        std::FILE* file = std::fopen(junk.string().c_str(), "wb");
        REQUIRE(file != nullptr);
        std::fputs("not a FITS file", file);
        std::fclose(file);
        CHECK(
            fixture.failure(QStringLiteral("open_image"), {{QStringLiteral("path"), text_of(junk)}})
                .startsWith(QStringLiteral("The file could not be opened: ")));
    }
    CHECK(fixture.window.image_windows().empty());

    const QJsonObject opened =
        fixture.success(QStringLiteral("open_image"), {{QStringLiteral("path"), path}});
    CHECK(opened.value(QStringLiteral("id")) == 1);
    CHECK(opened.value(QStringLiteral("name")) == QStringLiteral("input"));
    CHECK(opened.value(QStringLiteral("width")) == 90);
    CHECK(opened.value(QStringLiteral("height")) == 60);
    CHECK(opened.value(QStringLiteral("channels")) == 3);
    CHECK(opened.value(QStringLiteral("modified")) == false);
    CHECK(opened.value(QStringLiteral("busy")) == false);
    CHECK(opened.value(QStringLiteral("active")) == true);
    CHECK(opened.value(QStringLiteral("opened_images")).toArray() ==
          QJsonArray{QJsonObject{{QStringLiteral("id"), 1},
                                 {QStringLiteral("name"), QStringLiteral("input")}}});
    CHECK(fixture.window.image_windows().size() == 1);
    CHECK(fixture.logged(QStringLiteral("Assistant tester opens ")));

    // An image the user opens gets an id too.
    fixture.window.open_files(
        {fixture.write(starbench::app::test::linear_image(40, 30, 1), "mono.fits")});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    const QJsonArray images =
        fixture.success(QStringLiteral("list_images")).value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 2);
    CHECK(images[1].toObject().value(QStringLiteral("id")) == 2);
    CHECK(images[1].toObject().value(QStringLiteral("channels")) == 1);
    CHECK(images[1].toObject().value(QStringLiteral("active")) == true);
    CHECK(images[0].toObject().value(QStringLiteral("active")) == false);

    // Statistics: exact, those of the engine.
    const QJsonObject statistics =
        fixture.success(QStringLiteral("image_statistics"), image_arguments(1));
    CHECK(statistics.value(QStringLiteral("exact")) == true);
    const QJsonArray channels = statistics.value(QStringLiteral("channels")).toArray();
    const auto expected = starbench::image_statistics(image);
    REQUIRE(channels.size() == 3);
    for (qsizetype c = 0; c < 3; ++c) {
        const QJsonObject channel = channels[c].toObject();
        const auto& reference = expected[static_cast<std::size_t>(c)];
        CHECK(channel.value(QStringLiteral("mean")).toDouble() == reference.mean);
        CHECK(channel.value(QStringLiteral("median")).toDouble() == reference.median);
        CHECK(channel.value(QStringLiteral("minimum")).toDouble() == reference.minimum);
        CHECK(channel.value(QStringLiteral("maximum")).toDouble() == reference.maximum);
        CHECK(channel.value(QStringLiteral("mad")).toDouble() == reference.mad);
        CHECK(channel.value(QStringLiteral("finite_count")).toInteger() == 90 * 60);
    }
    CHECK(fixture.logged(QStringLiteral("Assistant tester reads the statistics of input.")));
    // By its name, the file's name without the extension, or by the file's name, which no
    // image has as its name.
    CHECK(fixture
              .success(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("INPUT")}})
              .value(QStringLiteral("channels"))
              .toArray() == channels);
    CHECK(fixture
              .success(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("input.fits")}})
              .value(QStringLiteral("channels"))
              .toArray() == channels);

    // Sample values, exactly as stored.
    const QJsonObject samples = fixture.success(
        QStringLiteral("get_sample_values"), image_arguments(1, {{QStringLiteral("x"), 5},
                                                                 {QStringLiteral("y"), 7},
                                                                 {QStringLiteral("width"), 2},
                                                                 {QStringLiteral("height"), 3}}));
    const QJsonArray values = samples.value(QStringLiteral("values")).toArray();
    REQUIRE(values.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 2; ++column) {
                CHECK(values[static_cast<qsizetype>(c)]
                          .toArray()[static_cast<qsizetype>(row)]
                          .toArray()[static_cast<qsizetype>(column)]
                          .toDouble() == static_cast<double>(image.at(5 + column, 7 + row, c)));
            }
        }
    }
    CHECK(fixture
              .success(QStringLiteral("get_sample_values"),
                       image_arguments(1, {{QStringLiteral("x"), 89}, {QStringLiteral("y"), 59}}))
              .value(QStringLiteral("values"))
              .toArray()
              .size() == 3);
    CHECK(fixture
              .failure(QStringLiteral("get_sample_values"),
                       image_arguments(1, {{QStringLiteral("x"), 89},
                                           {QStringLiteral("y"), 0},
                                           {QStringLiteral("width"), 2}}))
              .contains(QStringLiteral("beyond")));
    CHECK(fixture
              .failure(QStringLiteral("get_sample_values"),
                       image_arguments(1, {{QStringLiteral("x"), 0},
                                           {QStringLiteral("y"), 0},
                                           {QStringLiteral("width"), 17}}))
              .contains(QStringLiteral("from 1 to 16")));
    CHECK(fixture
              .failure(QStringLiteral("get_sample_values"),
                       image_arguments(1, {{QStringLiteral("x"), 1.5}, {QStringLiteral("y"), 0}}))
              .contains(QStringLiteral("integer")));
    CHECK(fixture
              .failure(QStringLiteral("get_sample_values"),
                       image_arguments(1, {{QStringLiteral("x"), -1}, {QStringLiteral("y"), 0}}))
              .contains(QStringLiteral("from 0")));

    // Images that do not exist.
    CHECK(fixture.failure(QStringLiteral("image_statistics"), image_arguments(9))
              .contains(QStringLiteral("the open images are 1 (input), 2 (mono)")));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("1")}})
              .contains(QStringLiteral("There is no image named \"1\"")));
    CHECK(fixture.failure(QStringLiteral("image_statistics"), {{QStringLiteral("image"), 1.5}})
              .contains(QStringLiteral("integer")));
    CHECK(fixture.failure(QStringLiteral("image_statistics"), {})
              .contains(QStringLiteral("missing")));
    CHECK(fixture.logged(QStringLiteral("which was refused")));

    // Closing; ids are never given again.
    const QJsonObject closed = fixture.success(QStringLiteral("close_image"), image_arguments(1));
    CHECK(closed.value(QStringLiteral("closed")) == true);
    CHECK(fixture.window.image_windows().size() == 1);
    CHECK(fixture.open(path) == 3);
    CHECK(fixture.failure(QStringLiteral("image_statistics"), image_arguments(1))
              .contains(QStringLiteral("the open images are 2 (mono), 3 (input)")));
}

TEST_CASE("mcp tools: a colour profile other than sRGB is said in the answer, not asked in a box",
          "[app][mcp][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("colour_profile");
    const auto write = [&](float base, const starbench::test::ProfileParts* profile,
                           const char* name) {
        Image image = starbench::app::test::linear_image(40, 30, 3);
        for (float& sample : image.samples()) {
            sample = base + 0.5F * sample;
        }
        if (profile != nullptr) {
            image.metadata().icc_profile = starbench::test::profile_bytes(*profile);
        }
        return fixture.write(image, name);
    };
    const auto opened = [&](const QString& path) {
        const McpToolResult result =
            fixture.call(QStringLiteral("open_image"), {{QStringLiteral("path"), path}});
        REQUIRE_FALSE(result.error);
        CHECK(fixture.window.findChild<QMessageBox*>(QStringLiteral("convert_colour_profile")) ==
              nullptr);
        const QJsonObject data = result.structured.toObject();
        const QString note = data.value(QStringLiteral("colour_profile")).toString();
        CHECK(Fixture::summary(result).contains(note));
        return std::pair(data.value(QStringLiteral("id")).toInt(), note);
    };
    const starbench::test::ProfileParts p3 = starbench::test::display_p3();
    CHECK(opened(write(0.35F, nullptr, "none.xisf")).second.isEmpty());
    const QString linear = opened(write(0.0F, &p3, "linear.xisf")).second;
    CHECK(linear.contains(QStringLiteral("linear")));
    CHECK_FALSE(linear.contains(QStringLiteral("convert_to_srgb")));
    starbench::test::ProfileParts tables = p3;
    tables.set("A2B0", starbench::test::identity_curve());
    CHECK(opened(write(0.35F, &tables, "tables.xisf"))
              .second.contains(QStringLiteral("converts with tables")));
    const auto [id, note] = opened(write(0.35F, &p3, "M31.xisf"));
    CHECK(note.contains(QStringLiteral("“Display P3”")));
    CHECK(note.contains(QStringLiteral("convert_to_srgb")));
    // The user finds it in the console.
    CHECK(fixture.logged(QStringLiteral("M31 has a colour profile other than sRGB")));

    // An export notes it, and the conversion ends that.
    const auto export_notes = [&, image = id](const char* name) {
        return fixture
            .success(QStringLiteral("save_image"),
                     {{QStringLiteral("image"), image},
                      {QStringLiteral("path"), text_of(fixture.directory / name)}})
            .value(QStringLiteral("notes"))
            .toArray();
    };
    const QJsonArray notes = export_notes("before.png");
    REQUIRE(notes.size() == 1);
    CHECK(notes.first().toString().contains(QStringLiteral("The exported file says sRGB")));

    // On every layer, whether all_layers is given or not and whatever is selected; not while the
    // mask of a layer is chosen.
    ImageSession& session = fixture.session(id);
    QObject owner;
    const auto run = [&](bool started) {
        REQUIRE(started);
        REQUIRE(wait_until([&] { return !session.busy(); }));
    };
    run(session.add_pixel_layer(&owner, true));
    const starbench::LayerId layer = session.document().active_layer();
    run(session.add_layer_mask(&owner, layer, false));
    run(session.select_shape(&owner, starbench::SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                             starbench::SelectionCombination::replace));
    const auto convert = [image = id](QJsonObject more) {
        more.insert(QStringLiteral("image"), image);
        more.insert(QStringLiteral("process"), QStringLiteral("convert_to_srgb"));
        return more;
    };
    REQUIRE(session.set_active_layer(nullptr, layer, true));
    CHECK(fixture.failure(QStringLiteral("apply_process"), convert({}))
              .contains(QStringLiteral("never on a mask")));
    REQUIRE(session.set_active_layer(nullptr, layer, false));
    const starbench::Document before = session.document();
    starbench::Document expected = before;
    const auto& process = starbench::app::test::process("convert_to_srgb");
    expected.apply(process, process.default_parameters());
    for (const bool given : {false, true}) {
        INFO(given);
        fixture.success(
            QStringLiteral("apply_process"),
            convert(given ? QJsonObject{{QStringLiteral("all_layers"), true}} : QJsonObject{}));
        for (const starbench::LayerId each : session.document().pixel_layers()) {
            CHECK(identical(*session.document().layer(each).pixels(),
                            *expected.layer(each).pixels()));
        }
        if (!given) {
            fixture.success(QStringLiteral("undo"), {{QStringLiteral("image"), id}});
        }
    }
    CHECK(export_notes("after.png").isEmpty());
}

TEST_CASE("mcp tools: open_image takes the image of a file of several", "[app][mcp][images]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("several");
    const auto file = fixture.directory / "unit.xisf";
    starbench::test::write_file(file, starbench::app::test::xisf_unit_of({"light", "", "dark"}));
    const QString path = text_of(file);

    // The first by default; the answer lists the file's images.
    const McpToolResult first =
        fixture.call(QStringLiteral("open_image"), {{QStringLiteral("path"), path}});
    REQUIRE_FALSE(first.error);
    CHECK(Fixture::summary(first).contains(QStringLiteral("one of the 3 images")));
    const QJsonObject listed = first.structured.toObject();
    const QJsonArray images = listed.value(QStringLiteral("file_images")).toArray();
    REQUIRE(images.size() == 3);
    CHECK(images.at(2).toObject().value(QStringLiteral("id")) == QStringLiteral("dark"));
    CHECK(listed.value(QStringLiteral("file_image_count")) == 3);
    CHECK(listed.value(QStringLiteral("file")) == QStringLiteral("picture"));
    CHECK(fixture.session(listed.value(QStringLiteral("id")).toInt()).image()->samples()[0] ==
          0.0F);

    // By id and by index, one image each.
    for (const QJsonValue& chosen : {QJsonValue(QStringLiteral("dark")), QJsonValue(1)}) {
        const std::size_t before = fixture.workspace.images().size();
        const int id =
            fixture
                .success(QStringLiteral("open_image"),
                         {{QStringLiteral("path"), path}, {QStringLiteral("image"), chosen}})
                .value(QStringLiteral("id"))
                .toInt();
        CHECK(fixture.workspace.images().size() == before + 1);
        CHECK(fixture.session(id).image()->samples()[0] ==
              (chosen.isString() ? 2.0F / 16.0F : 1.0F / 16.0F));
    }
    CHECK(fixture
              .failure(QStringLiteral("open_image"),
                       {{QStringLiteral("path"), path}, {QStringLiteral("image"), 3}})
              .contains(QStringLiteral("0 (light), 1, 2 (dark)")));
    CHECK(fixture
              .failure(QStringLiteral("open_image"),
                       {{QStringLiteral("path"), path}, {QStringLiteral("image"), -1}})
              .contains(QStringLiteral("index from 0 or an id")));
}

TEST_CASE("mcp tools: inspect_stars gives the figures of the engine", "[app][mcp][star_field]") {
    Fixture fixture("inspect_stars");
    const Image image = starbench::app::test::star_image(480, 360, 3.0, 1.5);
    const int id = fixture.open(fixture.write(image, "stars.fits"));
    const QJsonObject result =
        fixture.success(QStringLiteral("inspect_stars"),
                        image_arguments(id, {{QStringLiteral("profile"), QStringLiteral("moffat")},
                                             {QStringLiteral("stars"), 5}}));
    starbench::StarFieldOptions options;
    options.detection.profile = starbench::StarProfile::moffat;
    const starbench::StarFieldReport expected = starbench::inspect_star_field(image, options);
    const QJsonObject summary = result.value(QStringLiteral("summary")).toObject();
    CHECK(summary.value(QStringLiteral("used")).toInteger() ==
          static_cast<qint64>(expected.summary.used));
    CHECK(summary.value(QStringLiteral("fwhm")).toObject().value(QStringLiteral("median")) ==
          expected.summary.fwhm.median);
    CHECK(summary.value(QStringLiteral("arcsec_per_pixel")).isNull());
    const QJsonObject evaluation = result.value(QStringLiteral("evaluation")).toObject();
    CHECK(evaluation.value(QStringLiteral("verdict")).toString().toStdString() ==
          expected.evaluation.verdict);
    CHECK(evaluation.value(QStringLiteral("tilt")) == expected.evaluation.tilt);
    CHECK(result.value(QStringLiteral("zones")).toArray().size() == 9);
    CHECK(result.value(QStringLiteral("stars")).toArray().size() == 5);
    CHECK(result.value(QStringLiteral("profile")) == QStringLiteral("moffat"));
    CHECK(fixture.logged(QStringLiteral("Assistant tester measures the stars of stars.")));
    CHECK(fixture
              .failure(QStringLiteral("inspect_stars"),
                       image_arguments(id, {{QStringLiteral("beta"), 4.0}}))
              .contains(QStringLiteral("needs the profile moffat")));
    CHECK(fixture
              .failure(QStringLiteral("inspect_stars"),
                       image_arguments(id, {{QStringLiteral("grid"), 12}}))
              .contains(QStringLiteral("from 2 to 9")));
}

namespace {

/// A synthetic flat of 360 x 240 pixels with a cos^4 falloff about the image centre.
Image illumination_flat() {
    Image image(360, 240, 1);
    auto samples = image.plane(0);
    const double half = 0.5 * std::hypot(360.0, 240.0);
    for (std::size_t y = 0; y < 240; ++y) {
        for (std::size_t x = 0; x < 360; ++x) {
            const double r = std::hypot(static_cast<double>(x) + 0.5 - 180.0,
                                        static_cast<double>(y) + 0.5 - 120.0) /
                             half;
            samples[y * 360 + x] =
                static_cast<float>(0.5 * std::pow(std::cos(std::atan(0.3 * r)), 4.0));
        }
    }
    image.metadata().keywords.push_back({"IMAGETYP", std::string("Master Flat"), ""});
    return image;
}

} // namespace

TEST_CASE("mcp tools: inspect_illumination gives the figures of the engine",
          "[app][mcp][illumination]") {
    Fixture fixture("inspect_illumination");
    const Image flat = illumination_flat();
    const int id = fixture.open(fixture.write(flat, "flat.fits"));
    const QJsonObject result =
        fixture.success(QStringLiteral("inspect_illumination"), image_arguments(id));
    const starbench::IlluminationReport expected =
        starbench::inspect_illumination(flat, fixture.session(id).document().metadata());
    CHECK(result.value(QStringLiteral("situation")) == QStringLiteral("flat"));
    const QJsonObject overall = result.value(QStringLiteral("overall")).toObject();
    CHECK(overall.value(QStringLiteral("falloff")).toDouble() ==
          Catch::Approx(expected.overall.fit.falloff));
    CHECK(result.value(QStringLiteral("verdict")).toString().toStdString() == expected.verdict);
    CHECK(result.value(QStringLiteral("correction")).isNull());
    CHECK(fixture.logged(QStringLiteral("Assistant tester measures the illumination of flat.")));

    // The flat as the master of a corrected image: the image is the flat itself, so divided by
    // it the test finds the flat's shape left whole: a correction of none.
    const QJsonObject tested = fixture.success(
        QStringLiteral("inspect_illumination"),
        image_arguments(id, {{QStringLiteral("situation"), QStringLiteral("corrected")},
                             {QStringLiteral("flat"), id}}));
    const QJsonObject correction = tested.value(QStringLiteral("correction")).toObject();
    CHECK(correction.value(QStringLiteral("tested")).toBool());
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(id, {{QStringLiteral("situation"), QStringLiteral("dark")}}))
              .contains(QStringLiteral("light, flat, corrected or stack")));
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(id, {{QStringLiteral("cells"), 8}}))
              .contains(QStringLiteral("from 16 to 128")));
}

TEST_CASE("mcp tools: inspect_illumination of a stack, with a flat chosen among those found",
          "[app][mcp][illumination]") {
    Fixture fixture("inspect_illumination_stack");
    Image flat = illumination_flat();
    fixture.write(flat, "master_flat_a.fits");
    std::filesystem::create_directories(fixture.directory / "masters");
    starbench::save_image(flat, fixture.directory / "masters" / "master_flat_b.fits");
    Image stack = illumination_flat();
    stack.metadata().keywords.clear();
    stack.metadata().keywords.push_back({"NCOMBINE", std::int64_t{40}, ""});
    stack.metadata().keywords.push_back(
        {"HISTORY", std::monostate{}, "Calibrated: bias/dark sub, flat division"});
    const int id = fixture.open(fixture.write(stack, "stack.fits"));

    // From the header: two flats fit, none is taken, both are listed.
    const QJsonObject result =
        fixture.success(QStringLiteral("inspect_illumination"), image_arguments(id));
    CHECK(result.value(QStringLiteral("situation")) == QStringLiteral("stack"));
    CHECK(result.value(QStringLiteral("stack_evidence")) == QStringLiteral("NCOMBINE = 40"));
    CHECK(result.value(QStringLiteral("frames")).toInt() == 40);
    CHECK(result.value(QStringLiteral("flat_divided")).toBool());
    CHECK_FALSE(result.value(QStringLiteral("offset_known")).toBool());
    CHECK(result.value(QStringLiteral("correction")).isNull());
    CHECK(result.value(QStringLiteral("flat_origin")).isNull());
    const QJsonObject search = result.value(QStringLiteral("flat_search")).toObject();
    CHECK(search.value(QStringLiteral("candidates")).toArray().size() == 2);
    CHECK(search.value(QStringLiteral("taken")).isNull());

    // One chosen by its file name: tested, and said to be chosen.
    const QJsonObject chosen = fixture.success(
        QStringLiteral("inspect_illumination"),
        image_arguments(id, {{QStringLiteral("flat_file"), QStringLiteral("master_flat_b.fits")}}));
    CHECK(chosen.value(QStringLiteral("flat_file")) == QStringLiteral("master_flat_b.fits"));
    CHECK(chosen.value(QStringLiteral("flat_origin")) == QStringLiteral("chosen"));
    CHECK(chosen.value(QStringLiteral("flat_place")) == QStringLiteral("beside_folder"));
    CHECK(chosen.value(QStringLiteral("correction"))
              .toObject()
              .value(QStringLiteral("tested"))
              .toBool());

    // Chosen as a stack, by name; what may not be given.
    const int flat_id = fixture.open(text_of(fixture.directory / "master_flat_a.fits"));
    const QJsonObject as_stack = fixture.success(
        QStringLiteral("inspect_illumination"),
        image_arguments(flat_id, {{QStringLiteral("situation"), QStringLiteral("stack")}}));
    CHECK(as_stack.value(QStringLiteral("situation")) == QStringLiteral("stack"));
    CHECK_FALSE(as_stack.value(QStringLiteral("situation_from_header")).toBool());
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(
                           id, {{QStringLiteral("flat_file"), QStringLiteral("elsewhere.fits")}}))
              .contains(QStringLiteral("none of the flat files that fit")));
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(id, {{QStringLiteral("offset"), flat_id}}))
              .contains(QStringLiteral("A stack is measured as it is")));
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(id, {{QStringLiteral("flat"), flat_id},
                                            {QStringLiteral("flat_file"),
                                             QStringLiteral("master_flat_a.fits")}}))
              .contains(QStringLiteral("not both")));
}

TEST_CASE("mcp tools: image_statistics with the options of the Statistics window",
          "[app][mcp][statistics]") {
    Fixture fixture("statistics_options");
    const Image image = starbench::app::test::linear_image(48, 32, 3, 5);
    const int id = fixture.open(fixture.write(image, "s.fits"));
    ImageSession& session = fixture.session(id);
    const auto number = [](const QJsonObject& object, const char* name) {
        return object.value(QLatin1String(name)).toDouble();
    };
    const auto check_channel = [&](const QJsonObject& channel,
                                   const starbench::ChannelStatistics& reference) {
        CHECK(channel.value(QStringLiteral("count")).toInteger() ==
              static_cast<qint64>(reference.count));
        CHECK(channel.value(QStringLiteral("out_of_range_count")).toInteger() ==
              static_cast<qint64>(reference.out_of_range_count));
        CHECK(channel.value(QStringLiteral("minimum_count")).toInteger() ==
              static_cast<qint64>(reference.minimum_count));
        CHECK(channel.value(QStringLiteral("maximum_count")).toInteger() ==
              static_cast<qint64>(reference.maximum_count));
        CHECK(number(channel, "median") == reference.median);
        CHECK(number(channel, "variance") == reference.variance);
        CHECK(number(channel, "average_deviation") == reference.average_deviation);
        CHECK(number(channel, "biweight_midvariance") == reference.biweight_midvariance);
        CHECK(number(channel, "noise") == reference.noise);
        REQUIRE(reference.minimum_position.has_value());
        CHECK(channel.value(QStringLiteral("minimum_position")).toArray() ==
              QJsonArray{static_cast<qint64>(reference.minimum_position->x),
                         static_cast<qint64>(reference.minimum_position->y)});
        CHECK(channel.value(QStringLiteral("maximum_position")).toArray() ==
              QJsonArray{static_cast<qint64>(reference.maximum_position->x),
                         static_cast<qint64>(reference.maximum_position->y)});
    };

    // Without options: the cached statistics, now with count and variance and nothing that is
    // computed only on request.
    const QJsonObject plain =
        fixture.success(QStringLiteral("image_statistics"), image_arguments(id));
    const QJsonObject first = plain.value(QStringLiteral("channels")).toArray()[0].toObject();
    CHECK(first.value(QStringLiteral("count")).toInteger() == 48 * 32);
    CHECK(first.value(QStringLiteral("out_of_range_count")).toInteger() == 0);
    CHECK(number(first, "variance") == starbench::image_statistics(image)[0].variance);
    // The pixels at the extremes are always counted.
    CHECK(first.value(QStringLiteral("minimum_count")).toInteger() ==
          static_cast<qint64>(starbench::image_statistics(image)[0].minimum_count));
    CHECK(first.value(QStringLiteral("maximum_count")).toInteger() ==
          static_cast<qint64>(starbench::image_statistics(image)[0].maximum_count));
    CHECK(first.value(QStringLiteral("maximum_count")).toInteger() >= 1);
    CHECK_FALSE(first.contains(QStringLiteral("noise")));
    CHECK_FALSE(first.contains(QStringLiteral("minimum_position")));

    // Every statistic, a region, a range and the luminance: those of the engine.
    const QJsonObject region{{QStringLiteral("x"), 3},
                             {QStringLiteral("y"), 2},
                             {QStringLiteral("width"), 30},
                             {QStringLiteral("height"), 20}};
    const QJsonObject range{{QStringLiteral("low"), 0.001}, {QStringLiteral("high"), 0.9}};
    const QJsonArray all{QStringLiteral("average_deviation"),
                         QStringLiteral("biweight_midvariance"), QStringLiteral("noise"),
                         QStringLiteral("extreme_positions")};
    const QJsonObject measured =
        fixture.success(QStringLiteral("image_statistics"),
                        image_arguments(id, {{QStringLiteral("statistics"), all},
                                             {QStringLiteral("region"), region},
                                             {QStringLiteral("range"), range},
                                             {QStringLiteral("luminance"), true}}));
    CHECK(measured.value(QStringLiteral("region")).toObject() == region);
    CHECK(measured.value(QStringLiteral("range")).toObject() == range);
    starbench::StatisticsOptions options;
    options.compute = starbench::StatisticsSet{true, true, true, true, true, true};
    options.region = starbench::PixelRectangle{3, 2, 30, 20};
    options.range = starbench::StatisticsRange{0.001, 0.9};
    const auto expected = starbench::image_statistics(image, options);
    const QJsonArray channels = measured.value(QStringLiteral("channels")).toArray();
    REQUIRE(channels.size() == 3);
    for (qsizetype c = 0; c < 3; ++c) {
        check_channel(channels[c].toObject(), expected[static_cast<std::size_t>(c)]);
    }
    check_channel(measured.value(QStringLiteral("luminance")).toObject(),
                  starbench::luminance_statistics(image, options));

    // The selection, as its weights choose the pixels.
    fixture.success(QStringLiteral("select_shape"),
                    image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("ellipse")},
                                         {QStringLiteral("left"), 4},
                                         {QStringLiteral("top"), 5},
                                         {QStringLiteral("width"), 30},
                                         {QStringLiteral("height"), 20}}));
    const QJsonObject selected =
        fixture.success(QStringLiteral("image_statistics"),
                        image_arguments(id, {{QStringLiteral("statistics"), all},
                                             {QStringLiteral("selection"), true}}));
    const starbench::app::SelectionView selection =
        starbench::app::selection_view(session.document());
    REQUIRE(selection.weights);
    starbench::StatisticsOptions masked;
    masked.compute = options.compute;
    masked.mask = selection.weights->plane(0);
    const auto in_selection = starbench::image_statistics(image, masked);
    CHECK(in_selection[0].count < 48 * 32);
    check_channel(selected.value(QStringLiteral("channels")).toArray()[1].toObject(),
                  in_selection[1]);
    CHECK(selected.value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), false}});

    // Refusals.
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       image_arguments(
                           id, {{QStringLiteral("statistics"), QJsonArray{QStringLiteral("snr")}}}))
              .contains(QStringLiteral("not \"snr\"")));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       image_arguments(id, {{QStringLiteral("region"),
                                             QJsonObject{{QStringLiteral("x"), 40},
                                                         {QStringLiteral("y"), 0},
                                                         {QStringLiteral("width"), 10},
                                                         {QStringLiteral("height"), 5}}}}))
              .contains(QStringLiteral("reaches beyond the image")));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       image_arguments(id, {{QStringLiteral("range"),
                                             QJsonObject{{QStringLiteral("low"), 1},
                                                         {QStringLiteral("high"), 0}}}}))
              .contains(QStringLiteral("low must be below high")));
    fixture.window.open_files(
        {fixture.write(starbench::app::test::linear_image(20, 10, 1), "mono.fits")});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("mono")},
                        {QStringLiteral("luminance"), true}})
              .contains(QStringLiteral("three channels")));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("mono")},
                        {QStringLiteral("selection"), true}})
              .contains(QStringLiteral("no selection")));
}

TEST_CASE("mcp tools: every process through apply_process, and undo", "[app][mcp]") {
    Fixture fixture("every_process");
    const Image image = starbench::app::test::linear_image(97, 61, 3, 8);
    const int id = fixture.open(fixture.write(image, "every.fits"));
    ImageSession& session = fixture.session(id);
    const Image original = *session.image();
    REQUIRE(identical(original, image));

    for (const starbench::Process* process : starbench::test::builtin_processes()) {
        const QString identifier = to_qstring(process->declaration().identifier);
        INFO(identifier.toStdString());
        // The defaults, or for the colour calibration given factors: this image has no
        // solution (colour_calibration_test.cpp runs it with the catalogue).
        const starbench::ParameterSet defaults =
            starbench::test::defaults_without_catalogue(*process);
        if (process->check_for(defaults, {image.width(), image.height(), image.channels()})) {
            // Defaults that no image suits by itself: Continuum Subtraction needs a continuum
            // image to read and a one-channel image (continuum_window_test.cpp applies it).
            continue;
        }
        const QJsonObject applied =
            fixture.success(QStringLiteral("apply_process"),
                            apply_arguments(id, identifier,
                                            defaults == process->default_parameters()
                                                ? QJsonObject()
                                                : starbench::app::mcp_parameter_values(defaults)));
        CHECK(applied.value(QStringLiteral("process")) == identifier);
        CHECK(applied.value(QStringLiteral("history_position")) == 1);
        CHECK(applied.value(QStringLiteral("seconds")).toDouble() >= 0.0);
        CHECK(applied.value(QStringLiteral("parameters")).toObject() ==
              starbench::app::mcp_parameter_values(defaults));
        CHECK_FALSE(applied.value(QStringLiteral("statistics")).toArray().isEmpty());
        // The step of the user's own Apply: the same result, in the history.
        CHECK(identical(*session.image(),
                        starbench::app::test::image_after(original, *process, defaults)));
        CHECK(session.document().history().size() == 1);
        CHECK(session.modified());

        const QJsonObject undone = fixture.success(QStringLiteral("undo"), image_arguments(id));
        CHECK(undone.value(QStringLiteral("steps")) == 1);
        CHECK(undone.value(QStringLiteral("history_position")) == 0);
        CHECK(identical(*session.image(), original));

        // Point lists and texts with other values than their defaults: point lists as arrays of
        // [x, y] pairs, texts as strings, both read exactly. A process that reads another image
        // keeps the choices that read none.
        starbench::ParameterSet changed = defaults;
        QJsonObject arguments;
        for (const starbench::ParameterDeclaration& parameter : process->declaration().parameters) {
            const QString name = to_qstring(parameter.identifier);
            if (std::holds_alternative<starbench::ChoiceParameter>(parameter.kind) &&
                changed.value(parameter.identifier) != parameter.default_value()) {
                arguments.insert(
                    name, starbench::app::mcp_parameter_value(changed.value(parameter.identifier)));
                continue;
            }
            if (const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind)) {
                // The first example that is not the default, with a point moved by less than the
                // fields show.
                for (const starbench::PointList& example : points->examples) {
                    if (example != points->default_value) {
                        std::vector<starbench::Point> moved = example.points();
                        if (moved.size() > 2) {
                            moved[1].y = std::min(points->y_maximum, moved[1].y + 1.23e-7);
                        }
                        changed.set(parameter.identifier, starbench::PointList(std::move(moved)));
                        break;
                    }
                }
            } else if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
                for (const std::string& example : text->examples) {
                    if (example != text->default_value) {
                        starbench::ParameterSet named = changed;
                        named.set(parameter.identifier, example + "\r\n");
                        // A name that would read another image (lrgb_combination) is left out,
                        // and so is a text that the process refuses for this image: the star
                        // edits of faint_stars name the size of their image and end with the
                        // last of them.
                        if (!process->needs_images(named) &&
                            !process->check_for(
                                named, {image.width(), image.height(), image.channels()})) {
                            changed = std::move(named);
                        }
                        break;
                    }
                }
            } else {
                continue;
            }
            if (changed.value(parameter.identifier) != parameter.default_value()) {
                arguments.insert(
                    name, starbench::app::mcp_parameter_value(changed.value(parameter.identifier)));
            }
        }
        if (arguments.isEmpty()) {
            continue;
        }
        for (auto it = arguments.begin(); it != arguments.end(); ++it) {
            const bool is_points =
                std::holds_alternative<starbench::PointList>(changed.value(it.key().toStdString()));
            CHECK(it.value().isArray() == is_points);
            CHECK(it.value().isString() == !is_points);
        }
        const QJsonObject other = fixture.success(QStringLiteral("apply_process"),
                                                  apply_arguments(id, identifier, arguments));
        CHECK(other.value(QStringLiteral("parameters")).toObject() ==
              starbench::app::mcp_parameter_values(changed));
        CHECK(session.document().history()[0].process->parameter_set(*process) == changed);
        const Image expected = starbench::app::test::applied(original, *process, changed);
        if (process->declaration().header_only) {
            // The pixels stay; the header is the document's.
            CHECK(session.image() != nullptr);
            CHECK(std::equal(session.image()->samples().begin(), session.image()->samples().end(),
                             original.samples().begin()));
            CHECK(session.document().metadata() == expected.metadata());
        } else {
            CHECK(identical(*session.image(), expected));
        }
        fixture.success(QStringLiteral("undo"), image_arguments(id));
        // The engine's text form of a point list is still accepted.
        QJsonObject as_text;
        for (auto it = arguments.begin(); it != arguments.end(); ++it) {
            const starbench::ParameterValue value = changed.value(it.key().toStdString());
            as_text.insert(it.key(),
                           std::holds_alternative<starbench::PointList>(value)
                               ? QJsonValue(to_qstring(starbench::parameter_value_text(value)))
                               : it.value());
        }
        fixture.success(QStringLiteral("apply_process"), apply_arguments(id, identifier, as_text));
        CHECK(session.document().history()[0].process->parameter_set(*process) == changed);
        fixture.success(QStringLiteral("undo"), image_arguments(id));
    }
    CHECK(fixture.logged(QStringLiteral("Assistant tester applies ")));
    CHECK(fixture.logged(QStringLiteral("Assistant tester undoes 1 step(s) in every.")));
}

TEST_CASE("mcp tools: parameters are checked by the engine", "[app][mcp]") {
    Fixture fixture("parameters");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 3), "p.fits"));

    // For every parameter of every process: a value out of range, and one of the wrong type.
    for (const starbench::Process* process : starbench::all_processes()) {
        const QString identifier = to_qstring(process->declaration().identifier);
        for (const starbench::ParameterDeclaration& parameter : process->declaration().parameters) {
            const QString name = to_qstring(parameter.identifier);
            INFO(identifier.toStdString() << "." << parameter.identifier);
            QJsonValue outside;
            if (const auto* real = std::get_if<starbench::RealParameter>(&parameter.kind)) {
                outside = real->maximum + std::max(1.0, std::abs(real->maximum));
            } else if (const auto* integer =
                           std::get_if<starbench::IntegerParameter>(&parameter.kind)) {
                outside = static_cast<qint64>(integer->maximum + 1);
            } else if (std::holds_alternative<starbench::ChoiceParameter>(parameter.kind)) {
                outside = QStringLiteral("no_such_option");
            } else if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
                // Longer than it may be: free texts, such as a title, take any word.
                outside =
                    QString(static_cast<qsizetype>(text->maximum_length) + 1, QLatin1Char('x'));
            } else {
                outside = QStringLiteral("yes");
            }
            // The name of an image that the settings do not read (a starless image of Continuum
            // Subtraction while its star removal is another) is not looked for.
            bool unread = false;
            if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
                text != nullptr && text->names_image) {
                starbench::ParameterSet named = process->default_parameters();
                named.set(parameter.identifier, std::string("yes"));
                const std::vector<std::string> read = process->images_read(named);
                unread = std::find(read.begin(), read.end(), "yes") == read.end();
            }
            // Nor is the name of a curve that the settings do not read: such a choice takes the
            // name of a curve that is not available, which a settled step may still hold, and
            // the process refuses it only where it would read the curve.
            if (std::holds_alternative<starbench::ChoiceParameter>(parameter.kind)) {
                starbench::ParameterSet named = process->default_parameters();
                try {
                    named.set(parameter.identifier, std::string("no_such_option"));
                    unread = !process->check(named).has_value();
                } catch (const starbench::ParameterError&) {
                    // Not a choice of curves: the set refuses the value.
                }
            }
            if (!unread) {
                const QString refused =
                    fixture.failure(QStringLiteral("apply_process"),
                                    apply_arguments(id, identifier, QJsonObject{{name, outside}}));
                CHECK(refused.startsWith(identifier + QStringLiteral(" was not applied: ")));
                CHECK(refused.contains(name));
            }
            const QJsonValue wrong_type =
                std::holds_alternative<starbench::BooleanParameter>(parameter.kind)
                    ? QJsonValue(1)
                    : QJsonValue(QJsonArray{});
            CHECK(fixture
                      .failure(QStringLiteral("apply_process"),
                               apply_arguments(id, identifier, QJsonObject{{name, wrong_type}}))
                      .contains(name));
        }
        CHECK(fixture
                  .failure(QStringLiteral("apply_process"),
                           apply_arguments(id, identifier,
                                           QJsonObject{{QStringLiteral("no_such_parameter"), 1}}))
                  .contains(QStringLiteral("no_such_parameter")));
    }
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       apply_arguments(id, QStringLiteral("no_such_process")))
              .contains(QStringLiteral("list_processes")));
    CHECK(fixture
              .failure(
                  QStringLiteral("apply_process"),
                  apply_arguments(id, QStringLiteral("midtone_stretch"), {}, QStringLiteral("tpu")))
              .contains(QStringLiteral("cpu")));
    QJsonObject not_an_object = apply_arguments(id, QStringLiteral("midtone_stretch"));
    not_an_object.insert(QStringLiteral("parameters"), 5);
    CHECK(fixture.failure(QStringLiteral("apply_process"), not_an_object)
              .contains(QStringLiteral("object")));
    // Nothing was applied.
    CHECK(fixture.session(id).document().history().empty());
    CHECK_FALSE(fixture.session(id).modified());

    // On the GPU, if there is one.
    const auto& devices = fixture.window.devices().devices();
    const auto& process = starbench::app::test::process("midtone_stretch");
    if (process.declaration().gpu) {
        const McpToolResult on_gpu = fixture.call(
            QStringLiteral("apply_process"),
            apply_arguments(id, QStringLiteral("midtone_stretch"), {}, QStringLiteral("gpu")));
        if (devices.devices.empty()) {
            CHECK(on_gpu.error);
            CHECK(Fixture::text(on_gpu).contains(QStringLiteral("cpu")));
        } else {
            INFO(Fixture::text(on_gpu).toStdString());
            CHECK_FALSE(on_gpu.error);
            CHECK(on_gpu.structured.toObject().value(QStringLiteral("device")).toString() ==
                  to_qstring(devices.devices[devices.automatic_choice.value_or(0)].name));
        }
    }
}

TEST_CASE("mcp tools: apply_process is exact unless the fast variant is asked for",
          "[app][mcp][gpu]") {
    Fixture fixture("accuracy");
    const Image image = starbench::app::test::linear_image(64, 48, 3, 7);
    const int id = fixture.open(fixture.write(image, "sky.fits"));
    const QString masked = QStringLiteral("masked_stretch");
    const QJsonObject parameters{{QStringLiteral("steps"), 300},
                                 {QStringLiteral("background_ceiling"), 0.3}};
    QJsonObject wrong = apply_arguments(id, masked, parameters, QStringLiteral("gpu"));
    wrong.insert(QStringLiteral("accuracy"), QStringLiteral("rough"));
    CHECK(fixture.failure(QStringLiteral("apply_process"), wrong)
              .contains(QStringLiteral("reference or fast")));
    CHECK(fixture.session(id).document().history().empty());

    const auto& devices = fixture.window.devices().devices();
    if (devices.devices.empty()) {
        SKIP("no usable GPU device");
    }
    ImageSession& session = fixture.session(id);
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, masked, parameters, QStringLiteral("cpu")));
    const Image cpu = *session.image();
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    // On the GPU without accuracy: the CPU's result.
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, masked, parameters, QStringLiteral("gpu")));
    CHECK(identical(*session.image(), cpu));
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    // With accuracy fast: the fast variant, within its tolerance, as the Apply button computes it.
    QJsonObject fast = apply_arguments(id, masked, parameters, QStringLiteral("gpu"));
    fast.insert(QStringLiteral("accuracy"), QStringLiteral("fast"));
    fixture.success(QStringLiteral("apply_process"), fast);
    const Image result = *session.image();
    CHECK_FALSE(identical(result, cpu));
    CHECK(starbench::app::test::within_tolerance(
        cpu, result,
        starbench::app::test::process("masked_stretch").declaration().fast_gpu->tolerance));
    CHECK(fixture.logged(QStringLiteral("computed on the GPU in 32-bit floating point")));
}

TEST_CASE("mcp tools: apply_process acts on all layers as the window's choice does",
          "[app][mcp][all_layers]") {
    Fixture fixture("all_layers");
    const int id = fixture.open(
        fixture.write(starbench::app::test::linear_image(40, 30, 3, 5), "layered.fits"));
    ImageSession& session = fixture.session(id);
    QObject owner;
    REQUIRE(session.add_pixel_layer(&owner, true));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::Process& stretch = starbench::app::test::process("auto_stretch");
    starbench::Document expected = session.document();
    expected.apply_to_all_layers(stretch, stretch.default_parameters());
    const std::size_t steps = session.document().history().size();

    QJsonObject arguments = apply_arguments(id, QStringLiteral("auto_stretch"));
    arguments.insert(QStringLiteral("all_layers"), true);
    const QJsonObject result = fixture.success(QStringLiteral("apply_process"), arguments);
    CHECK(result.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("all 2 layers")));
    const starbench::Document& now = session.document();
    REQUIRE(now.history().size() == steps + 1);
    CHECK(now.history().back().description.starts_with("Auto Stretch on all 2 layers"));
    for (const starbench::LayerId layer : now.pixel_layers()) {
        CHECK(identical(*now.layer(layer).pixels(), *expected.layer(layer).pixels()));
    }

    // Refused where all layers make no sense, and beside a choice that keeps one layer's part.
    QJsonObject crop = apply_arguments(id, QStringLiteral("crop"));
    crop.insert(QStringLiteral("all_layers"), true);
    CHECK(fixture.failure(QStringLiteral("apply_process"), crop)
              .contains(QStringLiteral("acts on every layer, every mask and the selection")));
    QJsonObject model = apply_arguments(id, QStringLiteral("auto_stretch"));
    model.insert(QStringLiteral("all_layers"), true);
    model.insert(QStringLiteral("new_image"), true);
    CHECK(fixture.failure(QStringLiteral("apply_process"), model)
              .contains(QStringLiteral("does not go with")));
    CHECK(session.document().history().size() == steps + 1);
}

TEST_CASE("mcp tools: apply_process names the device that computed the process",
          "[app][mcp][gpu]") {
    Fixture fixture("computed_on");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(64, 48, 3, 7), "sky.fits"));
    if (fixture.window.devices().devices().devices.empty()) {
        SKIP("no usable GPU device");
    }
    const QString cpu = starbench::app::ComputeDevices::cpu().name;
    // Each asked for on the GPU device; the result, its message and the console name where it
    // was computed.
    const auto applied = [&](const QString& process, const QJsonObject& parameters) {
        const QJsonObject result =
            fixture.success(QStringLiteral("apply_process"),
                            apply_arguments(id, process, parameters, QStringLiteral("gpu")));
        fixture.success(QStringLiteral("undo"), image_arguments(id));
        return result;
    };
    const QString label = QStringLiteral("Gaussian Blur applied to sky on ");
    // A blur the device smooths directly: on the device.
    const QJsonObject small =
        applied(QStringLiteral("gaussian_blur"), {{QStringLiteral("radius"), 2.0}});
    const QString device = small.value(QStringLiteral("device")).toString();
    CHECK(device != cpu);
    CHECK(small.value(QStringLiteral("message")).toString().startsWith(label + device));
    // Beyond the kernels it smooths directly, and a process without a GPU implementation: on the
    // CPU, also in the console.
    const QJsonObject large =
        applied(QStringLiteral("gaussian_blur"), {{QStringLiteral("radius"), 500.0}});
    CHECK(large.value(QStringLiteral("device")).toString() == cpu);
    CHECK(large.value(QStringLiteral("message")).toString().startsWith(label + cpu));
    CHECK(fixture.logged(QStringLiteral("applies Gaussian Blur to sky on CPU")));
    const QJsonObject halo =
        applied(QStringLiteral("halo_removal"), {{QStringLiteral("x"), 32.0},
                                                 {QStringLiteral("y"), 24.0},
                                                 {QStringLiteral("reach"), 12.0}});
    CHECK(halo.value(QStringLiteral("device")).toString() == cpu);
    CHECK(halo.value(QStringLiteral("message"))
              .toString()
              .startsWith(QStringLiteral("Halo Removal applied to sky on ") + cpu));
    // A process that leaves the device by itself, for want of its memory: on the CPU.
    const auto& list = fixture.window.devices().devices();
    const std::shared_ptr<starbench::GpuDevice> opened =
        fixture.window.devices().pool()->device(list.automatic_choice.value_or(0));
    starbench::detail::fix_gpu_memory_allowance(
        *opened, starbench::detail::GpuMemoryAllowance{
                     .bytes = 0, .device_memory = 1, .free = std::nullopt, .held = 0});
    const QJsonObject compressed = applied(QStringLiteral("dynamic_range_compression"), {});
    starbench::detail::fix_gpu_memory_allowance(*opened, std::nullopt);
    CHECK(compressed.value(QStringLiteral("device")).toString() == cpu);
    CHECK(compressed.value(QStringLiteral("message"))
              .toString()
              .startsWith(QStringLiteral("Dynamic Range Compression applied to sky on ") + cpu));
}

TEST_CASE("mcp tools: apply_process reads the images that lrgb_combination names", "[app][mcp]") {
    Fixture fixture("lrgb");
    Image colour = starbench::app::test::linear_image(40, 30, 3, 2);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const Image full = starbench::app::test::linear_image(40, 30, 3, 3);
    Image luminance(40, 30, 1);
    std::transform(full.plane(1).begin(), full.plane(1).end(), luminance.plane(0).begin(),
                   [](float sample) { return std::clamp(sample, 0.0F, 1.0F); });
    const int id = fixture.open(fixture.write(colour, "M42.fits"));
    fixture.open(fixture.write(luminance, "M42_L.fits"));
    const QString lrgb = QStringLiteral("lrgb_combination");
    const auto with = [&](const QString& name) {
        QJsonObject arguments = apply_arguments(id, lrgb);
        arguments.insert(QStringLiteral("parameters"),
                         QJsonObject{{QStringLiteral("luminance"), name}});
        return arguments;
    };

    // Refusals: an image that is not open, and the colour image as a channel, which the engine
    // refuses; the image stays.
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("M42_Ha")))
              .contains(QStringLiteral("luminance: no open image is called \"M42_Ha\"")));
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("M42")))
              .contains(QStringLiteral("has 3 channels")));
    CHECK(fixture.session(id).document().history().empty());

    // The luminance by name: one step that keeps the name, with the lightness of the luminance.
    fixture.success(QStringLiteral("apply_process"), with(QStringLiteral("M42_L")));
    const auto& history = fixture.session(id).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    CHECK(history[0]
              .process->parameter_set(*starbench::find_process("lrgb_combination"))
              .text("luminance") == "M42_L");
    const Image lightness = starbench::extract_luminance(*fixture.session(id).image(), "M42");
    double largest = 0.0;
    for (std::size_t i = 0; i < lightness.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(lightness.samples()[i]) -
                                             static_cast<double>(luminance.samples()[i])));
    }
    CHECK(largest < 1e-5);
}

TEST_CASE("mcp tools: apply_process removes a gradient against an open reference image",
          "[app][mcp]") {
    // One invented sky with clumps between the stars, seen as an image of 240 x 160 pixels at 4
    // arcseconds with a gradient and as a reference four times as wide at 12 arcseconds.
    const starbench::SkyPosition centre{83.8, 22.0};
    starbench::test::TruthSky sky = starbench::test::truth_sky(centre, 0.6, 300, 16.0, 3);
    for (std::size_t k = 0; k < 160; ++k) {
        const double east = 1.2 * (starbench::test::gaussian_deviate(9, 3 * k) / 3.0);
        const double north = 0.8 * (starbench::test::gaussian_deviate(9, 3 * k + 1) / 3.0);
        sky.blobs.push_back({{centre.ra + east / std::cos(centre.dec * 3.141592653589793 / 180.0),
                              centre.dec + north},
                             0.006 + 0.002 * starbench::test::gaussian_deviate(9, 3 * k + 2),
                             90.0});
    }
    starbench::test::FieldCut cut{.name = "Image",
                                  .centre = centre,
                                  .width = 240,
                                  .height = 160,
                                  .scale = 4.0,
                                  .noise = 0.001,
                                  .seed = 4,
                                  .offset = 0.1};
    Image image = starbench::test::render_field(sky, cut);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            image.at(x, y) += static_cast<float>(0.00005 * static_cast<double>(x));
        }
    }
    const starbench::test::FieldCut wide{.name = "Wide",
                                         .centre = centre,
                                         .width = 320,
                                         .height = 214,
                                         .scale = 12.0,
                                         .rotation = 15.0,
                                         .noise = 0.001,
                                         .seed = 5,
                                         .gain = 0.5,
                                         .offset = 0.03};
    Fixture fixture("reference_gradient");
    const int id = fixture.open(fixture.write(image, "Image.fits"));
    fixture.open(fixture.write(starbench::test::render_field(sky, wide), "Wide.fits"));
    // The reference has no gradient of its own, and its blobs fill much of its field, where a
    // plane fitted to it would take their slope for one: As it is.
    const auto with = [&](const QString& name) {
        return apply_arguments(
            id, QStringLiteral("reference_gradient_removal"),
            QJsonObject{{QStringLiteral("reference"), name},
                        {QStringLiteral("reference_gradient"), QStringLiteral("none")}});
    };
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("Narrow")))
              .contains(QStringLiteral("reference: no open image is called \"Narrow\"")));
    CHECK(fixture.session(id).document().history().empty());

    // One step that holds the fitted model and reads the reference no more.
    fixture.success(QStringLiteral("apply_process"), with(QStringLiteral("Wide")));
    CHECK(fixture.logged(QStringLiteral("the reference Wide covers 100 % of the image")));
    const auto& history = fixture.session(id).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    const ParameterSet recorded =
        history[0].process->parameter_set(*starbench::find_process("reference_gradient_removal"));
    CHECK(recorded.choice("model") == "given");
    CHECK(recorded.text("reference") == "Wide");
    CHECK(recorded.text("given_model").starts_with("model 240 160 "));
    // The slope of 0.012 across the image is gone, but for the part that the uncertainty of the
    // scale leaves of the blobs' own slopes.
    const Image& result = *fixture.session(id).image();
    const auto edge = [&](std::size_t x) {
        double sum = 0.0;
        for (std::size_t y = 0; y < result.height(); ++y) {
            sum += static_cast<double>(result.at(x, y)) - static_cast<double>(image.at(x, y));
        }
        return sum / static_cast<double>(result.height());
    };
    CHECK(std::abs((edge(result.width() - 1) - edge(0)) + 0.00005 * 239.0) < 0.004);
}

TEST_CASE("mcp tools: apply_process removes a gradient against the H-alpha all-sky map",
          "[app][mcp][survey]") {
    // An H-alpha image of 5 x 3.4 degrees of the fake hips2fits' sky, with a slope of 0.02
    // across it; the map is fetched through the image's star catalogue, here the fake service.
    const auto solution =
        starbench::WorldCoordinates::from_pointing({83.8, 22.0}, 400, 270, 45.0, 0.0, false);
    Image image(400, 270, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const starbench::SkyPosition at =
                solution.pixel_to_sky({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
            image.at(x, y) = static_cast<float>(0.001 * starbench::test::plain_survey_sky(at) +
                                                0.1 + 0.00005 * static_cast<double>(x));
        }
    }
    starbench::write_world_coordinates(image.metadata(), solution);
    image.metadata().keywords.push_back({"FILTER", std::string("Ha"), ""});
    Fixture fixture("survey_reference");
    const int id = fixture.open(fixture.write(image, "Ha.fits"));
    const auto fake =
        std::make_shared<starbench::test::FakeSurvey>(starbench::test::plain_survey_sky);
    const std::filesystem::path cache = fixture.directory / "cache";
    fixture.session(id).set_catalogue_source([fake, cache] {
        starbench::CatalogueSettings settings;
        settings.cache_folder = cache;
        settings.transport = fake;
        return std::shared_ptr<const starbench::StarCatalogue>(
            starbench::open_star_catalogue(std::move(settings)));
    });
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("reference_gradient_removal"),
                                    QJsonObject{{QStringLiteral("reference_source"),
                                                 QStringLiteral("halpha_survey")}}));
    // Said in the console: what was sent to whom.
    CHECK(fixture.logged(QStringLiteral("Asking hips2fits at the CDS (alasky.cds.unistra.fr) for "
                                        "the H-alpha all-sky map of Finkbeiner (2003)")));
    CHECK(fake->urls().size() == 1);
    // One step that holds the fitted model and asks the survey no more.
    const auto& history = fixture.session(id).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    const ParameterSet recorded =
        history[0].process->parameter_set(*starbench::find_process("reference_gradient_removal"));
    CHECK(recorded.choice("model") == "given");
    CHECK(recorded.choice("reference_source") == "halpha_survey");
    CHECK_FALSE(starbench::find_process("reference_gradient_removal")->needs_catalogue(recorded));
    // The slope of 0.02 across the image is gone.
    const Image& result = *fixture.session(id).image();
    const auto edge = [&](std::size_t x) {
        double sum = 0.0;
        for (std::size_t y = 0; y < result.height(); ++y) {
            sum += static_cast<double>(result.at(x, y)) - static_cast<double>(image.at(x, y));
        }
        return sum / static_cast<double>(result.height());
    };
    CHECK(std::abs((edge(result.width() - 1) - edge(0)) + 0.00005 * 399.0) < 0.003);
}

TEST_CASE("mcp tools: apply_process reads the source of add_narrowband", "[app][mcp]") {
    Fixture fixture("add_narrowband");
    Image colour = starbench::app::test::linear_image(40, 30, 3, 2);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const Image full = starbench::app::test::linear_image(40, 30, 3, 3);
    Image line(40, 30, 1);
    std::transform(full.plane(0).begin(), full.plane(0).end(), line.plane(0).begin(),
                   [](float sample) { return std::clamp(sample, 0.0F, 1.0F); });
    const int id = fixture.open(fixture.write(colour, "M42.fits"));
    fixture.open(fixture.write(line, "M42_Ha.fits"));
    const auto with = [&](const QString& name) {
        QJsonObject arguments = apply_arguments(id, QStringLiteral("add_narrowband"));
        arguments.insert(QStringLiteral("parameters"),
                         QJsonObject{{QStringLiteral("source"), name},
                                     {QStringLiteral("hue"), 0.0},
                                     {QStringLiteral("strength"), 2.0},
                                     {QStringLiteral("background"), QStringLiteral("none")}});
        return arguments;
    };

    // A name that is not open and the colour image itself are refused; the image stays.
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("M42_OIII")))
              .contains(QStringLiteral("source: no open image is called \"M42_OIII\"")));
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("M42")))
              .contains(QStringLiteral("has 3 channels")));
    CHECK(fixture.session(id).document().history().empty());

    // The source by name in red at strength 2: one step that keeps the name; green and blue stay.
    fixture.success(QStringLiteral("apply_process"), with(QStringLiteral("M42_Ha")));
    const auto& history = fixture.session(id).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    CHECK(history[0]
              .process->parameter_set(*starbench::find_process("add_narrowband"))
              .text("source") == "M42_Ha");
    const Image& result = *fixture.session(id).image();
    double largest = 0.0;
    for (std::size_t i = 0; i < line.samples().size(); ++i) {
        const double expected =
            static_cast<double>(colour.plane(0)[i]) + 2.0 * static_cast<double>(line.samples()[i]);
        largest = std::max(largest, std::abs(static_cast<double>(result.plane(0)[i]) - expected));
    }
    CHECK(largest < 1e-6);
    CHECK(std::ranges::equal(result.plane(1), colour.plane(1)));
    CHECK(std::ranges::equal(result.plane(2), colour.plane(2)));
}

TEST_CASE("mcp tools: fields onto one sky grid with apply_process, then join_fields",
          "[app][mcp][sky_mosaic]") {
    Fixture fixture("join_fields");
    const starbench::SkyPosition centre{150.0, 30.0};
    const auto sky = starbench::test::truth_sky(centre, 0.2, 40, 10.0, 5);
    const auto cuts = starbench::test::layout(centre, 2, 1, 0.25, 2.0);
    const int first =
        fixture.open(fixture.write(starbench::test::render_field(sky, cuts[0]), "Panel_A.fits"));
    const int second =
        fixture.open(fixture.write(starbench::test::render_field(sky, cuts[1]), "Panel_B.fits"));
    const QString both = QStringLiteral("Panel_A\nPanel_B");

    // Not on a grid yet: refused with what to do.
    const QJsonArray fields{QStringLiteral("Panel_A"), QStringLiteral("Panel_B")};
    CHECK(fixture.failure(QStringLiteral("join_fields"), {{QStringLiteral("images"), fields}})
              .contains(QStringLiteral("is not on a sky grid")));
    CHECK(fixture
              .failure(QStringLiteral("join_fields"),
                       {{QStringLiteral("images"), QJsonArray{QStringLiteral("Panel_C")}}})
              .contains(QStringLiteral("Panel_C")));

    // Each field onto the grid of both, its placement refined from the stars of the overlap,
    // one step each, which records the grid and the corrections.
    for (const int id : {first, second}) {
        fixture.success(
            QStringLiteral("apply_process"),
            apply_arguments(id, QStringLiteral("sky_grid_reprojection"),
                            {{QStringLiteral("fields"), both},
                             {QStringLiteral("placement"), QStringLiteral("refined")}}));
        const auto& history = fixture.session(id).document().history();
        REQUIRE(history.size() == 1);
        const starbench::ParameterSet step =
            history[0].process->parameter_set(*starbench::find_process("sky_grid_reprojection"));
        CHECK(step.choice("grid") == "given");
        CHECK(step.choice("placement") == "recorded");
        CHECK(step.text("placement_corrections").starts_with("grid "));
        const starbench::Document& document = fixture.session(id).document();
        CHECK(
            starbench::sky_grid_placement(document.metadata(), document.width(), document.height())
                .has_value());
    }

    // The mosaic and its maps as new images; the fields stay.
    const QJsonObject joined = fixture.success(
        QStringLiteral("join_fields"),
        {{QStringLiteral("images"), QJsonArray{first, second}}, {QStringLiteral("maps"), true}});
    const QJsonArray images = joined.value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 3);
    CHECK(images[0].toObject().value(QStringLiteral("name")) == QStringLiteral("Mosaic"));
    CHECK(images[1].toObject().value(QStringLiteral("name")) == QStringLiteral("Mosaic_coverage"));
    CHECK(images[2].toObject().value(QStringLiteral("name")) == QStringLiteral("Mosaic_fields"));
    CHECK_FALSE(joined.value(QStringLiteral("messages")).toArray().isEmpty());
    // The images the call opened, by id and name, in the order they opened.
    const QJsonArray opened = joined.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 3);
    for (qsizetype i = 0; i < 3; ++i) {
        CHECK(opened[i].toObject().value(QStringLiteral("id")) ==
              images[i].toObject().value(QStringLiteral("id")));
        CHECK(opened[i].toObject().value(QStringLiteral("name")) ==
              images[i].toObject().value(QStringLiteral("name")));
    }
    const starbench::Document& mosaic =
        fixture.session(images[0].toObject().value(QStringLiteral("id")).toInt()).document();
    const auto placement =
        starbench::sky_grid_placement(mosaic.metadata(), mosaic.width(), mosaic.height());
    REQUIRE(placement.has_value());
    CHECK(mosaic.width() > fixture.session(first).document().width());
    CHECK(fixture.session(first).document().history().size() == 1);
    CHECK(fixture.logged(QStringLiteral("joins Panel_A, Panel_B into a mosaic")));

    // With seam lines: the report says so; a seam that is neither is refused.
    const QJsonObject seamed = fixture.success(
        QStringLiteral("join_fields"), {{QStringLiteral("images"), QJsonArray{first, second}},
                                        {QStringLiteral("seam"), QStringLiteral("line")}});
    CHECK(seamed.value(QStringLiteral("messages"))
              .toArray()
              .first()
              .toString()
              .contains(QStringLiteral("seam lines with a band of 8 px")));
    CHECK(fixture
              .failure(QStringLiteral("join_fields"),
                       {{QStringLiteral("images"), QJsonArray{first, second}},
                        {QStringLiteral("seam"), QStringLiteral("wide")}})
              .contains(QStringLiteral("seam must be mean or line")));

    // Join Fields through apply_process with new_image, as its window makes the mosaic, under a
    // name of the call's own; no image is needed to start from.
    const QJsonObject made = fixture.success(
        QStringLiteral("apply_process"),
        {{QStringLiteral("process"), QStringLiteral("field_join")},
         {QStringLiteral("parameters"), QJsonObject{{QStringLiteral("fields"), both}}},
         {QStringLiteral("new_image"), true},
         {QStringLiteral("name"), QStringLiteral("Joined")}});
    const QJsonArray joined_images = made.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(joined_images.size() == 1);
    CHECK(joined_images[0].toObject().value(QStringLiteral("name")) == QStringLiteral("Joined"));
    CHECK(made.value(QStringLiteral("process")) == QStringLiteral("field_join"));
    CHECK(made.value(QStringLiteral("images")).toArray().size() == 1);
    CHECK(fixture.session(first).document().history().size() == 1);
}

TEST_CASE("mcp tools: dual_band_separation settles its imported curve at the call",
          "[app][mcp][dual_band][kept_curves]") {
    Fixture fixture("dual_band_kept");
    // A folder of imported curves of the test's own.
    starbench::set_curve_folder(fixture.directory / "curves");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    const auto import = [&](double oiii) {
        const auto file = fixture.directory / "mcp_dual_band.csv";
        {
            std::ofstream out(file);
            out << "wavelength_nm,value\n";
            for (int nm = 380; nm <= 720; nm += 2) {
                const double value = nm >= 650 && nm <= 664   ? 0.9
                                     : nm >= 494 && nm <= 508 ? oiii
                                                              : 0.0;
                out << nm << "," << value << "\n";
            }
        }
        starbench::CurveImportOptions options;
        options.identifier = "mcp_dual_band";
        (void)starbench::import_curve_file(file, options, true);
    };
    import(0.9);
    Image colour = starbench::app::test::linear_image(40, 30, 3, 5);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const int layered = fixture.open(fixture.write(colour, "layered.fits"));
    const int applied = fixture.open(fixture.write(colour, "applied.fits"));
    const QString process = QString::fromLatin1(starbench::dual_band_identifier);
    const QJsonObject parameters{{QStringLiteral("matrix"), QStringLiteral("filter_curve")},
                                 {QStringLiteral("camera"), QStringLiteral("colour")},
                                 {QStringLiteral("filter_curve"), QStringLiteral("mcp_dual_band")}};
    const starbench::Process& separation =
        *starbench::find_process(starbench::dual_band_identifier);

    // The layer keeps the curve as it was imported when it was added.
    fixture.success(QStringLiteral("add_adjustment_layer"),
                    apply_arguments(layered, process, parameters, QString()));
    ImageSession& session = fixture.session(layered);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::Layer& layer = session.document().layer(session.document().active_layer());
    REQUIRE(layer.parameters());
    const std::string kept = layer.parameters()->text("kept_curves");
    CHECK(kept.find("# kept for: filter_curve mcp_dual_band") != std::string::npos);
    const auto rendered = [&session] {
        starbench::Document copy = session.document();
        return copy.render();
    };
    const auto before = rendered();

    // Imported again: the layer keeps its pixels, with and without the render cache.
    import(0.3);
    CHECK(identical(*rendered(), *before));
    starbench::Document copy = session.document();
    copy.drop_render_cache();
    CHECK(identical(*copy.render(), *before));

    // apply_process settles the curve as it is imported at the call: the step keeps it.
    fixture.success(QStringLiteral("apply_process"), apply_arguments(applied, process, parameters));
    const auto& history = fixture.session(applied).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    const std::string step = history[0].process->parameter_set(separation).text("kept_curves");
    CHECK(step.find("# kept for: filter_curve mcp_dual_band") != std::string::npos);
    CHECK(step != kept);
}

TEST_CASE("mcp tools: broadband_star_colour keeps the imported curves of its step",
          "[app][mcp][star_colour][kept_curves]") {
    Fixture fixture("star_colour_kept");
    starbench::set_curve_folder(fixture.directory / "curves");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    const auto import = [&](int low, int high) {
        const auto file = fixture.directory / "mcp_red.csv";
        {
            std::ofstream out(file);
            out << "wavelength_nm,value\n";
            for (int nm = 380; nm <= 720; nm += 2) {
                out << nm << "," << (nm >= low && nm <= high ? 0.95 : 0.02) << "\n";
            }
        }
        starbench::CurveImportOptions options;
        options.identifier = "mcp_red";
        (void)starbench::import_curve_file(file, options, true);
    };
    import(580, 700);
    Image colour = starbench::app::test::linear_image(40, 30, 3, 5);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const int id = fixture.open(fixture.write(colour, "stars.fits"));
    const QString process = QStringLiteral("broadband_star_colour");
    // The colours measured in the image need no catalogue: the step can be computed again.
    const QJsonObject parameters{{QStringLiteral("colour_sources"), QStringLiteral("measured")},
                                 {QStringLiteral("target_camera"), QStringLiteral("mono")},
                                 {QStringLiteral("red_band"), QStringLiteral("mcp_red")}};
    const starbench::Process& star_colour = *starbench::find_process("broadband_star_colour");

    // apply_process settles the curve as it is imported at the call: the step keeps it.
    fixture.success(QStringLiteral("apply_process"), apply_arguments(id, process, parameters));
    const auto& history = fixture.session(id).document().history();
    REQUIRE(history.size() == 1);
    REQUIRE(history[0].process);
    const ParameterSet step = history[0].process->parameter_set(star_colour);
    CHECK(step.text("kept_curves").find("# kept for: red_band mcp_red") != std::string::npos);

    // The process cannot be an adjustment layer: it asks the star catalogue.
    const QString refused = fixture.failure(QStringLiteral("add_adjustment_layer"),
                                            apply_arguments(id, process, parameters, QString()));
    CHECK(refused.contains(QStringLiteral("cannot be an adjustment layer")));

    // A process icon of the step's settings names the curve and keeps none of it.
    const auto icon = fixture.window.add_process_icon(star_colour, step);
    const auto* entry = fixture.window.process_icons().icons().find(icon);
    REQUIRE(entry != nullptr);
    CHECK(entry->icon.parameters.text("kept_curves").empty());
    CHECK(entry->icon.parameters.choice("red_band") == "mcp_red");
}

TEST_CASE("mcp tools: match_fields corrects every field in a step of its own history",
          "[app][mcp][sky_mosaic]") {
    Fixture fixture("match_fields");
    const starbench::SkyPosition centre{201.4, 41.2};
    const starbench::SkyGrid grid{centre, 2.0, 0.0};
    const auto sky = starbench::test::truth_sky(centre, 0.2, 2500, 6.0, 3);
    auto tiles = starbench::test::grid_layout(2, 1, 160, 120, 40);
    tiles[0].gain = {0.9};
    tiles[0].background = {{0.01, 0.0, 0.0, 0.0, 0.0, 0.0}};
    std::vector<int> ids;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i].noise = 0.002;
        ids.push_back(
            fixture.open(fixture.write(starbench::test::render_grid_field(sky, grid, tiles[i]),
                                       ("Tile_" + std::to_string(i + 1) + ".fits").c_str())));
    }
    CHECK(fixture
              .failure(QStringLiteral("match_fields"),
                       {{QStringLiteral("images"), QJsonArray{ids[0]}}})
              .contains(QStringLiteral("two or more")));
    CHECK(fixture
              .failure(QStringLiteral("match_fields"),
                       {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}},
                        {QStringLiteral("background"), QStringLiteral("bumpy")}})
              .contains(QStringLiteral("constant, plane or curved")));

    const QJsonObject matched = fixture.success(
        QStringLiteral("match_fields"), {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}},
                                         {QStringLiteral("reference"), QStringLiteral("Tile_2")}});
    const QJsonArray fields = matched.value(QStringLiteral("fields")).toArray();
    REQUIRE(fields.size() == 2);
    CHECK_FALSE(matched.value(QStringLiteral("messages")).toArray().isEmpty());
    for (const QJsonValue& entry : fields) {
        const QJsonObject field = entry.toObject();
        const QJsonArray channels = field.value(QStringLiteral("channels")).toArray();
        REQUIRE(channels.size() == 1);
        const double gain = channels[0].toObject().value(QStringLiteral("gain")).toDouble();
        if (field.value(QStringLiteral("name")) == QStringLiteral("Tile_2")) {
            CHECK(field.value(QStringLiteral("reference")).toBool());
            CHECK(gain == 1.0);
        } else {
            CHECK_FALSE(field.value(QStringLiteral("reference")).toBool());
            CHECK(gain == Catch::Approx(1.0 / 0.9).epsilon(0.02));
        }
    }
    for (const int id : ids) {
        const auto& history = fixture.session(id).document().history();
        REQUIRE(history.size() == 1);
        CHECK(history[0]
                  .process->parameter_set(*starbench::find_process("field_match"))
                  .choice("solution") == "given");
    }
    CHECK(fixture.logged(QStringLiteral("matches Tile_1, Tile_2 as the fields of a mosaic")));

    // The catalogue as the reference asks the star catalogue: offline, without its stars stored,
    // the fields are not matched at all, not matched another way.
    starbench::app::CatalogueChoice offline;
    offline.online = starbench::app::OnlineCatalogueAccess::never;
    offline.local_folder = text_of(fixture.directory / "no_catalogue");
    starbench::app::store_catalogue_choice(fixture.settings.store, offline);
    const QString refused =
        fixture.failure(QStringLiteral("match_fields"),
                        {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}},
                         {QStringLiteral("reference"), QStringLiteral("catalogue")}});
    CHECK(refused.contains(QStringLiteral("catalogue")));
    for (const int id : ids) {
        CHECK(fixture.session(id).document().history().size() == 1);
    }
}

TEST_CASE("mcp tools: apply_process reads the images that a pixel_math expression names",
          "[app][mcp][pixel_math]") {
    Fixture fixture("pixel_math");
    const Image target = starbench::app::test::linear_image(40, 30, 1, 4);
    const Image other = starbench::app::test::linear_image(40, 30, 1, 5);
    const int id = fixture.open(fixture.write(target, "Ha.fits"));
    fixture.open(fixture.write(other, "O \"III\".fits"));
    const auto with = [&](const QString& expression) {
        QJsonObject arguments = apply_arguments(id, QStringLiteral("pixel_math"));
        arguments.insert(QStringLiteral("parameters"),
                         QJsonObject{{QStringLiteral("expression"), expression}});
        return arguments;
    };
    CHECK(fixture.failure(QStringLiteral("apply_process"), with(QStringLiteral("image(\"SII\")")))
              .contains(QStringLiteral("no open image is called \"SII\"")));
    CHECK(fixture.session(id).document().history().empty());
    fixture.success(QStringLiteral("apply_process"),
                    with(QStringLiteral("(v + image(\"O \"\"III\"\"\")) / 2")));
    REQUIRE(fixture.session(id).document().history().size() == 1);
    const Image& result = *fixture.session(id).image();
    for (std::size_t i = 0; i < result.samples().size(); i += 37) {
        CHECK(result.samples()[i] == static_cast<float>((static_cast<double>(target.samples()[i]) +
                                                         static_cast<double>(other.samples()[i])) /
                                                        2.0));
    }
}

TEST_CASE("mcp tools: a busy image refuses changes with the session's own message", "[app][mcp]") {
    Fixture fixture("busy");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(64, 48, 3), "b.fits"));
    ImageSession& session = fixture.session(id);
    const auto& stretch = starbench::app::test::process("arcsinh_stretch");
    QSignalSpy refused(&session, &ImageSession::step_refused);

    // A step of the user runs (the image is busy until its end reaches the GUI thread).
    QObject user;
    REQUIRE(session.apply(&user, stretch, stretch.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(session.busy());
    const QString applied = fixture.failure(QStringLiteral("apply_process"),
                                            apply_arguments(id, QStringLiteral("midtone_stretch")));
    REQUIRE(refused.count() >= 1);
    CHECK(applied == refused.last().at(1).toString());
    CHECK(applied.contains(QStringLiteral("busy")));
    CHECK(fixture.failure(QStringLiteral("undo"), image_arguments(id))
              .contains(QStringLiteral("busy")));
    CHECK(fixture.failure(QStringLiteral("redo"), image_arguments(id))
              .contains(QStringLiteral("busy")));
    CHECK(fixture
              .failure(QStringLiteral("save_image"),
                       image_arguments(id, {{QStringLiteral("path"),
                                             text_of(fixture.directory / "busy.fits")}}))
              .contains(QStringLiteral("busy")));
    CHECK(fixture
              .failure(QStringLiteral("close_image"),
                       image_arguments(id, {{QStringLiteral("discard_changes"), true}}))
              .contains(QStringLiteral("busy")));
    // Reading is fine meanwhile.
    CHECK(fixture.success(QStringLiteral("list_images"))
              .value(QStringLiteral("images"))
              .toArray()
              .first()
              .toObject()
              .value(QStringLiteral("busy")) == true);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history().size() == 1);
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "busy.fits"));
    CHECK(fixture.window.image_windows().size() == 1);
}

TEST_CASE("mcp tools: a call that is cancelled leaves the image unchanged", "[app][mcp]") {
    Fixture fixture("cancel");
    // Large enough that the step still runs when it is cancelled.
    const int id = fixture.open(
        fixture.write(starbench::app::test::linear_image(3000, 2000, 3), "large.fits"));
    ImageSession& session = fixture.session(id);
    const auto before = session.image();
    auto result = std::make_shared<std::optional<McpToolResult>>();
    const auto cancel = fixture.tools.call(
        QStringLiteral("apply_process"), apply_arguments(id, QStringLiteral("arcsinh_stretch")),
        fixture.client, [result](McpToolResult value) { *result = value; });
    REQUIRE(cancel);
    REQUIRE(session.busy());
    cancel();
    REQUIRE(wait_until([&] { return result->has_value(); }));
    CHECK((*result)->error);
    CHECK(Fixture::text(**result).contains(QStringLiteral("ancel")));
    CHECK(session.image() == before);
    CHECK(session.document().history().empty());
    // Cancelling after the end does nothing.
    cancel();
}

TEST_CASE("mcp tools: rename and duplicate images, and name them by name", "[app][mcp][names]") {
    Fixture fixture("names");
    const Image image = starbench::app::test::linear_image(40, 30, 3, 4);
    std::filesystem::create_directories(fixture.directory / "other");
    const int first = fixture.open(fixture.write(image, "a.fits"));
    const int second = fixture.open(fixture.write(image, "other/a.fits"));
    // Two files with one name: the second image gets a number.
    CHECK(fixture.session(first).name() == QStringLiteral("a"));
    CHECK(fixture.session(second).name() == QStringLiteral("a [2]"));
    const QJsonArray listed =
        fixture.success(QStringLiteral("list_images")).value(QStringLiteral("images")).toArray();
    REQUIRE(listed.size() == 2);
    CHECK(listed[1].toObject().value(QStringLiteral("name")) == QStringLiteral("a [2]"));
    // The file's name names no image when two open images have files of that name.
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("a.fits")}})
              .contains(QStringLiteral("the files of several open images have that name: 1 (a), "
                                       "2 (a [2])")));

    // Renaming: trimmed, not a step, not a change.
    ImageSession& session = fixture.session(first);
    const QJsonObject renamed = fixture.success(
        QStringLiteral("rename_image"),
        image_arguments(first, {{QStringLiteral("name"), QStringLiteral("  Galaxy ")}}));
    CHECK(renamed.value(QStringLiteral("name")) == QStringLiteral("Galaxy"));
    CHECK(session.name() == QStringLiteral("Galaxy"));
    CHECK(session.name_chosen());
    CHECK_FALSE(session.modified());
    CHECK(session.document().history().empty());
    CHECK(session.file_name() == QStringLiteral("a.fits"));
    CHECK(fixture.logged(QStringLiteral("Assistant tester renames a to Galaxy.")));
    const auto window_of = [&](const ImageSession& wanted) {
        for (starbench::app::ImageWindow* window : fixture.window.image_windows()) {
            if (&window->session() == &wanted) {
                return window;
            }
        }
        FAIL("no window");
        return static_cast<starbench::app::ImageWindow*>(nullptr);
    };
    CHECK(window_of(session)->windowTitle().startsWith(QStringLiteral("Galaxy")));

    // Every tool takes the image by its name, without regard to case.
    const QJsonObject statistics = fixture.success(
        QStringLiteral("image_statistics"), {{QStringLiteral("image"), QStringLiteral("gALAXY")}});
    CHECK(statistics.value(QStringLiteral("exact")) == true);
    fixture.success(QStringLiteral("rename_image"),
                    {{QStringLiteral("image"), QStringLiteral("galaxy")},
                     {QStringLiteral("name"), QStringLiteral("M31")}});
    CHECK(session.name() == QStringLiteral("M31"));
    CHECK(fixture
              .failure(QStringLiteral("image_statistics"),
                       {{QStringLiteral("image"), QStringLiteral("Galaxy")}})
              .contains(QStringLiteral("the open images are 1 (M31), 2 (a [2])")));

    // Refused names: taken (also in another case), empty, with a line break.
    CHECK(fixture
              .failure(QStringLiteral("rename_image"),
                       image_arguments(first, {{QStringLiteral("name"), QStringLiteral("A [2]")}}))
              .contains(QStringLiteral("Another open image is called A [2]")));
    CHECK(fixture
              .failure(QStringLiteral("rename_image"),
                       image_arguments(first, {{QStringLiteral("name"), QStringLiteral("   ")}}))
              .contains(QStringLiteral("empty")));
    CHECK(fixture
              .failure(QStringLiteral("rename_image"),
                       image_arguments(first, {{QStringLiteral("name"), QStringLiteral("a\nb")}}))
              .contains(QStringLiteral("M31 was not renamed")));
    CHECK(session.name() == QStringLiteral("M31"));
    // Its own name in another case is no clash.
    fixture.success(QStringLiteral("rename_image"),
                    image_arguments(first, {{QStringLiteral("name"), QStringLiteral("m31")}}));
    CHECK(session.name() == QStringLiteral("m31"));

    // A layer and a selection, then a copy.
    fixture.success(QStringLiteral("add_group"), image_arguments(first));
    fixture.success(QStringLiteral("select_shape"),
                    image_arguments(first, {{QStringLiteral("shape"), QStringLiteral("rectangle")},
                                            {QStringLiteral("left"), 4},
                                            {QStringLiteral("top"), 5},
                                            {QStringLiteral("width"), 20},
                                            {QStringLiteral("height"), 10}}));
    const QJsonObject copied = fixture.success(QStringLiteral("duplicate_image"),
                                               {{QStringLiteral("image"), QStringLiteral("M31")}});
    const int copy = copied.value(QStringLiteral("id")).toInt();
    CHECK(copy == 3);
    CHECK(copied.value(QStringLiteral("name")) == QStringLiteral("m31 copy"));
    CHECK(copied.value(QStringLiteral("path")).isNull());
    CHECK(copied.value(QStringLiteral("modified")) == true);
    CHECK(copied.value(QStringLiteral("active")) == true);
    CHECK(copied.value(QStringLiteral("copied_from")) == QStringLiteral("m31"));
    CHECK(copied.value(QStringLiteral("opened_images")).toArray() ==
          QJsonArray{QJsonObject{{QStringLiteral("id"), copy},
                                 {QStringLiteral("name"), QStringLiteral("m31 copy")}}});
    CHECK(fixture.logged(QStringLiteral("Assistant tester makes a copy of m31.")));
    ImageSession& duplicate = fixture.session(copy);
    CHECK(identical(*duplicate.image(), *session.image()));
    CHECK(duplicate.document().selection().has_value());
    const QJsonObject history = fixture.success(QStringLiteral("history"), image_arguments(copy));
    CHECK(history.value(QStringLiteral("start")) == QStringLiteral("Copy of m31"));
    CHECK(history.value(QStringLiteral("steps")).toArray().isEmpty());
    CHECK(fixture.success(QStringLiteral("history"), image_arguments(first))
              .value(QStringLiteral("start")) == QStringLiteral("Opened"));
    const auto layers_of = [&](int id) {
        return fixture.success(QStringLiteral("list_layers"), image_arguments(id))
            .value(QStringLiteral("layers"));
    };
    CHECK(layers_of(copy) == layers_of(first));

    // A second copy gets a number; a change to a copy leaves the original alone.
    CHECK(fixture.success(QStringLiteral("duplicate_image"), image_arguments(first))
              .value(QStringLiteral("name")) == QStringLiteral("m31 copy [2]"));
    const Image before = *session.image();
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(copy, QStringLiteral("arcsinh_stretch")));
    CHECK(identical(*session.image(), before));
    CHECK_FALSE(identical(*duplicate.image(), before));

    // Saved, a copy takes the name of its file.
    const auto target = fixture.directory / "copy.xisf";
    fixture.success(QStringLiteral("save_image"),
                    image_arguments(copy, {{QStringLiteral("path"), text_of(target)}}));
    CHECK(duplicate.name() == QStringLiteral("copy"));
    CHECK_FALSE(duplicate.modified());
    // Renamed, an image keeps the name it was given when it is saved under another file name,
    // the copy and the image opened from a file alike.
    fixture.success(QStringLiteral("rename_image"),
                    image_arguments(copy, {{QStringLiteral("name"), QStringLiteral("SHO2")}}));
    fixture.success(QStringLiteral("save_image"),
                    image_arguments(copy, {{QStringLiteral("path"),
                                            text_of(fixture.directory / "starless_v1.xisf")}}));
    CHECK(duplicate.name() == QStringLiteral("SHO2"));
    fixture.success(QStringLiteral("save_image"),
                    image_arguments(first, {{QStringLiteral("path"),
                                             text_of(fixture.directory / "first_v2.xisf")}}));
    CHECK(session.name() == QStringLiteral("m31"));
    CHECK(fixture.failure(QStringLiteral("duplicate_image"), image_arguments(9))
              .contains(QStringLiteral("no image 9")));
}

TEST_CASE("mcp tools: duplicate_image with history takes the steps along", "[app][mcp][names]") {
    Fixture fixture("duplicate_history");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(50, 40, 3), "h.fits"));
    ImageSession& session = fixture.session(id);
    const Image original = *session.image();
    for (double midtone : {0.3, 0.2, 0.1}) {
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("midtone_stretch"),
                                        QJsonObject{{QStringLiteral("midtone"), midtone}}));
    }
    fixture.success(QStringLiteral("undo"), image_arguments(id));

    // The parameter is described, false by default.
    QJsonObject schema;
    for (const QJsonValue& tool : fixture.tools.definitions()) {
        if (tool.toObject().value(QStringLiteral("name")) == QStringLiteral("duplicate_image")) {
            schema = tool.toObject().value(QStringLiteral("inputSchema")).toObject();
        }
    }
    const QJsonObject parameter = schema.value(QStringLiteral("properties"))
                                      .toObject()
                                      .value(QStringLiteral("history"))
                                      .toObject();
    CHECK(parameter.value(QStringLiteral("type")) == QStringLiteral("boolean"));
    CHECK(parameter.value(QStringLiteral("default")) == false);

    const McpToolResult copied =
        fixture.call(QStringLiteral("duplicate_image"),
                     image_arguments(id, {{QStringLiteral("history"), true}}));
    REQUIRE_FALSE(copied.error);
    const QJsonObject copy = copied.structured.toObject();
    const int copy_id = copy.value(QStringLiteral("id")).toInt();
    CHECK(Fixture::summary(copied) ==
          QStringLiteral("Made a copy of h with its history. Opened image 2 (h copy)."));
    CHECK(copy.value(QStringLiteral("history_copied")) == true);
    CHECK(copy.value(QStringLiteral("copied_from")) == QStringLiteral("h"));
    CHECK(copy.value(QStringLiteral("history_steps")) == 3);
    CHECK(copy.value(QStringLiteral("history_position")) == 2);
    CHECK(copy.value(QStringLiteral("can_redo")) == true);
    CHECK(fixture.logged(QStringLiteral("Assistant tester makes a copy of h with its history.")));
    const QJsonObject history =
        fixture.success(QStringLiteral("history"), image_arguments(copy_id));
    CHECK(history.value(QStringLiteral("start")) == QStringLiteral("Opened (history of h)"));
    CHECK(history.value(QStringLiteral("position")) == 2);
    CHECK(history.value(QStringLiteral("steps")).toArray().size() == 3);

    // Undo and redo in the copy; the original keeps its position.
    fixture.success(QStringLiteral("redo"), image_arguments(copy_id));
    fixture.success(QStringLiteral("undo"),
                    image_arguments(copy_id, {{QStringLiteral("count"), 3}}));
    CHECK(identical(*fixture.session(copy_id).image(), original));
    CHECK(session.document().history_position() == 2);

    // Without the parameter, or false: a copy without history.
    const QJsonObject plain =
        fixture.success(QStringLiteral("duplicate_image"),
                        image_arguments(id, {{QStringLiteral("history"), false}}));
    CHECK_FALSE(plain.contains(QStringLiteral("history_copied")));
    CHECK(plain.value(QStringLiteral("history_steps")) == 0);
    CHECK(fixture
              .success(QStringLiteral("history"),
                       image_arguments(plain.value(QStringLiteral("id")).toInt()))
              .value(QStringLiteral("start")) == QStringLiteral("Copy of h"));
    // Not a boolean: refused, nothing opened.
    const std::size_t open = fixture.window.image_windows().size();
    CHECK(fixture
              .failure(QStringLiteral("duplicate_image"),
                       image_arguments(id, {{QStringLiteral("history"), QStringLiteral("yes")}}))
              .contains(QStringLiteral("history")));
    CHECK(fixture.window.image_windows().size() == open);
}

TEST_CASE("mcp tools: history, undo and redo by count", "[app][mcp]") {
    Fixture fixture("history");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(50, 40, 3), "h.fits"));
    ImageSession& session = fixture.session(id);
    const Image original = *session.image();
    for (double midtone : {0.3, 0.2, 0.1}) {
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("midtone_stretch"),
                                        QJsonObject{{QStringLiteral("midtone"), midtone}}));
    }
    const Image last = *session.image();
    fixture.success(QStringLiteral("undo"), image_arguments(id, {{QStringLiteral("count"), 2}}));
    const Image first = *session.image();
    fixture.success(QStringLiteral("redo"), image_arguments(id, {{QStringLiteral("count"), 2}}));
    CHECK(identical(*session.image(), last));
    QJsonObject history = fixture.success(QStringLiteral("history"), image_arguments(id));
    CHECK(history.value(QStringLiteral("position")) == 3);
    QJsonArray steps = history.value(QStringLiteral("steps")).toArray();
    REQUIRE(steps.size() == 3);
    CHECK(steps[0].toObject().value(QStringLiteral("process")) ==
          QStringLiteral("midtone_stretch"));
    CHECK(steps[0].toObject().value(QStringLiteral("kind")) == QStringLiteral("process"));
    CHECK(steps[1]
              .toObject()
              .value(QStringLiteral("parameters"))
              .toObject()
              .value(QStringLiteral("midtone")) == 0.2);
    CHECK(steps[2].toObject().value(QStringLiteral("applied")) == true);
    CHECK(history.contains(QStringLiteral("undo")));

    QJsonObject moved = fixture.success(QStringLiteral("undo"),
                                        image_arguments(id, {{QStringLiteral("count"), 2}}));
    CHECK(moved.value(QStringLiteral("steps")) == 2);
    CHECK(moved.value(QStringLiteral("history_position")) == 1);
    // One move straight to the state two steps back, with one message, and exactly the image
    // two undos give.
    const QJsonArray messages = moved.value(QStringLiteral("messages")).toArray();
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].toString().contains(QStringLiteral("went back 2 steps")));
    CHECK(identical(*session.image(), first));
    steps = fixture.success(QStringLiteral("history"), image_arguments(id))
                .value(QStringLiteral("steps"))
                .toArray();
    CHECK(steps[0].toObject().value(QStringLiteral("applied")) == true);
    CHECK(steps[1].toObject().value(QStringLiteral("applied")) == false);

    // More than can be redone: the steps that could be are, and the call says where it stopped.
    const McpToolResult redone =
        fixture.call(QStringLiteral("redo"), image_arguments(id, {{QStringLiteral("count"), 5}}));
    CHECK(redone.error);
    CHECK(redone.structured.toObject().value(QStringLiteral("steps")) == 2);
    CHECK(redone.structured.toObject().value(QStringLiteral("history_position")) == 3);
    CHECK(identical(*session.image(), last));

    fixture.success(QStringLiteral("undo"), image_arguments(id, {{QStringLiteral("count"), 3}}));
    CHECK(identical(*session.image(), original));
    const McpToolResult nothing = fixture.call(QStringLiteral("undo"), image_arguments(id));
    CHECK(nothing.error);
    CHECK(nothing.structured.toObject().value(QStringLiteral("steps")) == 0);

    CHECK(
        fixture.failure(QStringLiteral("undo"), image_arguments(id, {{QStringLiteral("count"), 0}}))
            .contains(QStringLiteral("from 1 to 100")));
    CHECK(
        fixture
            .failure(QStringLiteral("redo"), image_arguments(id, {{QStringLiteral("count"), 101}}))
            .contains(QStringLiteral("from 1 to 100")));

    // A new step after undo drops what was undone.
    fixture.success(QStringLiteral("redo"), image_arguments(id));
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("arcsinh_stretch")));
    history = fixture.success(QStringLiteral("history"), image_arguments(id));
    CHECK(history.value(QStringLiteral("steps")).toArray().size() == 2);
    CHECK_FALSE(history.contains(QStringLiteral("redo")));
    CHECK(fixture.logged(QStringLiteral("Assistant tester redoes 5 step(s) in h.")));
}

TEST_CASE("mcp tools: saving never replaces a file unless asked to", "[app][mcp]") {
    Fixture fixture("save");
    const Image image = starbench::app::test::linear_image(48, 32, 3);
    const int id = fixture.open(fixture.write(image, "s.fits"));
    ImageSession& session = fixture.session(id);
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("arcsinh_stretch")));
    REQUIRE(session.modified());
    const Image changed = *session.image();

    const auto save = [&](const std::filesystem::path& path, QJsonObject more = {}) {
        more.insert(QStringLiteral("path"), text_of(path));
        return fixture.call(QStringLiteral("save_image"), image_arguments(id, more));
    };
    const auto target = fixture.directory / "out.xisf";
    const McpToolResult saved = save(target);
    INFO(Fixture::text(saved).toStdString());
    REQUIRE_FALSE(saved.error);
    CHECK(saved.structured.toObject().value(QStringLiteral("format")) == QStringLiteral("XISF"));
    CHECK(saved.structured.toObject().value(QStringLiteral("sample_format")) ==
          QStringLiteral("float32"));
    CHECK(identical(starbench::load_image(target), changed));
    // Like Save As: the image now belongs to the file and has no unsaved changes.
    CHECK_FALSE(session.modified());
    CHECK(session.name() == QStringLiteral("out"));
    CHECK(fixture.logged(QStringLiteral("Assistant tester saves ")));

    // An existing file stays as it is.
    const auto written = std::filesystem::last_write_time(target);
    const QString refusal = Fixture::text(save(target));
    CHECK(refusal.contains(QStringLiteral("overwrite")));
    // Parenthesised: libc++ stores file_time_type in __int128, which Catch2 cannot print.
    CHECK((std::filesystem::last_write_time(target) == written));
    CHECK(identical(starbench::load_image(target), changed));
    // Unless the call says so.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    const McpToolResult replaced = save(target, {{QStringLiteral("overwrite"), true}});
    REQUIRE_FALSE(replaced.error);
    CHECK(identical(starbench::load_image(target), image));
    CHECK(fixture.logged(QStringLiteral("replacing the existing file")));
    CHECK_FALSE(starbench::inspect_image_header(target).xisf_checksums);

    // Checksums, for XISF only.
    const auto checked = fixture.directory / "checked.xisf";
    REQUIRE_FALSE(save(checked, {{QStringLiteral("checksums"), true}}).error);
    CHECK(starbench::inspect_image_header(checked).xisf_checksums);
    CHECK(Fixture::text(
              save(fixture.directory / "checked.fits", {{QStringLiteral("checksums"), true}}))
              .contains(QStringLiteral("checksums is for .xisf files only")));

    // Integer samples.
    const auto sixteen = fixture.directory / "sixteen.tif";
    const McpToolResult integer =
        save(sixteen, {{QStringLiteral("sample_format"), QStringLiteral("uint16")}});
    INFO(Fixture::text(integer).toStdString());
    CHECK_FALSE(integer.error);
    CHECK(std::filesystem::exists(sixteen));

    // Paths that are refused before anything is written.
    CHECK(Fixture::text(fixture.call(QStringLiteral("save_image"),
                                     image_arguments(id, {{QStringLiteral("path"),
                                                           QStringLiteral("relative.fits")}})))
              .contains(QStringLiteral("absolute")));
    CHECK(Fixture::text(save(fixture.directory / "missing" / "x.fits"))
              .contains(QStringLiteral("does not exist")));
    CHECK(Fixture::text(save(fixture.directory / "picture.bmp"))
              .contains(QStringLiteral("extension")));
    CHECK(Fixture::text(save(fixture.directory / "noextension"))
              .contains(QStringLiteral("extension")));
    std::filesystem::create_directories(fixture.directory / "folder.fits");
    CHECK(Fixture::text(
              save(fixture.directory / "folder.fits", {{QStringLiteral("overwrite"), true}}))
              .contains(QStringLiteral("not a file")));
    CHECK(Fixture::text(save(fixture.directory / "x.fits",
                             {{QStringLiteral("sample_format"), QStringLiteral("int7")}}))
              .contains(QStringLiteral("sample_format")));
    CHECK(Fixture::text(save(fixture.directory / "x.fits",
                             {{QStringLiteral("overwrite"), QStringLiteral("yes")}}))
              .contains(QStringLiteral("true or false")));
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "x.fits"));
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "picture.bmp"));
}

TEST_CASE("mcp tools: save_image names what is lost and keeps files of several images",
          "[app][mcp][saving_losses]") {
    Fixture fixture("saving_losses");
    Image image = starbench::app::test::linear_image(48, 32, 1);
    image.metadata().keywords.push_back({"OBSERVER", std::string("A. Nobody"), ""});
    const int id = fixture.open(fixture.write(image, "s.fits"));
    const auto save = [&](const std::filesystem::path& path, QJsonObject more = {}) {
        more.insert(QStringLiteral("path"), text_of(path));
        return fixture.call(QStringLiteral("save_image"), image_arguments(id, more));
    };
    const QJsonObject overwrite{{QStringLiteral("overwrite"), true}};
    const auto notes = [](const McpToolResult& result) {
        INFO(Fixture::text(result).toStdString());
        REQUIRE_FALSE(result.error);
        return result.structured.toObject().value(QStringLiteral("notes")).toArray();
    };

    // The result names the loss with every save, not only the first.
    if (starbench::format_available(starbench::FileFormat::tiff)) {
        for (int i = 0; i < 2; ++i) {
            const QJsonArray said = notes(save(fixture.directory / "s.tif", overwrite));
            REQUIRE(said.size() == 1);
            CHECK(said.at(0).toString().contains(QStringLiteral("TIFF does not hold")));
            CHECK(said.at(0).toString().contains(QStringLiteral("FITS")));
        }
    }
    CHECK_FALSE(
        save(fixture.directory / "t.fits").structured.toObject().contains(QStringLiteral("notes")));

    // A file of two images is never replaced, with overwrite either, by an export neither.
    starbench::test::FitsBuilder fits;
    for (const std::string_view first :
         {"SIMPLE  =                    T", "XTENSION= 'IMAGE   '"}) {
        fits.record(first)
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                    2")
            .record("NAXIS2  =                    1")
            .end_header();
        fits.u8(0).u8(255).end_data();
    }
    for (const char* name : {"two.fits", "two.png"}) {
        CAPTURE(name);
        const auto two = fixture.directory / name;
        fits.write(two);
        // Neither refusal recommends overwrite, which would not help.
        for (const QJsonObject& more : {QJsonObject{}, overwrite}) {
            const McpToolResult refused = save(two, more);
            CHECK(refused.error);
            CHECK(Fixture::text(refused).contains(QStringLiteral("2 images")));
            CHECK_FALSE(Fixture::text(refused).contains(QStringLiteral("overwrite")));
        }
        CHECK(starbench::test::read_file(two) == fits.bytes());
    }
}

TEST_CASE("mcp tools: a project read in part or as its picture says so",
          "[app][mcp][project][saving_losses]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("project_in_part");
    const auto path = fixture.directory / "work.xisf";
    starbench::Document document(starbench::app::test::linear_image(48, 32, 3));
    document.add_pixel_layer(starbench::app::test::linear_image(48, 32, 3, 2), "Stars", 1);
    starbench::save_project(document, document.flattened_image(), path);
    std::string bytes = starbench::test::read_file(path);
    const bool damaged = GENERATE(false, true);
    CAPTURE(damaged);
    if (damaged) {
        const auto layer = bytes.find("<sb:Layer ");
        REQUIRE(layer != std::string::npos);
        const auto at = bytes.find("attachment:", layer);
        REQUIRE(at != std::string::npos);
        bytes.replace(std::stoull(bytes.substr(at + 11)), 16, 16, '\xff');
    } else {
        const auto at = bytes.find(R"(format="1.1")");
        REQUIRE(at != std::string::npos);
        bytes.replace(at, 12, R"(format="1.9")");
    }
    starbench::test::write_file(path, bytes);
    const QString named =
        damaged ? QStringLiteral("could not be read") : QStringLiteral("newer Starbench");

    const McpToolResult opened =
        fixture.call(QStringLiteral("open_image"), {{QStringLiteral("path"), text_of(path)}});
    INFO(Fixture::text(opened).toStdString());
    REQUIRE_FALSE(opened.error);
    CHECK(Fixture::summary(opened).contains(named));
    const QJsonObject info = opened.structured.toObject();
    CHECK(info.value(QStringLiteral("file")) ==
          (damaged ? QStringLiteral("project_opened_as_picture") : QStringLiteral("project")));
    CHECK(info.value(QStringLiteral("file_not_read")).toString().contains(named));

    // Saving over it needs overwrite, and the refusal says what that would lose.
    const int id = info.value(QStringLiteral("id")).toInt();
    const QString refusal =
        fixture.failure(QStringLiteral("save_image"),
                        image_arguments(id, {{QStringLiteral("path"), text_of(path)}}));
    CHECK(refusal.contains(QStringLiteral("overwrite")));
    CHECK(refusal.contains(damaged ? QStringLiteral("replaces its layers") : named));
    CHECK(starbench::test::read_file(path) == bytes);
    const QJsonObject saved = fixture.success(
        QStringLiteral("save_image"), image_arguments(id, {{QStringLiteral("path"), text_of(path)},
                                                           {QStringLiteral("project"), true},
                                                           {QStringLiteral("overwrite"), true}}));
    CHECK_FALSE(
        saved.value(QStringLiteral("image")).toObject().contains(QStringLiteral("file_not_read")));
}

TEST_CASE("mcp tools: only a project saves editable layers", "[app][mcp][layers]") {
    Fixture fixture("save_layers");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(48, 32, 3), "field.fits"));
    fixture.success(QStringLiteral("add_adjustment_layer"),
                    apply_arguments(id, QStringLiteral("invert"), {}, QString()));
    const auto adjustment = fixture.session(id).document().active_layer();
    fixture.success(
        QStringLiteral("change_layer"),
        image_arguments(id, {{QStringLiteral("layer"), static_cast<qint64>(adjustment)},
                             {QStringLiteral("action"), QStringLiteral("add_mask_showing_all")}}));
    for (int i = 0; i < 6; ++i) {
        fixture.success(QStringLiteral("add_group"), image_arguments(id));
    }
    fixture.success(QStringLiteral("select_shape"),
                    image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("rectangle")},
                                         {QStringLiteral("left"), 4},
                                         {QStringLiteral("top"), 5},
                                         {QStringLiteral("width"), 20},
                                         {QStringLiteral("height"), 10}}));
    const auto save = [&](const char* file, QJsonObject more = {}) {
        more.insert(QStringLiteral("path"), text_of(fixture.directory / file));
        return fixture.call(QStringLiteral("save_image"), image_arguments(id, more));
    };
    CHECK(save("bad.tif", {{QStringLiteral("project"), true}}).error);
    CHECK(save("bad.xisf", {{QStringLiteral("project"), true},
                            {QStringLiteral("sample_format"), QStringLiteral("uint16")}})
              .error);
    for (const auto& flat :
         {save("flat.tif"), save("flat.xisf", {{QStringLiteral("project"), false}})}) {
        REQUIRE_FALSE(flat.error);
        const auto result = flat.structured.toObject();
        CHECK(result.value(QStringLiteral("flattened_layers")) == 8);
        CHECK(result.value(QStringLiteral("image")).toObject().value(QStringLiteral("modified")) ==
              true);
    }
    CHECK_FALSE(starbench::is_project_file(fixture.directory / "flat.xisf"));
    CHECK(fixture.failure(QStringLiteral("close_image"), image_arguments(id))
              .contains(QStringLiteral("unsaved changes")));
    const auto saved = save("work.xisf");
    REQUIRE_FALSE(saved.error);
    CHECK_FALSE(saved.structured.toObject().contains(QStringLiteral("flattened_layers")));
    CHECK_FALSE(fixture.session(id).modified());
    fixture.success(QStringLiteral("close_image"), image_arguments(id));
    const int reopened = fixture.open(text_of(fixture.directory / "work.xisf"));
    const auto& document = fixture.session(reopened).document();
    REQUIRE(document.layer_count() == 8);
    CHECK(document.selection().has_value());
    CHECK(document.layer_at(1).mask() != nullptr);
    CHECK(document.layer_at(1).kind() == starbench::LayerKind::adjustment);
    CHECK(document.layer_at(1).process() == starbench::find_process("invert"));
}

TEST_CASE("mcp tools: save_image exports PNG and JPEG without changing the image",
          "[app][mcp][export]") {
    Fixture fixture("export");
    const Image image = starbench::app::test::linear_image(48, 32, 3);
    const QString file = fixture.write(image, "e.fits");
    const int id = fixture.open(file);
    ImageSession& session = fixture.session(id);
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("arcsinh_stretch")));
    REQUIRE(session.modified());
    const std::size_t history = session.document().history().size();
    const auto save = [&](const std::filesystem::path& path, QJsonObject more = {}) {
        more.insert(QStringLiteral("path"), text_of(path));
        return fixture.call(QStringLiteral("save_image"), image_arguments(id, more));
    };

    // PNG, 8 bits by default: the file of export_image, byte for byte; the image keeps its
    // file, name, unsaved changes and history.
    const auto png = fixture.directory / "e.png";
    const McpToolResult exported = save(png);
    INFO(Fixture::text(exported).toStdString());
    REQUIRE_FALSE(exported.error);
    CHECK(exported.structured.toObject().value(QStringLiteral("format")) == QStringLiteral("PNG"));
    CHECK(exported.structured.toObject().value(QStringLiteral("sample_format")) ==
          QStringLiteral("uint8"));
    CHECK(session.modified());
    CHECK(session.file_path() == file);
    CHECK(session.name() == QStringLiteral("e"));
    CHECK(session.document().history().size() == history);
    CHECK(fixture.logged(QStringLiteral("Assistant tester exports ")));
    const auto expected = fixture.directory / "expected.png";
    starbench::export_image(*session.image(), expected);
    CHECK(starbench::test::read_file(png) == starbench::test::read_file(expected));

    // JPEG with quality, longest side and the window's display stretch.
    fixture.window.active_image_window()->view().set_display_stretch(true);
    const auto jpeg = fixture.directory / "e.jpg";
    const McpToolResult small = save(jpeg, {{QStringLiteral("quality"), 80},
                                            {QStringLiteral("longest_side"), 24},
                                            {QStringLiteral("as_shown"), true}});
    INFO(Fixture::text(small).toStdString());
    REQUIRE_FALSE(small.error);
    CHECK(Fixture::text(small).contains(QStringLiteral("24 × 16 pixels")));
    starbench::ExportOptions options;
    options.jpeg_quality = 80;
    options.longest_side = 24;
    for (const auto& entry : fixture.workspace.images()) {
        if (entry.id == id) {
            options.transfers = entry.shown_transfers;
        }
    }
    const auto expected_jpeg = fixture.directory / "expected.jpg";
    starbench::export_image(*session.image(), expected_jpeg, options);
    CHECK(starbench::test::read_file(jpeg) == starbench::test::read_file(expected_jpeg));

    // Refused before anything is written.
    CHECK(Fixture::text(save(fixture.directory / "f.png",
                             {{QStringLiteral("sample_format"), QStringLiteral("float32")}}))
              .contains(QStringLiteral("uint8 or uint16")));
    CHECK(Fixture::text(save(fixture.directory / "f.png", {{QStringLiteral("quality"), 90}}))
              .contains(QStringLiteral("quality is for .jpg")));
    CHECK(Fixture::text(save(fixture.directory / "f.fits", {{QStringLiteral("as_shown"), true}}))
              .contains(QStringLiteral("for .png, .jpg and .jpeg files only")));
    CHECK(Fixture::text(save(png)).contains(QStringLiteral("overwrite")));
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "f.png"));
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "f.fits"));
    CHECK(session.modified());
}

TEST_CASE("mcp tools: closing an image with unsaved changes needs a flag", "[app][mcp]") {
    Fixture fixture("close");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(32, 32, 1), "c.fits"));
    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("arcsinh_stretch")));
    const QString refusal = fixture.failure(QStringLiteral("close_image"), image_arguments(id));
    CHECK(refusal.contains(QStringLiteral("unsaved changes")));
    CHECK(refusal.contains(QStringLiteral("discard_changes")));
    CHECK(fixture.window.image_windows().size() == 1);
    CHECK(fixture
              .failure(QStringLiteral("close_image"),
                       image_arguments(id, {{QStringLiteral("discard_changes"), false}}))
              .contains(QStringLiteral("unsaved changes")));

    // A picture of it in a file does not hold the step.
    fixture.success(
        QStringLiteral("save_image"),
        image_arguments(id, {{QStringLiteral("path"), text_of(fixture.directory / "saved.fits")}}));
    CHECK(fixture.failure(QStringLiteral("close_image"), image_arguments(id))
              .contains(QStringLiteral("Only the picture of saved is saved")));

    // The window's own question is not asked, and the user's choice about it stays.
    CHECK(fixture.window.confirms_discard());
    fixture.success(QStringLiteral("close_image"),
                    image_arguments(id, {{QStringLiteral("discard_changes"), true}}));
    CHECK(fixture.window.image_windows().empty());
    CHECK(fixture.window.confirms_discard());
    CHECK(fixture.logged(
        QStringLiteral("Assistant tester closes saved and discards its unsaved changes.")));
    CHECK(fixture.failure(QStringLiteral("close_image"), image_arguments(id))
              .contains(QStringLiteral("no image is open")));
}

TEST_CASE("mcp tools: render_view gives a PNG of the requested size", "[app][mcp]") {
    Fixture fixture("render");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(300, 200, 3), "r.fits"));
    const int mono =
        fixture.open(fixture.write(starbench::app::test::linear_image(90, 60, 1), "m.fits"));

    const auto render = [&](int image, QJsonObject more, int width, int height) {
        const McpToolResult result =
            fixture.call(QStringLiteral("render_view"), image_arguments(image, more));
        INFO(Fixture::text(result).toStdString());
        REQUIRE_FALSE(result.error);
        REQUIRE(result.content.size() == 2);
        const QJsonObject picture = result.content[0].toObject();
        CHECK(picture.value(QStringLiteral("type")) == QStringLiteral("image"));
        CHECK(picture.value(QStringLiteral("mimeType")) == QStringLiteral("image/png"));
        const QByteArray png =
            QByteArray::fromBase64(picture.value(QStringLiteral("data")).toString().toLatin1());
        CHECK(png.startsWith("\x89PNG\r\n\x1a\n"));
        const QImage decoded = QImage::fromData(png, "PNG");
        REQUIRE_FALSE(decoded.isNull());
        CHECK(decoded.width() == width);
        CHECK(decoded.height() == height);
        CHECK(result.structured.toObject().value(QStringLiteral("width")) == width);
        CHECK(result.structured.toObject().value(QStringLiteral("height")) == height);
        CHECK(result.structured.toObject().value(QStringLiteral("png_bytes")).toInteger() ==
              png.size());
        return decoded;
    };

    // The whole image, enlarged by a whole factor up to the size asked for.
    render(id, {}, 300 * 3, 200 * 3);
    // Reduced.
    render(id, {{QStringLiteral("max_size"), 100}}, 100, 67);
    render(id, {{QStringLiteral("max_size"), 16}}, 16, 11);
    // A region, enlarged at most 8 times.
    render(id,
           {{QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), 10},
                                                   {QStringLiteral("y"), 20},
                                                   {QStringLiteral("width"), 40},
                                                   {QStringLiteral("height"), 20}}},
            {QStringLiteral("max_size"), 200}},
           200, 100);
    render(id,
           {{QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), 299},
                                                   {QStringLiteral("y"), 199},
                                                   {QStringLiteral("width"), 1},
                                                   {QStringLiteral("height"), 1}}}},
           8, 8);
    render(mono, {{QStringLiteral("max_size"), 2048}}, 90 * 8, 60 * 8);
    // Without the display stretch, a linear image is dark.
    const QImage raw =
        render(id, {{QStringLiteral("display_stretch"), false}, {QStringLiteral("max_size"), 300}},
               300, 200);
    const QImage stretched = render(id, {{QStringLiteral("max_size"), 300}}, 300, 200);
    const auto brightness = [](const QImage& picture) {
        double sum = 0.0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                sum += qGray(picture.pixel(x, y));
            }
        }
        return sum / (picture.width() * picture.height());
    };
    CHECK(brightness(raw) * 4.0 < brightness(stretched));
    CHECK(fixture.logged(QStringLiteral("Assistant tester looks at r ")));

    // Limits.
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(id, {{QStringLiteral("max_size"), 4096}}))
              .contains(QStringLiteral("from 16 to 2048")));
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(id, {{QStringLiteral("max_size"), 8}}))
              .contains(QStringLiteral("from 16 to 2048")));
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(id, {{QStringLiteral("region"),
                                             QJsonObject{{QStringLiteral("x"), 290},
                                                         {QStringLiteral("y"), 0},
                                                         {QStringLiteral("width"), 20},
                                                         {QStringLiteral("height"), 20}}}}))
              .contains(QStringLiteral("beyond")));
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(
                           id, {{QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), 0}}}}))
              .contains(QStringLiteral("region")));
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(id, {{QStringLiteral("region"), 5}}))
              .contains(QStringLiteral("region")));
    // render_view does not change the image.
    CHECK(fixture.session(id).document().history().empty());
}

TEST_CASE("mcp tools: looking at an image after a crop and after its undo", "[app][mcp][size]") {
    Fixture fixture("crop");
    const Image image = starbench::app::test::linear_image(300, 200, 3, 21);
    const int id = fixture.open(fixture.write(image, "c.fits"));
    const auto& crop = starbench::app::test::process("crop");
    starbench::ParameterSet parameters = crop.default_parameters();
    parameters.set("left", std::int64_t{40});
    parameters.set("top", std::int64_t{30});
    parameters.set("width", std::int64_t{100});
    parameters.set("height", std::int64_t{50});
    const Image cropped = starbench::app::test::applied(image, crop, parameters);
    REQUIRE(cropped.width() == 100);

    // A rectangle beyond the image: the step fails with the process's own words.
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       apply_arguments(id, QStringLiteral("crop"),
                                       QJsonObject{{QStringLiteral("left"), 400}}))
              .contains(QStringLiteral("Crop: the image is 300 x 200 pixels, so Left (400) must "
                                       "be below its width, 300.")));
    CHECK(fixture.session(id).document().history().empty());

    const QJsonObject applied =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("crop"),
                                        QJsonObject{{QStringLiteral("left"), 40},
                                                    {QStringLiteral("top"), 30},
                                                    {QStringLiteral("width"), 100},
                                                    {QStringLiteral("height"), 50}}));
    CHECK(applied.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("The image is now 100 × 50 pixels; it was 300 × 200.")));

    // What the tools see is the image shown, in its own coordinates.
    const auto check_looks = [&](const Image& expected) {
        const auto width = static_cast<int>(expected.width());
        const auto height = static_cast<int>(expected.height());
        const QJsonArray channels =
            fixture.success(QStringLiteral("image_statistics"), image_arguments(id))
                .value(QStringLiteral("channels"))
                .toArray();
        const auto reference = starbench::image_statistics(expected);
        REQUIRE(channels.size() == 3);
        for (qsizetype c = 0; c < 3; ++c) {
            const QJsonObject channel = channels[c].toObject();
            CHECK(channel.value(QStringLiteral("finite_count")).toInteger() == width * height);
            CHECK(channel.value(QStringLiteral("mean")).toDouble() ==
                  reference[static_cast<std::size_t>(c)].mean);
            CHECK(channel.value(QStringLiteral("median")).toDouble() ==
                  reference[static_cast<std::size_t>(c)].median);
        }
        // The last pixel, and one beyond it.
        const QJsonArray values =
            fixture
                .success(QStringLiteral("get_sample_values"),
                         image_arguments(id, {{QStringLiteral("x"), width - 1},
                                              {QStringLiteral("y"), height - 1}}))
                .value(QStringLiteral("values"))
                .toArray();
        REQUIRE(values.size() == 3);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(values[static_cast<qsizetype>(c)].toArray()[0].toArray()[0].toDouble() ==
                  static_cast<double>(expected.at(expected.width() - 1, expected.height() - 1, c)));
        }
        CHECK(fixture
                  .failure(
                      QStringLiteral("get_sample_values"),
                      image_arguments(id, {{QStringLiteral("x"), width}, {QStringLiteral("y"), 0}}))
                  .contains(QStringLiteral("from 0 to %1").arg(width - 1)));
        // A region at the bottom right corner, and one past the right edge.
        const QJsonObject region =
            fixture.success(QStringLiteral("render_view"),
                            image_arguments(id, {{QStringLiteral("region"),
                                                  QJsonObject{{QStringLiteral("x"), width - 10},
                                                              {QStringLiteral("y"), height - 10},
                                                              {QStringLiteral("width"), 10},
                                                              {QStringLiteral("height"), 10}}},
                                                 {QStringLiteral("max_size"), 80}}));
        CHECK(region.value(QStringLiteral("width")) == 80);
        CHECK(region.value(QStringLiteral("height")) == 80);
        CHECK(fixture
                  .failure(QStringLiteral("render_view"),
                           image_arguments(id, {{QStringLiteral("region"),
                                                 QJsonObject{{QStringLiteral("x"), width - 5},
                                                             {QStringLiteral("y"), 0},
                                                             {QStringLiteral("width"), 10},
                                                             {QStringLiteral("height"), 10}}}}))
                  .contains(QStringLiteral("beyond")));
        // The whole image, at its own size.
        const QJsonObject whole = fixture.success(
            QStringLiteral("render_view"),
            image_arguments(id, {{QStringLiteral("max_size"), std::max(width, height)}}));
        CHECK(whole.value(QStringLiteral("width")) == width);
        CHECK(whole.value(QStringLiteral("height")) == height);
    };
    check_looks(cropped);
    CHECK(identical(*fixture.session(id).image(), cropped));

    fixture.success(QStringLiteral("undo"), image_arguments(id));
    check_looks(image);
    CHECK(identical(*fixture.session(id).image(), image));

    fixture.success(QStringLiteral("redo"), image_arguments(id));
    check_looks(cropped);
    CHECK(identical(*fixture.session(id).image(), cropped));
}

TEST_CASE("mcp tools: make, change, read and look at the selection", "[app][mcp][selection]") {
    Fixture fixture("selection");
    const Image image = starbench::app::test::linear_image(120, 90, 3, 6);
    const int id = fixture.open(fixture.write(image, "s.fits"));
    Image ramp(120, 90, 1);
    for (std::size_t y = 0; y < 90; ++y) {
        for (std::size_t x = 0; x < 120; ++x) {
            ramp.at(x, y, 0) = static_cast<float>(x) / 119.0F;
        }
    }
    const int mask = fixture.open(fixture.write(ramp, "mask.fits"));
    ImageSession& session = fixture.session(id);
    const auto info_of = [&](int which) {
        for (const QJsonValue& entry : fixture.success(QStringLiteral("list_images"))
                                           .value(QStringLiteral("images"))
                                           .toArray()) {
            if (entry.toObject().value(QStringLiteral("id")) == which) {
                return entry.toObject();
            }
        }
        FAIL("no image " << which);
        return QJsonObject{};
    };

    // Without a selection: null in the image's information; nothing to show or change.
    CHECK(info_of(id).value(QStringLiteral("selection")) == QJsonValue::Null);
    CHECK(fixture
              .failure(QStringLiteral("render_view"),
                       image_arguments(id, {{QStringLiteral("selection"), QStringLiteral("tint")}}))
              .contains(QStringLiteral("has no selection")));
    CHECK(fixture
              .failure(QStringLiteral("change_selection"),
                       image_arguments(id, {{QStringLiteral("action"), QStringLiteral("invert")}}))
              .contains(QStringLiteral("has no selection")));

    // A process that does not make a selection, and a wrong combination, are refused.
    CHECK(fixture
              .failure(QStringLiteral("make_selection"),
                       apply_arguments(id, QStringLiteral("gaussian_blur")))
              .contains(QStringLiteral("does not make a selection")));
    QJsonObject wrong = apply_arguments(id, QStringLiteral("star_selection"));
    wrong.insert(QStringLiteral("combination"), QStringLiteral("xor"));
    CHECK(fixture.failure(QStringLiteral("make_selection"), wrong)
              .contains(QStringLiteral("combination must be")));

    // The star selection, as the Selection menu makes it.
    const auto& stars = starbench::app::test::process("star_selection");
    const QJsonObject made = fixture.success(
        QStringLiteral("make_selection"),
        apply_arguments(id, QStringLiteral("star_selection"), {{QStringLiteral("growth"), 1.0}}));
    CHECK(made.value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), false}});
    starbench::ParameterSet parameters = stars.default_parameters();
    parameters.set("growth", 1.0);
    REQUIRE(session.document().selection().has_value());
    CHECK(identical(*session.document().selection()->image(),
                    starbench::app::test::applied(image, stars, parameters)));
    CHECK(identical(*session.image(), image));
    CHECK(session.document().history().back().description == "Select with Star Selection");

    // Looking at it: the tint changes the picture, the selection alone is its weights as grey.
    const auto picture = [&](const QString& selection) {
        const McpToolResult result =
            fixture.call(QStringLiteral("render_view"),
                         image_arguments(id, {{QStringLiteral("selection"), selection},
                                              {QStringLiteral("display_stretch"), false}}));
        REQUIRE_FALSE(result.error);
        CHECK(result.structured.toObject().value(QStringLiteral("selection")) == selection);
        return QImage::fromData(
            QByteArray::fromBase64(
                result.content[0].toObject().value(QStringLiteral("data")).toString().toLatin1()),
            "PNG");
    };
    const QImage plain = picture(QStringLiteral("none"));
    const QImage tinted = picture(QStringLiteral("tint"));
    const QImage only = picture(QStringLiteral("only"));
    REQUIRE(plain.size() == tinted.size());
    CHECK(plain != tinted);
    // Enlarged by a whole factor: each picture pixel shows one weight.
    const Image& weights = *session.document().selection()->image();
    const int factor = only.width() / 120;
    REQUIRE(factor >= 1);
    REQUIRE(only.width() == 120 * factor);
    for (int j = 0; j < only.height(); j += 5) {
        for (int i = 0; i < only.width(); i += 5) {
            const QRgb pixel = only.pixel(i, j);
            const double expected = std::floor(
                static_cast<double>(weights.at(static_cast<std::size_t>(i / factor),
                                               static_cast<std::size_t>(j / factor), 0)) *
                    255.0 +
                0.5);
            REQUIRE(qRed(pixel) == static_cast<int>(expected));
            REQUIRE(qGreen(pixel) == qRed(pixel));
            REQUIRE(qBlue(pixel) == qRed(pixel));
        }
    }

    // Changes: invert, disable, enable, feather, grow, shrink; checked arguments.
    const auto change = [&](const QString& action, QJsonObject more = {}) {
        more.insert(QStringLiteral("action"), action);
        return fixture.success(QStringLiteral("change_selection"), image_arguments(id, more));
    };
    CHECK(change(QStringLiteral("invert")).value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), true}});
    CHECK(change(QStringLiteral("disable")).value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), false}, {QStringLiteral("inverted"), true}});
    CHECK(fixture
              .failure(QStringLiteral("change_selection"),
                       image_arguments(id, {{QStringLiteral("action"), QStringLiteral("disable")}}))
              .contains(QStringLiteral("off already")));
    change(QStringLiteral("enable"));
    CHECK(fixture
              .failure(QStringLiteral("change_selection"),
                       image_arguments(id, {{QStringLiteral("action"), QStringLiteral("feather")},
                                            {QStringLiteral("radius"), 0.1}}))
              .contains(QStringLiteral("radius")));
    CHECK(fixture
              .failure(QStringLiteral("change_selection"),
                       image_arguments(id, {{QStringLiteral("action"), QStringLiteral("invert")},
                                            {QStringLiteral("radius"), 2.0}}))
              .contains(QStringLiteral("radius belongs")));
    CHECK(fixture
              .failure(QStringLiteral("change_selection"),
                       image_arguments(id, {{QStringLiteral("action"), QStringLiteral("blur")}}))
              .contains(QStringLiteral("action must be")));
    change(QStringLiteral("feather"), {{QStringLiteral("radius"), 2.0}});
    change(QStringLiteral("grow"), {{QStringLiteral("radius"), 1.5}});
    const QJsonObject shrunk = change(QStringLiteral("shrink"), {{QStringLiteral("radius"), 1.0}});
    CHECK(shrunk.value(QStringLiteral("history_position")) == 7);

    starbench::Document engine(image);
    engine.select(stars, parameters, starbench::SelectionCombination::replace);
    engine.invert_selection();
    engine.set_selection_enabled(false);
    engine.set_selection_enabled(true);
    engine.feather_selection(2.0);
    engine.grow_selection(1.5);
    engine.shrink_selection(1.0);
    CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));
    // Feathering reaches a radius of 5000 pixels; growing and shrinking stop at 100.
    for (const double radius : {101.0, 5000.0}) {
        CAPTURE(radius);
        change(QStringLiteral("feather"), {{QStringLiteral("radius"), radius}});
        engine.feather_selection(radius);
        CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));
    }
    for (const auto& [action, radius] :
         {std::pair{QStringLiteral("feather"), 5000.5}, std::pair{QStringLiteral("grow"), 100.5},
          std::pair{QStringLiteral("shrink"), 100.5}}) {
        CAPTURE(action.toStdString());
        CHECK(fixture
                  .failure(QStringLiteral("change_selection"),
                           image_arguments(id, {{QStringLiteral("action"), action},
                                                {QStringLiteral("radius"), radius}}))
                  .contains(QStringLiteral("radius")));
    }
    // Undone through the tool, so that what follows starts from the shrunk selection.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    engine.undo();
    engine.undo();
    CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));

    // From another image of the same size, then cleared; undo through the tool.
    const QJsonObject from =
        change(QStringLiteral("from_image"), {{QStringLiteral("source"), mask}});
    CHECK(from.value(QStringLiteral("message")).toString().contains(QStringLiteral("mask")));
    CHECK(identical(*session.document().selection()->image(), starbench::grey_weights(ramp)));
    CHECK(session.document().history().back().description == "Set the selection from 'mask'");
    CHECK(change(QStringLiteral("clear")).value(QStringLiteral("selection")) == QJsonValue::Null);
    CHECK_FALSE(session.document().selection().has_value());
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(info_of(id).value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), false}});
    // The history names the new step kinds.
    QStringList kinds;
    for (const QJsonValue& step : fixture.success(QStringLiteral("history"), image_arguments(id))
                                      .value(QStringLiteral("steps"))
                                      .toArray()) {
        kinds << step.toObject().value(QStringLiteral("kind")).toString();
    }
    CHECK(kinds.contains(QStringLiteral("select_by_process")));
    CHECK(kinds.contains(QStringLiteral("process_on_selection")));
    CHECK(kinds.contains(QStringLiteral("switch_selection")));
    CHECK(fixture.logged(QStringLiteral("changes the selection of s: invert")));
}

TEST_CASE("mcp tools: select_shape makes rectangle, ellipse and polygon selections",
          "[app][mcp][selection]") {
    using starbench::SelectionCombination;
    using starbench::SelectionShape;
    Fixture fixture("select_shape");
    const Image image = starbench::app::test::linear_image(120, 90, 3, 7);
    const int id = fixture.open(fixture.write(image, "s.fits"));
    ImageSession& session = fixture.session(id);
    starbench::Document engine(image);
    const auto box = [&](const QString& shape, double left, double top, double width, double height,
                         QJsonObject more = {}) {
        more.insert(QStringLiteral("shape"), shape);
        more.insert(QStringLiteral("left"), left);
        more.insert(QStringLiteral("top"), top);
        more.insert(QStringLiteral("width"), width);
        more.insert(QStringLiteral("height"), height);
        return image_arguments(id, more);
    };
    const auto same = [&] {
        REQUIRE(session.document().selection().has_value());
        REQUIRE(engine.selection().has_value());
        return identical(*session.document().selection()->image(), *engine.selection()->image());
    };

    // A rectangle with fractional edges replaces the (missing) selection.
    const QJsonObject rectangle = fixture.success(
        QStringLiteral("select_shape"), box(QStringLiteral("rectangle"), 10.25, 20.5, 40, 30.75));
    CHECK(rectangle.value(QStringLiteral("shape")) == QStringLiteral("rectangle"));
    CHECK(rectangle.value(QStringLiteral("history_position")) == 1);
    CHECK(rectangle.value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), false}});
    engine.select_shape(SelectionShape::rectangle(10.25, 20.5, 50.25, 51.25), 0.0,
                        SelectionCombination::replace);
    CHECK(same());
    CHECK(session.document().history().back().description == "Rectangle selection");
    CHECK(identical(*session.image(), image));
    CHECK(fixture.logged(QStringLiteral("selects a rectangle in s (")));

    // A feathered ellipse added, partly outside the image.
    fixture.success(QStringLiteral("select_shape"),
                    box(QStringLiteral("ellipse"), 90, -10, 50, 40,
                        {{QStringLiteral("feather"), 2.5},
                         {QStringLiteral("combination"), QStringLiteral("add")}}));
    engine.select_shape(SelectionShape::ellipse(90, -10, 140, 30), 2.5, SelectionCombination::add);
    CHECK(same());
    CHECK(session.document().history().back().description ==
          "Add an ellipse to the selection (feather 2.5 px)");
    CHECK(fixture.logged(QStringLiteral("selects an ellipse in s (")));

    // A polygon subtracted, then a rectangle intersected.
    const QJsonArray corners{QJsonArray{20.0, 25.0}, QJsonArray{45.5, 30.0},
                             QJsonArray{30.0, 60.25}, QJsonArray{12.0, 40.0}};
    fixture.success(
        QStringLiteral("select_shape"),
        image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("polygon")},
                             {QStringLiteral("points"), corners},
                             {QStringLiteral("combination"), QStringLiteral("subtract")}}));
    engine.select_shape(
        SelectionShape::polygon({{20.0, 25.0}, {45.5, 30.0}, {30.0, 60.25}, {12.0, 40.0}}), 0.0,
        SelectionCombination::subtract);
    CHECK(same());
    CHECK(session.document().history().back().description ==
          "Subtract a polygon from the selection");
    CHECK(fixture.logged(QStringLiteral("selects a polygon in s (4 corners; subtract)")));
    const QJsonObject last =
        fixture.success(QStringLiteral("select_shape"),
                        box(QStringLiteral("rectangle"), 0, 0, 60, 90,
                            {{QStringLiteral("combination"), QStringLiteral("intersect")}}));
    CHECK(last.value(QStringLiteral("history_position")) == 4);
    engine.select_shape(SelectionShape::rectangle(0, 0, 60, 90), 0.0,
                        SelectionCombination::intersect);
    CHECK(same());

    // Refusals: the history does not change.
    const auto refused = [&](const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(QStringLiteral("select_shape"), arguments)
                  .contains(QString::fromLatin1(part)));
    };
    refused(box(QStringLiteral("circle"), 0, 0, 10, 10), "shape must be");
    refused(box(QStringLiteral("rectangle"), 0, 0, 10, 10, {{QStringLiteral("points"), corners}}),
            "points belongs to polygon");
    refused(image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("polygon")},
                                 {QStringLiteral("points"), corners},
                                 {QStringLiteral("left"), 3}}),
            "left belongs to rectangle");
    refused(image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("polygon")},
                                 {QStringLiteral("points"),
                                  QJsonArray{QJsonArray{1.0, 2.0}, QJsonArray{3.0, 4.0}}}}),
            "points must be an array");
    refused(image_arguments(
                id, {{QStringLiteral("shape"), QStringLiteral("polygon")},
                     {QStringLiteral("points"),
                      QJsonArray{QJsonArray{1.0, 2.0}, QJsonArray{3.0, 4.0}, QJsonArray{5.0}}}}),
            "point 3 must be a pair");
    refused(image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("ellipse")},
                                 {QStringLiteral("left"), 3},
                                 {QStringLiteral("top"), 3}}),
            "width");
    refused(box(QStringLiteral("rectangle"), 0, 0, 10, 10, {{QStringLiteral("feather"), 0.1}}),
            "feather must be 0");
    refused(box(QStringLiteral("rectangle"), 0, 0, 10, 10, {{QStringLiteral("feather"), 5000.5}}),
            "feather");
    refused(box(QStringLiteral("rectangle"), 0, 0, 10, 10,
                {{QStringLiteral("combination"), QStringLiteral("xor")}}),
            "combination must be");
    refused(box(QStringLiteral("rectangle"), 0, 0, -5, 10), "width");
    CHECK(session.document().history_position() == 4);

    // Undo through the tool returns to the polygon's selection.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    engine.undo();
    CHECK(same());

    // Feathers beyond radius 100, up to 5000.
    for (const double feather : {101.0, 5000.0}) {
        CAPTURE(feather);
        fixture.success(QStringLiteral("select_shape"),
                        box(QStringLiteral("rectangle"), 30, 20, 40, 30,
                            {{QStringLiteral("feather"), feather}}));
        engine.select_shape(SelectionShape::rectangle(30, 20, 70, 50), feather,
                            SelectionCombination::replace);
        CHECK(same());
    }
}

TEST_CASE("mcp tools: paint_stroke paints with the brush and the eraser", "[app][mcp][paint]") {
    using starbench::BrushStroke;
    using starbench::Target;
    using starbench::TargetPart;
    Fixture fixture("paint_stroke");
    const Image image = starbench::app::test::linear_image(120, 90, 3, 7);
    const int id = fixture.open(fixture.write(image, "p.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::LayerId bottom = session.document().active_layer();
    const QJsonArray path{QJsonArray{10.5, 20.0}, QJsonArray{60.0, 40.25}, QJsonArray{100.0, 30.0}};
    const std::vector<starbench::ShapePoint> points{{10.5, 20.0}, {60.0, 40.25}, {100.0, 30.0}};
    const starbench::Brush brush{.diameter = 9.0, .hardness = 0.5, .opacity = 0.8, .flow = 0.6};
    const QJsonObject brush_arguments{{QStringLiteral("points"), path},
                                      {QStringLiteral("diameter"), 9.0},
                                      {QStringLiteral("hardness"), 0.5},
                                      {QStringLiteral("opacity"), 0.8},
                                      {QStringLiteral("flow"), 0.6}};
    const auto with = [&](QJsonObject more) {
        for (auto entry = brush_arguments.begin(); entry != brush_arguments.end(); ++entry) {
            if (!more.contains(entry.key())) {
                more.insert(entry.key(), entry.value());
            }
        }
        return image_arguments(id, more);
    };

    // The brush on the pixels, one value per channel.
    starbench::Document expected = session.document();
    const QJsonObject painted =
        fixture.success(QStringLiteral("paint_stroke"),
                        with({{QStringLiteral("value"), QJsonArray{0.3, 0.5, 0.7}}}));
    REQUIRE(expected.paint_stroke(BrushStroke{points, brush}, std::vector<double>{0.3, 0.5, 0.7},
                                  Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(painted.value(QStringLiteral("action")) == QStringLiteral("paint"));
    CHECK(painted.value(QStringLiteral("layer")) == static_cast<qint64>(bottom));
    CHECK(painted.value(QStringLiteral("history_position")) == 1);
    CHECK(painted.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("Brush stroke on 'Image'")));
    CHECK(painted.value(QStringLiteral("layers")).isArray());
    CHECK(fixture.logged(
        QStringLiteral("paints a stroke of 3 point(s) with the brush on 'Image' in p.")));

    // A single number goes into every channel; a single point is a dab.
    expected = session.document();
    fixture.success(QStringLiteral("paint_stroke"),
                    with({{QStringLiteral("value"), 0.25},
                          {QStringLiteral("points"), QJsonArray{QJsonArray{30.0, 70.0}}}}));
    REQUIRE(expected.paint_stroke(BrushStroke{{{30.0, 70.0}}, brush},
                                  std::vector<double>{0.25, 0.25, 0.25},
                                  Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));

    // Refusals: the history does not change.
    const auto refused = [&](const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(QStringLiteral("paint_stroke"), arguments)
                  .contains(QString::fromLatin1(part)));
    };
    refused(with({{QStringLiteral("erase"), true}}), "bottom layer");
    refused(with({}), "\"value\" is missing");
    refused(with({{QStringLiteral("erase"), true}, {QStringLiteral("value"), 0.5}}),
            "value belongs to the brush");
    refused(with({{QStringLiteral("value"), QJsonArray{0.1, 0.2}}}),
            "value must be a number or 3 numbers");
    refused(with({{QStringLiteral("value"), QStringLiteral("white")}}), "value must be a number");
    refused(with({{QStringLiteral("value"), 0.5}, {QStringLiteral("points"), QJsonArray{}}}),
            "points must be an array");
    refused(with({{QStringLiteral("value"), 0.5},
                  {QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 2.0}, QJsonArray{3.0}}}}),
            "point 2 must be a pair");
    refused(with({{QStringLiteral("value"), 0.5}, {QStringLiteral("diameter"), 0.5}}),
            "\"diameter\" must be a number from 1 to 5000");
    refused(with({{QStringLiteral("value"), 0.5}, {QStringLiteral("flow"), 0.0}}),
            "must be above 0");
    refused(with({{QStringLiteral("value"), 0.5}, {QStringLiteral("size"), 3}}),
            "unknown argument \"size\"");
    CHECK(session.document().history_position() == 2);

    // The eraser on a layer above adds a mask and paints 0 into it.
    QObject owner;
    REQUIRE(session.add_pixel_layer(&owner, true));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId top = session.document().active_layer();
    expected = session.document();
    const QJsonObject erased =
        fixture.success(QStringLiteral("paint_stroke"), with({{QStringLiteral("erase"), true}}));
    REQUIRE(expected.erase_stroke(BrushStroke{points, brush}, Target{top, TargetPart::pixels}));
    REQUIRE(session.document().layer(top).mask());
    CHECK(identical(*session.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(erased.value(QStringLiteral("action")) == QStringLiteral("erase"));
    CHECK(erased.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("(adds a mask)")));

    // On the chosen mask the brush paints a grey.
    REQUIRE(session.set_active_layer(&owner, top, true));
    refused(with({{QStringLiteral("value"), QJsonArray{0.1, 0.2, 0.3}}}), "one grey from 0 to 1");
    expected = session.document();
    fixture.success(QStringLiteral("paint_stroke"), with({{QStringLiteral("value"), 0.5}}));
    REQUIRE(expected.paint_stroke(BrushStroke{points, brush}, std::vector<double>{0.5},
                                  Target{top, TargetPart::mask}));
    CHECK(identical(*session.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(session.document().history().back().description ==
          "Brush stroke on the mask of '" + session.document().layer(top).name() + "'");

    // Undo through the tool takes the stroke back.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(session.document().history_position() + 1 == session.document().history().size());
}

TEST_CASE("mcp tools: clone_stroke paints with pixels from elsewhere", "[app][mcp][paint]") {
    using starbench::BrushStroke;
    using starbench::CloneSource;
    using starbench::PixelOffset;
    using starbench::Target;
    using starbench::TargetPart;
    Fixture fixture("clone_stroke");
    const Image image = starbench::app::test::linear_image(120, 90, 3, 9);
    const int id = fixture.open(fixture.write(image, "c.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::LayerId bottom = session.document().active_layer();
    const QJsonArray path{QJsonArray{10.5, 20.0}, QJsonArray{60.0, 40.25}, QJsonArray{100.0, 30.0}};
    const std::vector<starbench::ShapePoint> points{{10.5, 20.0}, {60.0, 40.25}, {100.0, 30.0}};
    const starbench::Brush brush{.diameter = 9.0, .hardness = 0.5, .opacity = 0.8, .flow = 0.6};
    const QJsonObject brush_arguments{{QStringLiteral("points"), path},
                                      {QStringLiteral("diameter"), 9.0},
                                      {QStringLiteral("hardness"), 0.5},
                                      {QStringLiteral("opacity"), 0.8},
                                      {QStringLiteral("flow"), 0.6}};
    const auto with = [&](QJsonObject more) {
        for (auto entry = brush_arguments.begin(); entry != brush_arguments.end(); ++entry) {
            if (!more.contains(entry.key())) {
                more.insert(entry.key(), entry.value());
            }
        }
        return image_arguments(id, more);
    };

    // An offset in whole pixels, from the layer.
    starbench::Document expected = session.document();
    const QJsonObject cloned = fixture.success(
        QStringLiteral("clone_stroke"), with({{QStringLiteral("offset"), QJsonArray{7, -12}}}));
    REQUIRE(expected.clone_stroke(BrushStroke{points, brush}, PixelOffset{7, -12},
                                  CloneSource::layer, Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(cloned.value(QStringLiteral("action")) == QStringLiteral("clone"));
    CHECK(cloned.value(QStringLiteral("layer")) == static_cast<qint64>(bottom));
    CHECK(cloned.value(QStringLiteral("history_position")) == 1);
    CHECK(cloned.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("Clone stroke on 'Image' from itself, offset (7, -12)")));
    CHECK(fixture.logged(QStringLiteral("paints a clone stroke of 3 point(s) on 'Image' in c, "
                                        "from the layer at an offset of 7, -12 pixels")));

    // A source point: from the pixel of the first point (10, 20) to the pixel of (30.7, 5.2).
    expected = session.document();
    fixture.success(QStringLiteral("clone_stroke"),
                    with({{QStringLiteral("source_point"), QJsonArray{30.7, 5.2}},
                          {QStringLiteral("source"), QStringLiteral("image")}}));
    REQUIRE(expected.clone_stroke(BrushStroke{points, brush}, PixelOffset{20, -15},
                                  CloneSource::image, Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(session.document().history().back().description ==
          "Clone stroke on 'Image' from the image, offset (20, -15)");

    // Refusals: the history does not change.
    const auto refused = [&](const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(QStringLiteral("clone_stroke"), arguments)
                  .contains(QString::fromLatin1(part)));
    };
    refused(with({}), "give either offset");
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}},
                  {QStringLiteral("source_point"), QJsonArray{1.0, 2.0}}}),
            "give either offset");
    refused(with({{QStringLiteral("offset"), QJsonArray{1.5, 2}}}), "offset must be a pair");
    refused(with({{QStringLiteral("offset"), QJsonArray{1}}}), "offset must be a pair");
    refused(with({{QStringLiteral("offset"), QJsonArray{2e9, 0}}}), "offset must be a pair");
    refused(with({{QStringLiteral("source_point"), QStringLiteral("there")}}),
            "source_point must be a pair");
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}},
                  {QStringLiteral("source"), QStringLiteral("sky")}}),
            "source must be \"layer\" or \"image\"");
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}}, {QStringLiteral("flow"), 0.0}}),
            "must be above 0");
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}}, {QStringLiteral("points"), 3}}),
            "points must be an array");
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}}, {QStringLiteral("value"), 1}}),
            "unknown argument \"value\"");
    // Everything it reaches takes from outside the image: nothing was painted.
    refused(with({{QStringLiteral("offset"), QJsonArray{-1000, 0}}}), "covers no pixel");
    CHECK(session.document().history_position() == 2);

    // On a chosen mask, and on an adjustment layer, the session refuses.
    QObject owner;
    REQUIRE(session.add_pixel_layer(&owner, true));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId top = session.document().active_layer();
    REQUIRE(session.add_layer_mask(&owner, top, false));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.set_active_layer(&owner, top, true));
    refused(with({{QStringLiteral("offset"), QJsonArray{1, 2}}}), "not masks");
    REQUIRE(session.set_active_layer(&owner, top, false));

    // On a layer of its own, from the image below it.
    expected = session.document();
    fixture.success(QStringLiteral("clone_stroke"),
                    with({{QStringLiteral("offset"), QJsonArray{-5, 3}},
                          {QStringLiteral("source"), QStringLiteral("image")}}));
    REQUIRE(expected.clone_stroke(BrushStroke{points, brush}, PixelOffset{-5, 3},
                                  CloneSource::image, Target{top, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(top).pixels(), *expected.layer(top).pixels()));

    // Undo through the tool takes the stroke back.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(session.document().history_position() + 1 == session.document().history().size());
}

TEST_CASE("mcp tools: paint_gradient and fill paint on a layer and its mask",
          "[app][mcp][paint][gradient]") {
    using starbench::Gradient;
    using starbench::GradientShape;
    using starbench::Target;
    using starbench::TargetPart;
    Fixture fixture("paint_gradient");
    const Image image = starbench::app::test::linear_image(120, 90, 3, 7);
    const int id = fixture.open(fixture.write(image, "g.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::LayerId bottom = session.document().active_layer();

    // A radial, smooth gradient on the pixels, one value per channel at each end.
    starbench::Document expected = session.document();
    const QJsonObject painted = fixture.success(
        QStringLiteral("paint_gradient"),
        image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("radial")},
                             {QStringLiteral("start"), QJsonArray{60.5, 45.0}},
                             {QStringLiteral("end"), QJsonArray{100.0, 45.0}},
                             {QStringLiteral("start_value"), QJsonArray{0.9, 0.8, 0.7}},
                             {QStringLiteral("end_value"), 0.1},
                             {QStringLiteral("opacity"), 0.6},
                             {QStringLiteral("smooth"), true}}));
    const Gradient radial{.shape = GradientShape::radial,
                          .start = {60.5, 45.0},
                          .end = {100.0, 45.0},
                          .smooth = true,
                          .opacity = 0.6};
    REQUIRE(expected.paint_gradient(radial, std::vector<double>{0.9, 0.8, 0.7},
                                    std::vector<double>{0.1, 0.1, 0.1},
                                    Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(painted.value(QStringLiteral("action")) == QStringLiteral("gradient"));
    CHECK(painted.value(QStringLiteral("layer")) == static_cast<qint64>(bottom));
    CHECK(painted.value(QStringLiteral("history_position")) == 1);
    CHECK(painted.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("Radial gradient on 'Image'")));
    CHECK(painted.value(QStringLiteral("layers")).isArray());
    CHECK(fixture.logged(QStringLiteral("paints a radial gradient on 'Image' in g.")));
    CHECK(session.document().history().back().kind == starbench::StepKind::gradient);

    // A fill at half opacity.
    expected = session.document();
    const QJsonObject filled = fixture.success(
        QStringLiteral("fill"),
        image_arguments(id, {{QStringLiteral("value"), 0.25}, {QStringLiteral("opacity"), 0.5}}));
    REQUIRE(expected.fill(std::vector<double>{0.25, 0.25, 0.25}, 0.5,
                          Target{bottom, TargetPart::pixels}));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(filled.value(QStringLiteral("action")) == QStringLiteral("fill"));
    CHECK(filled.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("Fill 'Image'")));
    CHECK(fixture.logged(QStringLiteral("fills 'Image' in g.")));
    CHECK(session.document().history().back().kind == starbench::StepKind::fill);

    // Refusals: the history does not change.
    const QJsonObject linear{{QStringLiteral("start"), QJsonArray{10.0, 10.0}},
                             {QStringLiteral("end"), QJsonArray{110.0, 10.0}},
                             {QStringLiteral("start_value"), 1.0},
                             {QStringLiteral("end_value"), 0.0}};
    const auto with = [&](QJsonObject more) {
        for (auto entry = linear.begin(); entry != linear.end(); ++entry) {
            if (!more.contains(entry.key())) {
                more.insert(entry.key(), entry.value());
            }
        }
        return image_arguments(id, more);
    };
    const auto refused = [&](const QString& tool, const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(tool, arguments).contains(QString::fromLatin1(part)));
    };
    const QString gradient = QStringLiteral("paint_gradient");
    refused(gradient, with({{QStringLiteral("end"), QJsonArray{10.0, 10.0}}}), "same point");
    refused(gradient, image_arguments(id, {{QStringLiteral("start"), QJsonArray{1.0, 2.0}}}),
            "\"end\" is missing");
    refused(gradient, with({{QStringLiteral("shape"), QStringLiteral("conical")}}),
            "shape must be linear or radial");
    refused(gradient, with({{QStringLiteral("start"), QJsonArray{1.0}}}),
            "start must be a pair [x, y]");
    refused(gradient, with({{QStringLiteral("end_value"), QJsonArray{0.1, 0.2}}}),
            "end_value must be a number or 3 numbers");
    refused(gradient, with({{QStringLiteral("start_value"), QStringLiteral("white")}}),
            "start_value must be a number");
    refused(gradient, with({{QStringLiteral("opacity"), 0.0}}), "must be above 0");
    refused(gradient, with({{QStringLiteral("angle"), 3}}), "unknown argument \"angle\"");
    refused(QStringLiteral("fill"), image_arguments(id), "\"value\" is missing");
    refused(QStringLiteral("fill"),
            image_arguments(id, {{QStringLiteral("value"), 0.5}, {QStringLiteral("opacity"), 0.0}}),
            "must be above 0");
    CHECK(session.document().history_position() == 2);

    // On the mask of an adjustment layer, with greys.
    QObject owner;
    REQUIRE(session.add_adjustment_layer(
        &owner, starbench::app::test::process("midtone_stretch"),
        starbench::app::test::process("midtone_stretch").default_parameters()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId top = session.document().active_layer();
    refused(gradient, with({}), "adjustment layer");
    refused(QStringLiteral("fill"), image_arguments(id, {{QStringLiteral("value"), 0.5}}),
            "adjustment layer");
    REQUIRE(session.add_layer_mask(&owner, top, false));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.set_active_layer(&owner, top, true));
    refused(gradient, with({{QStringLiteral("start_value"), QJsonArray{0.1, 0.2, 0.3}}}),
            "one grey from 0 to 1");
    expected = session.document();
    fixture.success(gradient, with({}));
    REQUIRE(expected.paint_gradient(Gradient{.shape = GradientShape::linear,
                                             .start = {10.0, 10.0},
                                             .end = {110.0, 10.0},
                                             .smooth = false,
                                             .opacity = 1.0},
                                    std::vector<double>{1.0}, std::vector<double>{0.0},
                                    Target{top, TargetPart::mask}));
    CHECK(identical(*session.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(session.document().history().back().description ==
          "Linear gradient on the mask of '" + session.document().layer(top).name() + "'");
    fixture.success(QStringLiteral("fill"), image_arguments(id, {{QStringLiteral("value"), 0.5}}));
    CHECK(session.document().history().back().description ==
          "Fill the mask of '" + session.document().layer(top).name() + "'");

    // Undo through the tool takes the fill back.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(session.document().history_position() + 1 == session.document().history().size());
}

TEST_CASE("mcp tools: select_similar selects like the magic wand", "[app][mcp][selection]") {
    using starbench::SelectionCombination;
    using starbench::SimilarityMeasure;
    using starbench::SimilarPixels;
    Fixture fixture("select_similar");
    // Two bright squares apart on a dark background.
    Image image(120, 90, 3);
    for (std::size_t y = 0; y < 90; ++y) {
        for (std::size_t x = 0; x < 120; ++x) {
            const bool first = x >= 20 && x < 50 && y >= 20 && y < 50;
            const bool second = x >= 80 && x < 100 && y >= 55 && y < 80;
            for (std::size_t c = 0; c < 3; ++c) {
                image.at(x, y, c) =
                    first || second ? 0.6F : 0.02F + 0.001F * static_cast<float>(x % 3);
            }
        }
    }
    const int id = fixture.open(fixture.write(image, "w.fits"));
    ImageSession& session = fixture.session(id);
    starbench::Document engine = session.document();
    const auto same = [&] {
        REQUIRE(session.document().selection().has_value());
        REQUIRE(engine.selection().has_value());
        return identical(session.document().selection()->weights(), engine.selection()->weights());
    };

    // Contiguous, as shown: the first square.
    const QJsonObject made = fixture.success(
        QStringLiteral("select_similar"),
        image_arguments(id, {{QStringLiteral("x"), 30.5}, {QStringLiteral("y"), 30.5}}));
    engine.select_similar(SimilarPixels{.seed = {30.5, 30.5}}, 0.0, SelectionCombination::replace);
    CHECK(same());
    CHECK(made.value(QStringLiteral("history_position")) == 1);
    CHECK(made.value(QStringLiteral("selection")).toObject() ==
          QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("inverted"), false}});
    CHECK(made.value(QStringLiteral("message"))
              .toString()
              .contains(
                  QStringLiteral("Select similar to (30, 30) (tolerance 0.1, smoothing 2 px)")));
    CHECK(fixture.logged(QStringLiteral("selects the pixels similar to (30.5, 30.5) in w (")));
    CHECK(session.document().selection()->weights().at(90, 60) == 0.0F);

    // Everywhere on the sample values, soft and feathered, added: both squares.
    const SimilarPixels everywhere{.seed = {85.0, 60.0},
                                   .tolerance = 0.05,
                                   .softness = 0.02,
                                   .contiguous = false,
                                   .measure = SimilarityMeasure::samples,
                                   .smoothing = 0.0};
    fixture.success(QStringLiteral("select_similar"),
                    image_arguments(id, {{QStringLiteral("x"), 85.0},
                                         {QStringLiteral("y"), 60.0},
                                         {QStringLiteral("tolerance"), 0.05},
                                         {QStringLiteral("softness"), 0.02},
                                         {QStringLiteral("contiguous"), false},
                                         {QStringLiteral("measure"), QStringLiteral("samples")},
                                         {QStringLiteral("smoothing"), 0},
                                         {QStringLiteral("feather"), 1.5},
                                         {QStringLiteral("combination"), QStringLiteral("add")}}));
    engine.select_similar(everywhere, 1.5, SelectionCombination::add);
    CHECK(same());
    CHECK(session.document().history().back().description ==
          "Add similar to (85, 60) to the selection (tolerance 0.05, softness 0.02, everywhere, "
          "sample values, feather 1.5 px)");

    // Another smoothing, subtracted: the second square, smoothed over 3.5 pixels.
    const SimilarPixels smoothed{.seed = {90.5, 70.5}, .tolerance = 0.2, .smoothing = 3.5};
    fixture.success(
        QStringLiteral("select_similar"),
        image_arguments(id, {{QStringLiteral("x"), 90.5},
                             {QStringLiteral("y"), 70.5},
                             {QStringLiteral("tolerance"), 0.2},
                             {QStringLiteral("smoothing"), 3.5},
                             {QStringLiteral("combination"), QStringLiteral("subtract")}}));
    engine.select_similar(smoothed, 0.0, SelectionCombination::subtract);
    CHECK(same());
    CHECK(session.document().history().back().description ==
          "Subtract similar to (90, 70) from the selection (tolerance 0.2, smoothing 3.5 px)");
    // The schema names the smoothing with its range and default.
    QJsonObject smoothing;
    for (const QJsonValue& definition : fixture.tools.definitions()) {
        if (definition.toObject().value(QStringLiteral("name")) ==
            QStringLiteral("select_similar")) {
            smoothing = definition.toObject()
                            .value(QStringLiteral("inputSchema"))
                            .toObject()
                            .value(QStringLiteral("properties"))
                            .toObject()
                            .value(QStringLiteral("smoothing"))
                            .toObject();
        }
    }
    CHECK(smoothing.value(QStringLiteral("default")).toDouble() ==
          starbench::default_similarity_smoothing);
    CHECK(smoothing.value(QStringLiteral("minimum")).toDouble() == 0.0);
    CHECK(smoothing.value(QStringLiteral("maximum")).toDouble() ==
          starbench::largest_similarity_smoothing);
    CHECK_FALSE(smoothing.value(QStringLiteral("description")).toString().isEmpty());

    // Refusals: the history does not change.
    const auto refused = [&](const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(QStringLiteral("select_similar"), arguments)
                  .contains(QString::fromLatin1(part)));
    };
    const auto at = [&](QJsonObject more) {
        more.insert(QStringLiteral("x"), 10.0);
        more.insert(QStringLiteral("y"), 10.0);
        return image_arguments(id, more);
    };
    refused(image_arguments(id, {{QStringLiteral("x"), 500.0}, {QStringLiteral("y"), 10.0}}),
            "outside the image");
    refused(image_arguments(id, {{QStringLiteral("x"), 5.0}}), "\"y\" is missing");
    refused(at({{QStringLiteral("tolerance"), 2.0}}), "\"tolerance\" must be a number from 0 to 1");
    refused(at({{QStringLiteral("measure"), QStringLiteral("stretched")}}),
            "measure must be as_shown or samples");
    refused(at({{QStringLiteral("combination"), QStringLiteral("xor")}}),
            "combination must be replace");
    refused(at({{QStringLiteral("feather"), 0.1}}), "feather must be 0");
    refused(at({{QStringLiteral("smoothing"), 30.0}}),
            "\"smoothing\" must be a number from 0 to 25");
    refused(at({{QStringLiteral("smoothing"), -1.0}}),
            "\"smoothing\" must be a number from 0 to 25");
    refused(at({{QStringLiteral("radius"), 1}}), "unknown argument \"radius\"");
    refused(at({{QStringLiteral("feather"), 5000.5}}), "feather");
    CHECK(session.document().history_position() == 3);

    // A feather beyond radius 100, up to 5000, as the schema says.
    for (const double feather : {101.0, 5000.0}) {
        CAPTURE(feather);
        fixture.success(QStringLiteral("select_similar"),
                        image_arguments(id, {{QStringLiteral("x"), 30.5},
                                             {QStringLiteral("y"), 30.5},
                                             {QStringLiteral("feather"), feather}}));
        engine.select_similar(SimilarPixels{.seed = {30.5, 30.5}}, feather,
                              SelectionCombination::replace);
        CHECK(same());
    }
    QJsonArray feathers;
    for (const QJsonValue& definition : fixture.tools.definitions()) {
        if (definition.toObject().value(QStringLiteral("name")) ==
            QStringLiteral("select_similar")) {
            feathers = definition.toObject()
                           .value(QStringLiteral("inputSchema"))
                           .toObject()
                           .value(QStringLiteral("properties"))
                           .toObject()
                           .value(QStringLiteral("feather"))
                           .toObject()
                           .value(QStringLiteral("anyOf"))
                           .toArray();
        }
    }
    double largest = 0.0;
    for (const QJsonValue& choice : feathers) {
        largest = std::max(largest, choice.toObject().value(QStringLiteral("maximum")).toDouble());
    }
    CHECK(largest == 5000.0);
}

TEST_CASE("mcp tools: transform_layer moves, rotates and flips a layer", "[app][mcp][transform]") {
    using starbench::Interpolation;
    using starbench::LayerTransform;
    Fixture fixture("transform_layer");
    const Image image = starbench::app::test::linear_image(64, 48, 3, 11);
    const int id = fixture.open(fixture.write(image, "t.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::LayerId bottom = session.document().active_layer();
    const Image original = *session.document().layer(bottom).pixels();
    QObject owner;
    REQUIRE(session.duplicate_layer(&owner, bottom));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId top = session.document().active_layer();
    REQUIRE(top != bottom);
    const std::size_t start = session.document().history_position();

    // A move of the active layer by whole pixels: the engine's own result, bit for bit.
    starbench::Document expected = session.document();
    const QJsonObject moved = fixture.success(
        QStringLiteral("transform_layer"),
        image_arguments(id, {{QStringLiteral("dx"), 12}, {QStringLiteral("dy"), -5}}));
    REQUIRE(expected.transform_layer(top, LayerTransform::translation(12.0, -5.0)));
    CHECK(identical(*session.document().layer(top).pixels(), *expected.layer(top).pixels()));
    REQUIRE(session.document().layer(top).mask() != nullptr);
    CHECK(identical(*session.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(moved.value(QStringLiteral("action")) == QStringLiteral("transform_layer"));
    CHECK(moved.value(QStringLiteral("layer")) == static_cast<qint64>(top));
    CHECK(moved.value(QStringLiteral("history_position")) == static_cast<qint64>(start + 1));
    CHECK(
        moved.value(QStringLiteral("message")).toString().contains(QStringLiteral("by (12, -5)")));
    CHECK(moved.value(QStringLiteral("layers")).isArray());
    CHECK(session.document().history().back().kind == starbench::StepKind::transform_layer);
    CHECK(fixture.logged(QStringLiteral("Move the layer")));

    // A rotation with a scale, a pivot and an interpolation, on the layer named by its id.
    expected = session.document();
    fixture.success(
        QStringLiteral("transform_layer"),
        image_arguments(id, {{QStringLiteral("layer"), static_cast<qint64>(bottom)},
                             {QStringLiteral("rotation"), 12.5},
                             {QStringLiteral("scale_x"), 0.8},
                             {QStringLiteral("scale_y"), -0.8},
                             {QStringLiteral("pivot"), QJsonArray{20.0, 30.5}},
                             {QStringLiteral("interpolation"), QStringLiteral("bicubic")}}));
    LayerTransform rotated;
    rotated.rotation = 12.5;
    rotated.scale_x = 0.8;
    rotated.scale_y = -0.8;
    rotated.pivot = starbench::ShapePoint{20.0, 30.5};
    REQUIRE(expected.transform_layer(bottom, rotated, Interpolation::bicubic));
    CHECK(identical(*session.document().layer(bottom).pixels(), *expected.layer(bottom).pixels()));
    CHECK(session.document().history().back().description.starts_with(
        "Transform the layer '" + session.document().layer(bottom).name() + "'"));

    // Refusals: the history does not change.
    const std::size_t position = session.document().history_position();
    const auto refused = [&](const QJsonObject& arguments, const char* part) {
        INFO(part);
        CHECK(fixture.failure(QStringLiteral("transform_layer"), image_arguments(id, arguments))
                  .contains(QString::fromLatin1(part)));
    };
    refused({}, "leaves the layer as it is");
    refused({{QStringLiteral("rotation"), 360}}, "leaves the layer as it is");
    refused({{QStringLiteral("scale_x"), 0.001}}, "scale");
    refused({{QStringLiteral("scale_y"), 0}}, "scale");
    refused({{QStringLiteral("dx"), 1}, {QStringLiteral("interpolation"), QStringLiteral("cubic")}},
            "interpolation must be nearest, bilinear, bicubic or lanczos3");
    refused({{QStringLiteral("dx"), 1}, {QStringLiteral("pivot"), QJsonArray{1.0}}},
            "pivot must be a pair [x, y]");
    refused({{QStringLiteral("dx"), 1}, {QStringLiteral("layer"), 999}}, "has no layer 999");
    refused({{QStringLiteral("dx"), 1}, {QStringLiteral("angle"), 3}},
            "unknown argument \"angle\"");
    REQUIRE(session.set_layer_visible(&owner, top, false));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    refused({{QStringLiteral("dx"), 1}, {QStringLiteral("layer"), static_cast<qint64>(top)}},
            "is hidden");
    REQUIRE(session.add_adjustment_layer(
        &owner, starbench::app::test::process("midtone_stretch"),
        starbench::app::test::process("midtone_stretch").default_parameters()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    refused({{QStringLiteral("dx"), 1}}, "adjustment layer without a mask");
    // Hiding the layer is no step; adding the adjustment layer is one.
    CHECK(session.document().history_position() == position + 1);

    // Undo through the tool takes the steps back.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(identical(*session.document().layer(bottom).pixels(), original));
}

TEST_CASE("mcp tools: both process descriptions give the least positive cutoff", "[app][mcp]") {
    using starbench::app::McpDetail;
    for (const auto detail : {McpDetail::compact, McpDetail::full}) {
        const auto description =
            starbench::app::mcp_process_description(starbench::integration_declaration(), detail);
        QJsonObject cutoff;
        for (const auto entry : description.value(QStringLiteral("parameters")).toArray()) {
            if (entry.toObject().value(QStringLiteral("identifier")) ==
                QStringLiteral("winsorisation_cutoff")) {
                cutoff = entry.toObject();
            }
        }
        CHECK(cutoff.value(QStringLiteral("minimum_positive")) == 1);
    }
}

TEST_CASE("mcp tools: integrate_frames integrates frame files and opens the result and its maps",
          "[app][mcp]") {
    Fixture fixture("integrate");
    QJsonArray frames;
    std::vector<std::filesystem::path> paths;
    for (unsigned k = 0; k < 6; ++k) {
        Image frame = starbench::test::varied_image(24, 16, 1, k + 1);
        for (float& sample : frame.samples()) {
            sample = 0.2F + 0.1F * sample;
        }
        if (k == 3) {
            frame.at(5, 6) = 0.95F;
        }
        const std::string name = "frame_" + std::to_string(k) + ".fits";
        frames.append(fixture.write(frame, name.c_str()));
        paths.push_back(fixture.directory / name);
    }
    QJsonObject arguments{{QStringLiteral("frames"), frames},
                          {QStringLiteral("rejection"), QStringLiteral("sigma_clipping")},
                          {QStringLiteral("sigma_high"), 2.0},
                          {QStringLiteral("weights"), QStringLiteral("none")}};
    const QJsonObject result = fixture.success(QStringLiteral("integrate_frames"), arguments);
    const QJsonArray ids = result.value(QStringLiteral("images")).toArray();
    REQUIRE(ids.size() == 3);
    CHECK(fixture.session(ids[0].toInt()).name() == QStringLiteral("Integration"));
    CHECK(fixture.session(ids[1].toInt()).name() == QStringLiteral("Integration low rejection"));
    CHECK(fixture.session(ids[2].toInt()).name() == QStringLiteral("Integration high rejection"));
    CHECK(result.value(QStringLiteral("rejection")) == QStringLiteral("sigma_clipping"));
    CHECK(result.value(QStringLiteral("sensor_gain")).toDouble() == 1.0);
    CHECK(result.value(QStringLiteral("sensor_gain_from_header")) == QJsonValue(false));
    CHECK(result.value(QStringLiteral("included")).toInt() == 6);
    const QJsonArray listed = result.value(QStringLiteral("frames")).toArray();
    REQUIRE(listed.size() == 6);
    CHECK(listed[3].toObject().value(QStringLiteral("rejected_high")).toArray()[0].toInt() >= 1);
    CHECK(result.value(QStringLiteral("noise_reduction")).toArray().size() == 1);
    CHECK(fixture.logged(QStringLiteral("asks for the integration of 6 frame(s)")));
    CHECK(fixture.logged(QStringLiteral("Integrated 6 of 6 frame(s)")));

    // The same samples as the engine gives.
    starbench::IntegrationOptions options;
    options.rejection = starbench::IntegrationRejection::sigma_clipping;
    options.sigma_high = 2.0;
    options.weighting = starbench::IntegrationWeighting::none;
    const starbench::Integration expected = starbench::integrate_frames(paths, options);
    const Image& made = *fixture.session(ids[0].toInt()).image();
    REQUIRE(made.samples().size() == expected.image.samples().size());
    CHECK(
        std::equal(made.samples().begin(), made.samples().end(), expected.image.samples().begin()));

    // Without maps, with a region and the reference of the highest weight.
    arguments.insert(QStringLiteral("rejection_maps"), false);
    arguments.insert(QStringLiteral("reference"), QStringLiteral("best"));
    arguments.insert(QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), 2},
                                                           {QStringLiteral("y"), 3},
                                                           {QStringLiteral("width"), 10},
                                                           {QStringLiteral("height"), 5}});
    const QJsonObject part = fixture.success(QStringLiteral("integrate_frames"), arguments);
    REQUIRE(part.value(QStringLiteral("images")).toArray().size() == 1);
    const ImageSession& cut =
        fixture.session(part.value(QStringLiteral("images")).toArray()[0].toInt());
    CHECK(cut.document().width() == 10);
    CHECK(cut.document().height() == 5);

    // The protection against weights that overshoot, in the report.
    arguments.insert(QStringLiteral("weights"), QStringLiteral("noise"));
    arguments.insert(QStringLiteral("weight_overshoot"), QStringLiteral("median"));
    arguments.insert(QStringLiteral("weight_overshoot_limit"), 4.0);
    const QJsonObject protected_weights =
        fixture.success(QStringLiteral("integrate_frames"), arguments);
    CHECK(protected_weights.value(QStringLiteral("weight_overshoot")) == QStringLiteral("median"));
    for (const QJsonValue& frame : protected_weights.value(QStringLiteral("frames")).toArray()) {
        CHECK(frame.toObject().value(QStringLiteral("weight_overshoot")).isBool());
    }
    arguments.remove(QStringLiteral("weight_overshoot"));
    arguments.remove(QStringLiteral("weight_overshoot_limit"));
    arguments.insert(QStringLiteral("weights"), QStringLiteral("none"));

    // Refusals and failures.
    const auto refused = [&](const QJsonObject& changes, const char* part_of_text) {
        QJsonObject wrong = arguments;
        for (auto entry = changes.begin(); entry != changes.end(); ++entry) {
            wrong.insert(entry.key(), entry.value());
        }
        INFO(part_of_text);
        CHECK(fixture.failure(QStringLiteral("integrate_frames"), wrong)
                  .contains(QString::fromLatin1(part_of_text)));
    };
    refused({{QStringLiteral("frames"), QJsonArray{}}}, "absolute paths");
    refused({{QStringLiteral("frames"), QJsonArray{QStringLiteral("frame_0.fits")}}},
            "must be an absolute path");
    refused({{QStringLiteral("frames"), QJsonArray{text_of(fixture.directory / "none.fits")}}},
            "There is no file");
    refused({{QStringLiteral("rejection"), QStringLiteral("automatic")}},
            "\"rejection\" must be one of");
    refused({{QStringLiteral("reference"), QStringLiteral("first")}}, "\"best\"");
    refused({{QStringLiteral("sigma_low"), 0}}, "sigma_low");
    refused({{QStringLiteral("winsorisation_cutoff"), 0.5}}, "0 or a real number from 1 to 50");
    refused({{QStringLiteral("weight_overshoot"), QStringLiteral("cap")}},
            "\"weight_overshoot\" must be one of");
    refused({{QStringLiteral("weight_overshoot_limit"), 1}}, "weight_overshoot_limit");
    refused({{QStringLiteral("stack"), true}}, "unknown argument \"stack\"");
    refused({{QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), 20},
                                                    {QStringLiteral("y"), 0},
                                                    {QStringLiteral("width"), 10},
                                                    {QStringLiteral("height"), 5}}}},
            "does not lie inside the frames");
    refused({{QStringLiteral("weights"), QStringLiteral("keyword")},
             {QStringLiteral("weight_keyword"), QStringLiteral("NOSUCH")}},
            "NOSUCH");

    // Integration is listed among the processes of the program but needs no image: it is no
    // process to apply to one, to preview on one or to add as a layer, and the image is left as
    // it was.
    const int image = ids[0].toInt();
    const std::size_t steps = fixture.session(image).document().history().size();
    const QJsonArray processes = fixture.success(QStringLiteral("list_processes"))
                                     .value(QStringLiteral("processes"))
                                     .toArray();
    for (const QJsonValue& entry : processes) {
        CHECK(entry.toObject().value(QStringLiteral("identifier")) !=
              QStringLiteral("integration"));
    }
    CHECK(fixture
              .failure(QStringLiteral("describe_process"),
                       QJsonObject{{QStringLiteral("process"), QStringLiteral("integration")}})
              .contains(QStringLiteral("There is no process \"integration\"")));
    for (const char* tool : {"apply_process", "add_adjustment_layer"}) {
        INFO(tool);
        CHECK(fixture
                  .failure(QString::fromLatin1(tool),
                           apply_arguments(image, QStringLiteral("integration"), {}, {}))
                  .contains(QStringLiteral("There is no process \"integration\"")));
    }
    CHECK(fixture.session(image).document().history().size() == steps);
}

TEST_CASE("mcp tools: the area all frames cover from integrate_frames, and crop to it",
          "[app][mcp]") {
    Fixture fixture("common_area");
    // Frame k has no values in its first k columns, and values everywhere else.
    QJsonArray frames;
    for (unsigned k = 0; k < 6; ++k) {
        Image frame = starbench::test::varied_image(24, 16, 1, k + 1);
        for (float& sample : frame.samples()) {
            sample = std::isnan(sample) ? 0.25F : 0.2F + 0.1F * sample;
        }
        for (std::size_t y = 0; y < 16; ++y) {
            for (std::size_t x = 0; x < k; ++x) {
                frame.at(x, y) = std::numeric_limits<float>::quiet_NaN();
            }
        }
        const std::string name = "frame_" + std::to_string(k) + ".fits";
        frames.append(fixture.write(frame, name.c_str()));
    }
    QJsonObject arguments{{QStringLiteral("frames"), frames},
                          {QStringLiteral("weights"), QStringLiteral("none")},
                          {QStringLiteral("rejection_maps"), false},
                          {QStringLiteral("common_area_share"), 1}};
    const QJsonObject result = fixture.success(QStringLiteral("integrate_frames"), arguments);
    const QJsonObject area = result.value(QStringLiteral("common_area")).toObject();
    CHECK(area.value(QStringLiteral("found")).toBool());
    CHECK_FALSE(area.value(QStringLiteral("cropped")).toBool());
    CHECK(area.value(QStringLiteral("x")).toInt() == 5);
    CHECK(area.value(QStringLiteral("width")).toInt() == 19);
    CHECK(area.value(QStringLiteral("height")).toInt() == 16);
    CHECK(area.value(QStringLiteral("required")).toInt() == 6);
    const QJsonArray limiting = area.value(QStringLiteral("limiting")).toArray();
    REQUIRE(limiting.size() == 1);
    CHECK(limiting[0].toObject().value(QStringLiteral("frame")).toInt() == 5);
    CHECK(fixture.logged(QStringLiteral("The area all frames cover, where 6 of the 6 frames")));
    const int id = result.value(QStringLiteral("images")).toArray()[0].toInt();
    CHECK(fixture.session(id).document().width() == 24);

    // crop with common_area takes the record, as one step of the history.
    QJsonObject crop = apply_arguments(id, QStringLiteral("crop"));
    crop.insert(QStringLiteral("common_area"), true);
    const QJsonObject applied = fixture.success(QStringLiteral("apply_process"), crop);
    CHECK(applied.value(QStringLiteral("parameters"))
              .toObject()
              .value(QStringLiteral("left"))
              .toInt() == 5);
    CHECK(fixture.session(id).document().width() == 19);
    CHECK(fixture.session(id).document().history().size() == 1);
    QJsonObject other = apply_arguments(id, QStringLiteral("rotate"));
    other.insert(QStringLiteral("common_area"), true);
    CHECK(fixture.failure(QStringLiteral("apply_process"), other)
              .contains(QStringLiteral("common_area belongs to crop only")));

    // Cropped by the integration itself.
    arguments.insert(QStringLiteral("crop_to_common_area"), true);
    const QJsonObject cropped = fixture.success(QStringLiteral("integrate_frames"), arguments);
    CHECK(cropped.value(QStringLiteral("common_area"))
              .toObject()
              .value(QStringLiteral("cropped"))
              .toBool());
    const int made = cropped.value(QStringLiteral("images")).toArray()[0].toInt();
    CHECK(fixture.session(made).document().width() == 19);
    arguments.insert(QStringLiteral("common_area_share"), 0);
    CHECK(fixture.failure(QStringLiteral("integrate_frames"), arguments)
              .contains(QStringLiteral("common_area_share")));
}

TEST_CASE("mcp tools: image_header reads the header and edit_image_header changes it",
          "[app][mcp][image_header]") {
    Fixture fixture("image_header");
    Image image = starbench::app::test::linear_image(31, 17, 3, 8);
    image.metadata().keywords = {{"OBJECT", std::string("Field 1"), "made up"},
                                 {"EXPTIME", 120.0, "[s]"},
                                 {"HISTORY", {}, "first step"}};
    const int id = fixture.open(fixture.write(image, "header.fits"));
    ImageSession& session = fixture.session(id);

    const QJsonObject read = fixture.success(QStringLiteral("image_header"), image_arguments(id));
    CHECK(read.value(QStringLiteral("image")) == id);
    const QJsonArray records = read.value(QStringLiteral("records")).toArray();
    REQUIRE(records.size() == 3);
    const QJsonObject object = records[0].toObject();
    CHECK(object.value(QStringLiteral("name")) == QStringLiteral("OBJECT"));
    CHECK(object.value(QStringLiteral("value")) == QStringLiteral("Field 1"));
    CHECK(object.value(QStringLiteral("value_text")) == QStringLiteral("'Field 1'"));
    CHECK(object.value(QStringLiteral("comment")) == QStringLiteral("made up"));
    const QJsonObject exposure = records[1].toObject();
    CHECK(exposure.value(QStringLiteral("value")).toDouble() == 120.0);
    // Who reads it, and what for.
    CHECK_FALSE(exposure.value(QStringLiteral("read_by")).toArray().isEmpty());
    CHECK(records[2].toObject().value(QStringLiteral("text")) == QStringLiteral("first step"));
    // The writer's records with their reasons, and the properties.
    const QJsonArray written = read.value(QStringLiteral("written_by_writer")).toArray();
    REQUIRE(written.size() >= 4);
    CHECK(written[0].toObject().value(QStringLiteral("name")) == QStringLiteral("SIMPLE"));
    CHECK_FALSE(written[0].toObject().value(QStringLiteral("reason")).toString().isEmpty());
    bool width = false;
    for (const QJsonValue property : read.value(QStringLiteral("properties")).toArray()) {
        if (property.toObject().value(QStringLiteral("identifier")) ==
            QStringLiteral("Image:Width")) {
            width = property.toObject().value(QStringLiteral("value")) == QStringLiteral("31");
        }
    }
    CHECK(width);
    CHECK(session.document().history().empty());
    // What the header suggests for the colour calibration's camera: it names none.
    const QJsonArray suggestions = read.value(QStringLiteral("camera_suggestions")).toArray();
    REQUIRE(suggestions.size() == 1);
    CHECK(suggestions[0].toObject().value(QStringLiteral("topic")) == QStringLiteral("sensor"));
    CHECK(suggestions[0].toObject().value(QStringLiteral("status")) == QStringLiteral("unknown"));
    CHECK_FALSE(suggestions[0].toObject().contains(QStringLiteral("parameters")));

    // One step that the user can undo; the pixels stay.
    const auto pixels = session.image();
    const QJsonObject edited = fixture.success(
        QStringLiteral("edit_image_header"),
        image_arguments(id, {{QStringLiteral("edits"),
                              QStringLiteral("set FILTER = 'Ha' / filter used\nremove HISTORY")}}));
    CHECK(edited.value(QStringLiteral("history_position")) == 1);
    const QJsonArray after = edited.value(QStringLiteral("records")).toArray();
    REQUIRE(after.size() == 3);
    CHECK(after[2].toObject().value(QStringLiteral("name")) == QStringLiteral("FILTER"));
    REQUIRE(session.document().history().size() == 1);
    CHECK(session.document().history().back().kind == starbench::StepKind::set_metadata);
    CHECK(identical(*session.image(), *pixels));
    CHECK(fixture.logged(QStringLiteral("edits the header of")));

    // Refused with the reason, and nothing changes.
    CHECK(fixture
              .failure(QStringLiteral("edit_image_header"),
                       image_arguments(
                           id, {{QStringLiteral("edits"), QStringLiteral("rename AIRMASS to X")}}))
              .contains(QStringLiteral("the header has no AIRMASS")));
    CHECK(fixture
              .failure(QStringLiteral("edit_image_header"),
                       image_arguments(
                           id, {{QStringLiteral("edits"), QStringLiteral("set NAXIS1 = 3")}}))
              .contains(QStringLiteral("NAXIS1")));
    CHECK(fixture
              .failure(
                  QStringLiteral("edit_image_header"),
                  image_arguments(id, {{QStringLiteral("edits"), QStringLiteral("frobnicate X")}}))
              .contains(QStringLiteral("mistake")));
    CHECK(session.document().history().size() == 1);

    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(session.document().metadata().keywords.size() == 3);
    CHECK(session.document().metadata().keywords[2].name == "HISTORY");

    // A mosaic pattern and a camera give the parameters that take them.
    fixture.success(QStringLiteral("edit_image_header"),
                    image_arguments(id, {{QStringLiteral("edits"),
                                          QStringLiteral("set BAYERPAT = 'RGGB'\nset INSTRUME = "
                                                         "'ZWO ASI2600MC Pro'")}}));
    const QJsonArray found = fixture.success(QStringLiteral("image_header"), image_arguments(id))
                                 .value(QStringLiteral("camera_suggestions"))
                                 .toArray();
    REQUIRE(found.size() == 2);
    CHECK(found[0].toObject().value(QStringLiteral("certain")) == true);
    CHECK(found[1]
              .toObject()
              .value(QStringLiteral("parameters"))
              .toObject()
              .value(QStringLiteral("colour_sensor")) == QStringLiteral("spcc.sony_imx571"));
}

TEST_CASE("mcp tools: apply_process keeps the background of gradient_removal",
          "[app][mcp][gradient_removal]") {
    Fixture fixture("kept_model");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(160, 120, 3), "g.fits"));
    ImageSession& session = fixture.session(id);
    const Image original = *session.image();
    const auto removal = [&](const QString& keep, QJsonObject parameters = {}) {
        QJsonObject arguments =
            apply_arguments(id, QStringLiteral("gradient_removal"), std::move(parameters));
        arguments.insert(QStringLiteral("keep_model"), keep);
        return arguments;
    };

    // As a layer that corrects: one step, the layer as it was, the correction above it.
    fixture.success(QStringLiteral("apply_process"), removal(QStringLiteral("layer")));
    const starbench::Document& document = session.document();
    REQUIRE(document.layer_count() == 2);
    CHECK(document.history().size() == 1);
    CHECK(identical(*document.layer_at(0).pixels(), original));
    CHECK(document.layer_at(1).blend_mode() == starbench::BlendMode::subtract);
    const QJsonArray layers = fixture.success(QStringLiteral("list_layers"), image_arguments(id))
                                  .value(QStringLiteral("layers"))
                                  .toArray();
    CHECK(layers.size() == 2);
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    CHECK(document.layer_count() == 1);

    // As a separate image: the image corrected, the model opens beside it, and the result names
    // it.
    const McpToolResult separate =
        fixture.call(QStringLiteral("apply_process"), removal(QStringLiteral("separate_image")));
    REQUIRE_FALSE(separate.error);
    CHECK(document.layer_count() == 1);
    REQUIRE(fixture.window.image_windows().size() == 2);
    const QJsonArray opened =
        separate.structured.toObject().value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    const QString model_name = fixture.window.image_windows().back()->session().name();
    CHECK(opened[0].toObject().value(QStringLiteral("name")) == model_name);
    CHECK(opened[0].toObject().value(QStringLiteral("id")).toInt() == id + 1);
    CHECK(Fixture::summary(separate).endsWith(
        QStringLiteral("Opened image %1 (%2).").arg(id + 1).arg(model_name)));

    // Refused: a word that is none of the choices, and a result that is no corrected image.
    CHECK(fixture.failure(QStringLiteral("apply_process"), removal(QStringLiteral("beside")))
              .contains(QStringLiteral("keep_model must be")));
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       removal(QStringLiteral("layer"),
                               {{QStringLiteral("result"), QStringLiteral("background")}}))
              .contains(QStringLiteral("fits no model to keep")));
}

TEST_CASE("mcp tools: statistical_stretch returns what its black points clipped", "[app][mcp]") {
    Fixture fixture("black_points");
    const Image image = starbench::app::test::linear_image(97, 61, 3, 9);
    const int id = fixture.open(fixture.write(image, "sky.fits"));
    for (const char* channels : {"each", "luminance"}) {
        INFO(channels);
        starbench::ParameterSet parameters =
            starbench::find_process("statistical_stretch")->default_parameters();
        parameters.set("channels", std::string(channels));
        // Measured on the image before the stretch, as the process measured it.
        const starbench::BlackPointClipping expected =
            starbench::statistical_stretch_clipping(image, parameters);
        const QJsonObject applied =
            fixture.success(QStringLiteral("apply_process"),
                            apply_arguments(id, QStringLiteral("statistical_stretch"),
                                            starbench::app::mcp_parameter_values(parameters)));
        const QJsonArray points = applied.value(QStringLiteral("black_points")).toArray();
        REQUIRE(static_cast<std::size_t>(points.size()) == expected.black_points.size());
        for (std::size_t i = 0; i < expected.black_points.size(); ++i) {
            const starbench::BlackPointClip& clip = expected.black_points[i];
            const QJsonObject point = points[static_cast<qsizetype>(i)].toObject();
            CHECK(point.value(QStringLiteral("subject")).toString() == to_qstring(clip.subject));
            CHECK(point.value(QStringLiteral("black_point")).toDouble() == clip.black_point);
            CHECK(point.value(QStringLiteral("clipped")).toInteger() ==
                  static_cast<qint64>(clip.clipped));
            CHECK(point.value(QStringLiteral("counted")).toInteger() ==
                  static_cast<qint64>(clip.counted));
            CHECK(point.value(QStringLiteral("share")).toDouble() == clip.share());
        }
        fixture.success(QStringLiteral("undo"), image_arguments(id));
    }
    // Other processes return no black points.
    const QJsonObject other = fixture.success(QStringLiteral("apply_process"),
                                              apply_arguments(id, QStringLiteral("auto_stretch")));
    CHECK_FALSE(other.contains(QStringLiteral("black_points")));
}

TEST_CASE("mcp tools: gradient_removal returns the check of its background model",
          "[app][mcp][gradient_removal]") {
    Fixture fixture("background_model");
    const int filled =
        fixture.open(fixture.write(starbench::app::test::filled_nebula_image(), "filled.fits"));
    const QJsonObject applied =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(filled, QStringLiteral("gradient_removal")));
    const QJsonObject model = applied.value(QStringLiteral("background_model")).toObject();
    CHECK(model.value(QStringLiteral("degree")).toInteger() == 2);
    const QJsonArray channels = model.value(QStringLiteral("channels")).toArray();
    REQUIRE(channels.size() == 1);
    const QJsonObject channel = channels[0].toObject();
    CHECK(channel.value(QStringLiteral("channel")).toString() == QStringLiteral("the image"));
    const double noise = channel.value(QStringLiteral("noise")).toDouble();
    CHECK(noise > 0.0);
    CHECK(channel.value(QStringLiteral("range")).toDouble() >= 3.0 * noise);
    CHECK(channel.value(QStringLiteral("depth")).toDouble() >= 0.4 * noise);
    CHECK(channel.value(QStringLiteral("warned")).toBool());
    // The warning in English, with the figures and what to try.
    const QJsonArray warnings = model.value(QStringLiteral("warnings")).toArray();
    REQUIRE(warnings.size() == 1);
    const QString warning = warnings[0].toString();
    CHECK(warning.startsWith(QStringLiteral("Gradient Removal: the background model of the image "
                                            "may hold light of an object")));
    CHECK(warning.contains(QStringLiteral("noise widths (")));
    CHECK(warning.contains(QStringLiteral("a lower degree or Gradient Removal by Reference")));

    // Kept as a layer that corrects: the same check.
    fixture.success(QStringLiteral("undo"), image_arguments(filled));
    QJsonObject as_layer = apply_arguments(filled, QStringLiteral("gradient_removal"));
    as_layer.insert(QStringLiteral("keep_model"), QStringLiteral("layer"));
    const QJsonObject layered = fixture.success(QStringLiteral("apply_process"), as_layer);
    const QJsonObject layer_model = layered.value(QStringLiteral("background_model")).toObject();
    CHECK(layer_model.value(QStringLiteral("warnings")).toArray().size() == 1);

    // The nebula in red only, smooth sky in green, no finite sample in blue: red and green in
    // that order, only red warned, one warning naming it.
    starbench::Image colour(300, 200, 3);
    const starbench::Image red = starbench::app::test::filled_nebula_image();
    const starbench::Image green = starbench::app::test::filled_nebula_image(false);
    for (std::size_t y = 0; y < 200; ++y) {
        for (std::size_t x = 0; x < 300; ++x) {
            colour.at(x, y, 0) = red.at(x, y);
            colour.at(x, y, 1) = green.at(x, y);
            colour.at(x, y, 2) = std::numeric_limits<float>::quiet_NaN();
        }
    }
    const int mixed = fixture.open(fixture.write(colour, "mixed.fits"));
    const QJsonObject per_channel =
        fixture
            .success(QStringLiteral("apply_process"),
                     apply_arguments(mixed, QStringLiteral("gradient_removal")))
            .value(QStringLiteral("background_model"))
            .toObject();
    const QJsonArray two = per_channel.value(QStringLiteral("channels")).toArray();
    REQUIRE(two.size() == 2);
    CHECK(two[0].toObject().value(QStringLiteral("channel")).toString() ==
          QStringLiteral("the red channel"));
    CHECK(two[0].toObject().value(QStringLiteral("warned")).toBool());
    CHECK(two[1].toObject().value(QStringLiteral("channel")).toString() ==
          QStringLiteral("the green channel"));
    CHECK_FALSE(two[1].toObject().value(QStringLiteral("warned")).toBool());
    const QJsonArray one = per_channel.value(QStringLiteral("warnings")).toArray();
    REQUIRE(one.size() == 1);
    CHECK(one[0].toString().contains(QStringLiteral("the background model of the red channel")));

    // A plain sky: the figures, and no warning.
    const int plain =
        fixture.open(fixture.write(starbench::app::test::linear_image(160, 120, 3), "plain.fits"));
    const QJsonObject quiet =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(plain, QStringLiteral("gradient_removal")));
    const QJsonObject checked = quiet.value(QStringLiteral("background_model")).toObject();
    CHECK(checked.value(QStringLiteral("channels")).toArray().size() == 3);
    for (const QJsonValue& value : checked.value(QStringLiteral("channels")).toArray()) {
        CHECK_FALSE(value.toObject().value(QStringLiteral("warned")).toBool());
    }
    CHECK(checked.value(QStringLiteral("warnings")).toArray().isEmpty());
    // The flexible surface is not checked; other processes return no check.
    const QJsonObject flexible =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(plain, QStringLiteral("gradient_removal"),
                                        {{QStringLiteral("model"), QStringLiteral("flexible")}}));
    CHECK_FALSE(flexible.contains(QStringLiteral("background_model")));
    const QJsonObject other = fixture.success(
        QStringLiteral("apply_process"), apply_arguments(plain, QStringLiteral("auto_stretch")));
    CHECK_FALSE(other.contains(QStringLiteral("background_model")));
}

TEST_CASE("mcp tools: halo_removal returns what it measured", "[app][mcp][halo_removal]") {
    Fixture fixture("halo");
    const int plain =
        fixture.open(fixture.write(starbench::app::test::linear_image(160, 120, 3), "plain.fits"));
    const QJsonObject applied = fixture.success(
        QStringLiteral("apply_process"), apply_arguments(plain, QStringLiteral("halo_removal"),
                                                         {{QStringLiteral("x"), 80.5},
                                                          {QStringLiteral("y"), 60.5},
                                                          {QStringLiteral("reach"), 30.0}}));
    const QJsonObject halo = applied.value(QStringLiteral("halo")).toObject();
    REQUIRE_FALSE(halo.isEmpty());
    CHECK(halo.value(QStringLiteral("measured")).toBool());
    CHECK(std::abs(halo.value(QStringLiteral("star_x")).toDouble() - 80.5) <= 16.0);
    CHECK(halo.value(QStringLiteral("reach")).toDouble() == 30.0);
    CHECK_FALSE(halo.value(QStringLiteral("reach_automatic")).toBool());
    const QJsonArray channels = halo.value(QStringLiteral("channels")).toArray();
    REQUIRE(channels.size() == 3);
    CHECK(channels[0].toObject().value(QStringLiteral("channel")).toString() ==
          QStringLiteral("the red channel"));
    const QJsonArray rings = halo.value(QStringLiteral("rings")).toArray();
    REQUIRE(rings.size() > 3);
    const QJsonObject ring = rings[0].toObject();
    CHECK(ring.value(QStringLiteral("median")).toArray().size() == 3);
    CHECK(ring.value(QStringLiteral("model")).toArray().size() == 3);
    CHECK(halo.value(QStringLiteral("warnings")).isArray());
    CHECK(halo.value(QStringLiteral("fitted")).toBool());
    CHECK(halo.value(QStringLiteral("alpha")).isDouble());
    CHECK(halo.value(QStringLiteral("blend_radius")).isDouble());
    // Each channel's own fit, here the shared shape's; the profile of the summed channels.
    const QJsonObject first_channel = channels[0].toObject();
    CHECK(first_channel.value(QStringLiteral("fitted")).toBool());
    CHECK(first_channel.value(QStringLiteral("alpha")).toDouble() ==
          halo.value(QStringLiteral("alpha")).toDouble());
    CHECK(first_channel.value(QStringLiteral("blend_radius")).isDouble());
    int summed = 0;
    for (const QJsonValue& each : rings) {
        summed += each.toObject().value(QStringLiteral("shared_median")).isDouble() ? 1 : 0;
    }
    CHECK(summed > 3);
    // Without Reflection disc there is no disc, and the rings have no disc's part.
    CHECK(halo.value(QStringLiteral("disc")).isNull());
    CHECK(ring.value(QStringLiteral("disc")).toArray().isEmpty());
    // With it, on a sky that holds none: sought, not found, nothing of it subtracted, and said.
    fixture.success(QStringLiteral("undo"), image_arguments(plain));
    const QJsonObject sought = fixture
                                   .success(QStringLiteral("apply_process"),
                                            apply_arguments(plain, QStringLiteral("halo_removal"),
                                                            {{QStringLiteral("x"), 80.5},
                                                             {QStringLiteral("y"), 60.5},
                                                             {QStringLiteral("reach"), 30.0},
                                                             {QStringLiteral("disc"), true}}))
                                   .value(QStringLiteral("halo"))
                                   .toObject();
    const QJsonObject disc = sought.value(QStringLiteral("disc")).toObject();
    REQUIRE_FALSE(disc.isEmpty());
    CHECK_FALSE(disc.value(QStringLiteral("found")).toBool());
    CHECK(disc.value(QStringLiteral("bound")).toDouble() == 32.0);
    CHECK(disc.value(QStringLiteral("start_x")).isDouble());
    CHECK(disc.value(QStringLiteral("at_bound")).isBool());
    for (const QJsonValue& amplitude : disc.value(QStringLiteral("amplitude")).toArray()) {
        CHECK(amplitude.toDouble() == 0.0);
    }
    const QJsonObject first_ring = sought.value(QStringLiteral("rings")).toArray()[0].toObject();
    CHECK(first_ring.value(QStringLiteral("disc")).toArray().size() == 3);
    bool said = false;
    for (const QJsonValue& warning : sought.value(QStringLiteral("warnings")).toArray()) {
        said = said || warning.toString().contains(QStringLiteral("no reflection disc"));
    }
    CHECK(said);
    // A reach beyond the frame leaves no sky to measure: not measured, with warnings, and what
    // was not measured is null.
    fixture.success(QStringLiteral("undo"), image_arguments(plain));
    const QJsonObject beyond = fixture
                                   .success(QStringLiteral("apply_process"),
                                            apply_arguments(plain, QStringLiteral("halo_removal"),
                                                            {{QStringLiteral("x"), 80.5},
                                                             {QStringLiteral("y"), 60.5},
                                                             {QStringLiteral("reach"), 5000.0}}))
                                   .value(QStringLiteral("halo"))
                                   .toObject();
    CHECK_FALSE(beyond.value(QStringLiteral("measured")).toBool());
    CHECK_FALSE(beyond.value(QStringLiteral("fitted")).toBool());
    CHECK(beyond.value(QStringLiteral("alpha")).isNull());
    CHECK(beyond.value(QStringLiteral("blend_radius")).isNull());
    const QJsonObject red = beyond.value(QStringLiteral("channels")).toArray()[0].toObject();
    CHECK(red.value(QStringLiteral("background")).isNull());
    CHECK(red.value(QStringLiteral("amplitude")).isNull());
    CHECK_FALSE(red.value(QStringLiteral("fitted")).toBool());
    CHECK(red.value(QStringLiteral("blend_radius")).isNull());
    // The single bright pixels of the image are no stars (a hot pixel never takes a star's
    // place): no star, the edge, and no sky.
    const QJsonArray warnings = beyond.value(QStringLiteral("warnings")).toArray();
    REQUIRE(warnings.size() == 3);
    CHECK(warnings[0].toString().contains(QStringLiteral("no star stands out")));
    CHECK(warnings[1].toString().contains(QStringLiteral("crosses the edge of the frame")));
    CHECK(warnings[2].toString().startsWith(
        QStringLiteral("Halo Removal: the halo could not be measured: fewer than 3 pixels of "
                       "sky")));
    // A position outside the image is refused.
    const QString refused = fixture.failure(
        QStringLiteral("apply_process"),
        apply_arguments(plain, QStringLiteral("halo_removal"),
                        {{QStringLiteral("x"), 1000.0}, {QStringLiteral("y"), 60.0}}));
    CHECK(refused.contains(QStringLiteral("lies outside the image of 160 x 120 pixels")));
    // Several stars: every star's own findings, and how they were separated.
    const QJsonObject several =
        fixture
            .success(QStringLiteral("apply_process"),
                     apply_arguments(plain, QStringLiteral("halo_removal"),
                                     {{QStringLiteral("x"), 80.5},
                                      {QStringLiteral("y"), 60.5},
                                      {QStringLiteral("more_stars"), QStringLiteral("40.5, 30.5")},
                                      {QStringLiteral("star_shape"), QStringLiteral("shared")},
                                      {QStringLiteral("reach"), 20.0}}))
            .value(QStringLiteral("halo"))
            .toObject();
    const QJsonArray stars = several.value(QStringLiteral("stars")).toArray();
    REQUIRE(stars.size() == 2);
    CHECK(stars[0].toObject().value(QStringLiteral("index")).toInt() == 0);
    CHECK(stars[1].toObject().value(QStringLiteral("index")).toInt() == 1);
    CHECK(stars[1].toObject().value(QStringLiteral("same_as")).isNull());
    CHECK(stars[1].toObject().value(QStringLiteral("rings")).isArray());
    CHECK(stars[1].toObject().value(QStringLiteral("warnings")).isArray());
    CHECK(several.value(QStringLiteral("passes")).toInt() >= 1);
    CHECK(several.value(QStringLiteral("settled")).isBool());
    CHECK(several.value(QStringLiteral("shape")).toObject().value(QStringLiteral("used")).isBool());
    CHECK(halo.value(QStringLiteral("stars")).toArray().size() == 1);
    CHECK(halo.value(QStringLiteral("shape")).isNull());
    // Other processes return none.
    const QJsonObject other = fixture.success(
        QStringLiteral("apply_process"), apply_arguments(plain, QStringLiteral("auto_stretch")));
    CHECK_FALSE(other.contains(QStringLiteral("halo")));
}

TEST_CASE("mcp tools: detail_preserving_stretch returns what it measured", "[app][mcp]") {
    Fixture fixture("adaptive_stretch");
    const Image image = starbench::app::test::linear_image(97, 61, 3, 9);
    const int id = fixture.open(fixture.write(image, "sky.fits"));
    starbench::ParameterSet parameters =
        starbench::find_process("detail_preserving_stretch")->default_parameters();
    parameters.set("background_target", 0.2);
    // Measured on the image before the stretch, as the process measured it.
    const starbench::DetailPreservingSettings expected =
        starbench::detail_preserving_stretch_settings(image, parameters);
    const QJsonObject applied =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("detail_preserving_stretch"),
                                        starbench::app::mcp_parameter_values(parameters)));
    const QJsonObject measured = applied.value(QStringLiteral("measured_stretch")).toObject();
    const QJsonArray offsets = measured.value(QStringLiteral("offsets")).toArray();
    REQUIRE(static_cast<std::size_t>(offsets.size()) == expected.offsets.size());
    for (std::size_t c = 0; c < expected.offsets.size(); ++c) {
        CHECK(offsets[static_cast<qsizetype>(c)].toDouble() == expected.offsets[c]);
    }
    CHECK(measured.value(QStringLiteral("sky")).toDouble() == expected.sky);
    CHECK(measured.value(QStringLiteral("noise")).toDouble() == expected.noise);
    CHECK(measured.value(QStringLiteral("black_point")).toDouble() == expected.black_point);
    CHECK(measured.value(QStringLiteral("background")).toDouble() == expected.background);
    CHECK(measured.value(QStringLiteral("midtone")).toDouble() == expected.midtone);
    CHECK(measured.value(QStringLiteral("knee")).toDouble() == expected.knee);
    CHECK(measured.value(QStringLiteral("unchanged")).toBool() == expected.unchanged);
    // Other processes return nothing measured.
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    const QJsonObject other = fixture.success(QStringLiteral("apply_process"),
                                              apply_arguments(id, QStringLiteral("auto_stretch")));
    CHECK_FALSE(other.contains(QStringLiteral("measured_stretch")));
}

TEST_CASE("mcp tools: an adjustment layer of Annotation keeps its objects",
          "[app][mcp][annotate]") {
    Fixture fixture("annotate");
    Image image(160, 120, 3);
    for (float& sample : image.samples()) {
        sample = 0.2F;
    }
    starbench::write_world_coordinates(
        image.metadata(),
        starbench::WorldCoordinates::from_pointing({150.0, 20.0}, 160, 120, 10.0, 0.0, false));
    const int id = fixture.open(fixture.write(image, "solved.fits"));
    ImageSession& session = fixture.session(id);
    const QString objects =
        QStringLiteral("galaxy | NGC 1 | | Invented | 150 | 20 | 3 | 2 | 30 | 9 |\n");
    fixture.success(QStringLiteral("add_adjustment_layer"),
                    apply_arguments(id, QStringLiteral("annotate"),
                                    {{QStringLiteral("objects"), objects}}, {}));
    const starbench::Layer& layer = session.document().layer(session.document().active_layer());
    REQUIRE(layer.parameters());
    CHECK(to_qstring(layer.parameters()->text("objects")) == objects);

    // Without objects, the layer takes those of the catalogue; where it is not stored, the
    // refusal says how to get it, and nothing changes.
    const std::size_t steps = session.document().history().size();
    starbench::set_object_catalogue_folder(fixture.directory / "objects");
    const QString refusal =
        fixture.failure(QStringLiteral("add_adjustment_layer"),
                        apply_arguments(id, QStringLiteral("annotate"), {}, {}));
    CHECK(refusal.contains(QStringLiteral("starbench-cli objects download")));
    CHECK(session.document().history().size() == steps);

    // The figure lines of Chart are not needed: without them the layer is made, keeps that
    // they were not stored, and replays the same without the file.
    fixture.success(QStringLiteral("add_adjustment_layer"),
                    apply_arguments(id, QStringLiteral("annotate"),
                                    {{QStringLiteral("objects"), objects},
                                     {QStringLiteral("style"), QStringLiteral("chart")},
                                     {QStringLiteral("constellation_borders"), false},
                                     {QStringLiteral("constellation_names"), false}},
                                    {}));
    starbench::set_object_catalogue_folder({});
    const starbench::Layer& chart = session.document().layer(session.document().active_layer());
    REQUIRE(chart.parameters());
    CHECK(chart.parameters()->boolean("constellation_lines"));
    CHECK(chart.parameters()->text("figures") == starbench::figure_list_not_stored);
}

namespace {

/// A grey image whose sample at pixel (i, j) is base + slope * (i + 0.5): bilinear sampling
/// gives base + slope * x exactly between the centres.
Image ramp_image(std::size_t width, std::size_t height, double base, double slope) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.samples()[y * width + x] =
                static_cast<float>(base + slope * (static_cast<double>(x) + 0.5));
        }
    }
    return image;
}

/// The external tools as the tests found them, also when a check fails.
struct ExternalToolsRestored {
    ExternalToolsRestored() = default;
    ExternalToolsRestored(const ExternalToolsRestored&) = delete;
    ExternalToolsRestored& operator=(const ExternalToolsRestored&) = delete;
    ExternalToolsRestored(ExternalToolsRestored&&) = delete;
    ExternalToolsRestored& operator=(ExternalToolsRestored&&) = delete;
    ~ExternalToolsRestored() {
        for (const auto& tool : starbench::external_tools()) {
            starbench::set_external_tool_path(tool.identifier, {});
        }
        starbench::app::test::withdraw_licences();
    }
};

} // namespace

namespace {

/// While it holds, every thread of the pool waits: a step that starts cannot run its work, so
/// that it is still running when the test looks at it.
class PoolGate {
  public:
    explicit PoolGate(QThreadPool& pool) : threads_(pool.maxThreadCount()) {
        for (int i = 0; i < threads_; ++i) {
            pool.start([this] {
                ++waiting_;
                gate_.acquire();
                ++left_;
            });
        }
        while (waiting_.load() < threads_) {
            QThread::yieldCurrentThread();
        }
    }
    PoolGate(const PoolGate&) = delete;
    PoolGate& operator=(const PoolGate&) = delete;
    PoolGate(PoolGate&&) = delete;
    PoolGate& operator=(PoolGate&&) = delete;
    /// Waits until every worker has left the gate: they use its members until then.
    ~PoolGate() {
        release();
        while (left_.load() < threads_) {
            QThread::yieldCurrentThread();
        }
    }

    void release() {
        if (!released_) {
            released_ = true;
            gate_.release(threads_);
        }
    }

  private:
    int threads_;
    QSemaphore gate_;
    std::atomic<int> waiting_{0};
    std::atomic<int> left_{0};
    bool released_ = false;
};

/// A call that the test does not wait for; its result once it has one, and with cancel the way
/// to cancel it that the protocol gets (empty for a call that cannot be cancelled).
std::shared_ptr<std::optional<McpToolResult>> start_call(Fixture& fixture, const QString& tool,
                                                         const QJsonObject& arguments,
                                                         std::function<void()>* cancel = nullptr) {
    auto result = std::make_shared<std::optional<McpToolResult>>();
    std::function<void()> stop = fixture.tools.call(
        tool, arguments, fixture.client, [result](McpToolResult value) { *result = value; });
    if (cancel != nullptr) {
        *cancel = std::move(stop);
    }
    return result;
}

/// Lets the events that are due run, without waiting for time to pass.
void run_due_events() {
    for (int i = 0; i < 20; ++i) {
        QCoreApplication::processEvents();
    }
}

} // namespace

TEST_CASE("mcp tools: pixel_math and the bridges say what lies outside 0 to 1",
          "[app][mcp][range]") {
    const ExternalToolsRestored restored;
    Fixture fixture("sample_range");
    Image image(512, 512, 1);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    image.at(3, 4) = 45.6F;
    image.at(5, 6) = -0.5F;
    const int id = fixture.open(fixture.write(image, "range.fits"));

    // Pixel Math, whose result leaves 0 to 1: the counts, the extremes and the warning.
    const QJsonObject tripled =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("pixel_math"),
                                        {{QStringLiteral("expression"), QStringLiteral("v * 2")}}));
    const QJsonObject range = tripled.value(QStringLiteral("sample_range")).toObject();
    CHECK(range.value(QStringLiteral("kind")) == QStringLiteral("computed"));
    CHECK_FALSE(range.contains(QStringLiteral("tool")));
    CHECK(range.value(QStringLiteral("above")).toInteger() == 1);
    CHECK(range.value(QStringLiteral("highest")).toDouble() == static_cast<double>(91.2F));
    CHECK(range.value(QStringLiteral("below")).toInteger() == 1);
    CHECK(range.value(QStringLiteral("lowest")).toDouble() == -1.0);
    CHECK(range.value(QStringLiteral("infinite")).toInteger() == 0);
    CHECK(range.value(QStringLiteral("without_value")).toInteger() == 0);
    const QJsonArray warnings = range.value(QStringLiteral("warnings")).toArray();
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0].toString() ==
          QStringLiteral("Pixel Math: the expression gave samples outside 0 to 1, counted over the "
                         "whole image before any selection or mask: 1 sample above 1 (the "
                         "highest 91.2) and 1 below 0 (the lowest -1). Where the image takes them "
                         "it keeps them, but the display and files of integer samples show them "
                         "as 1 and 0, and many processes take samples from 0 to 1. To keep the "
                         "result within 0 to 1, write the expression inside clamp(..., 0, 1). "
                         "Scaling it down, as (...) / 92 does, brings the samples above 1 within "
                         "0 to 1 but leaves those below 0 below it."));
    fixture.success(QStringLiteral("undo"), image_arguments(id));

    // Within 0 to 1: nothing said.
    const QJsonObject clamped = fixture.success(
        QStringLiteral("apply_process"),
        apply_arguments(id, QStringLiteral("pixel_math"),
                        {{QStringLiteral("expression"), QStringLiteral("clamp(v, 0, 1)")}}));
    CHECK_FALSE(clamped.contains(QStringLiteral("sample_range")));
    fixture.success(QStringLiteral("undo"), image_arguments(id));

    // As an adjustment layer, and when its settings change: what the layer changed found, not
    // the layer above it, which the change computes again.
    const auto layer_of = [&](const char* text) {
        return fixture.success(
            QStringLiteral("add_adjustment_layer"),
            apply_arguments(id, QStringLiteral("pixel_math"),
                            {{QStringLiteral("expression"), QString::fromLatin1(text)}},
                            QString()));
    };
    const auto set_expression = [&](qint64 layer, const char* text) {
        return fixture.success(
            QStringLiteral("change_layer"),
            {{QStringLiteral("image"), id},
             {QStringLiteral("layer"), layer},
             {QStringLiteral("action"), QStringLiteral("set_parameters")},
             {QStringLiteral("parameters"),
              QJsonObject{{QStringLiteral("expression"), QString::fromLatin1(text)}}}});
    };
    const QJsonObject layered = layer_of("1 / (v - 0.25)");
    const QJsonObject layer_range = layered.value(QStringLiteral("sample_range")).toObject();
    CHECK(layer_range.value(QStringLiteral("kind")) == QStringLiteral("computed"));
    CHECK(layer_range.value(QStringLiteral("infinite")).toInteger() == 512 * 512 - 2);
    CHECK(layer_range.value(QStringLiteral("warnings")).toArray().size() == 2);
    ImageSession& session = fixture.session(id);
    const auto lower = static_cast<qint64>(session.document().active_layer());
    // Above it, v + 10: 1 / 45.35 + 10 and 1 / -0.75 + 10 above 1, the infinite ones its input's.
    const QJsonObject upper_range =
        layer_of("v + 10").value(QStringLiteral("sample_range")).toObject();
    CHECK(upper_range.value(QStringLiteral("above")).toInteger() == 2);
    CHECK(upper_range.value(QStringLiteral("infinite")).toInteger() == 0);
    // The lower one at v * 0.5: 22.8 and -0.25 are its own; the upper one has 262144 above 1.
    const QJsonObject changed = set_expression(lower, "v * 0.5");
    const QJsonObject lower_range = changed.value(QStringLiteral("sample_range")).toObject();
    CHECK(lower_range.value(QStringLiteral("above")).toInteger() == 1);
    CHECK(lower_range.value(QStringLiteral("highest")).toDouble() == static_cast<double>(22.8F));
    CHECK(lower_range.value(QStringLiteral("below")).toInteger() == 1);
    CHECK(lower_range.value(QStringLiteral("lowest")).toDouble() == -0.25);
    // Within 0 to 1: nothing, from the layer above neither, in the result or in the console.
    const QJsonObject quiet = set_expression(lower, "clamp(v, 0, 1)");
    CHECK_FALSE(quiet.contains(QStringLiteral("sample_range")));
    CHECK_FALSE(fixture.logged(QStringLiteral("(the highest 11)")));
    for (int step = 0; step < 4; ++step) {
        fixture.success(QStringLiteral("undo"), image_arguments(id));
    }

    // A new image: the warnings among the messages, and the counts.
    const QJsonObject made =
        fixture.success(QStringLiteral("apply_process"),
                        {{QStringLiteral("image"), id},
                         {QStringLiteral("process"), QStringLiteral("pixel_math")},
                         {QStringLiteral("parameters"),
                          QJsonObject{{QStringLiteral("expression"), QStringLiteral("v * 3")}}},
                         {QStringLiteral("new_image"), true}});
    const QJsonArray messages = made.value(QStringLiteral("messages")).toArray();
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].toString().contains(QStringLiteral("1 sample above 1 (the highest 136.8)")));
    const QJsonObject made_range = made.value(QStringLiteral("sample_range")).toObject();
    CHECK(made_range.value(QStringLiteral("kind")) == QStringLiteral("computed"));
    CHECK(made_range.value(QStringLiteral("above")).toInteger() == 1);
    CHECK(made_range.value(QStringLiteral("highest")).toDouble() ==
          // 45.6F * 3 in double, rounded to float once.
          static_cast<double>(static_cast<float>(static_cast<double>(45.6F) * 3.0)));
    CHECK(made_range.value(QStringLiteral("below")).toInteger() == 1);
    CHECK(made_range.value(QStringLiteral("lowest")).toDouble() == -1.5);
    CHECK(made_range.value(QStringLiteral("warnings")).toArray() == messages);

    // A step that the document refuses (a mask outside 0 to 1) says nothing of what Pixel Math
    // gave.
    const qint64 bottom = static_cast<qint64>(session.document().layer_at(0).id());
    fixture.success(
        QStringLiteral("change_layer"),
        image_arguments(id, {{QStringLiteral("layer"), bottom},
                             {QStringLiteral("action"), QStringLiteral("add_mask_showing_all")}}));
    fixture.success(QStringLiteral("change_layer"),
                    image_arguments(id, {{QStringLiteral("layer"), bottom},
                                         {QStringLiteral("action"), QStringLiteral("set_active")},
                                         {QStringLiteral("mask"), true}}));
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       apply_arguments(id, QStringLiteral("pixel_math"),
                                       {{QStringLiteral("expression"), QStringLiteral("2")}}))
              .contains(QStringLiteral("a value outside 0 to 1")));
    CHECK_FALSE(fixture.logged(QStringLiteral("(the highest 2).")));
    fixture.success(QStringLiteral("change_layer"),
                    image_arguments(id, {{QStringLiteral("layer"), bottom},
                                         {QStringLiteral("action"), QStringLiteral("set_active")},
                                         {QStringLiteral("mask"), false}}));

    // StarNet2 takes 0 to 1 only: what was limited, and that the tool's result lacks it.
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const QJsonObject removed =
        fixture.success(QStringLiteral("apply_process"),
                        apply_arguments(id, QStringLiteral("starnet_star_removal"), {}, QString()));
    const QJsonObject limited = removed.value(QStringLiteral("sample_range")).toObject();
    CHECK(limited.value(QStringLiteral("kind")) == QStringLiteral("limited"));
    CHECK(limited.value(QStringLiteral("tool")) == QStringLiteral("StarNet2"));
    CHECK(limited.value(QStringLiteral("above")).toInteger() == 1);
    CHECK(limited.value(QStringLiteral("highest")).toDouble() == static_cast<double>(45.6F));
    CHECK(limited.value(QStringLiteral("below")).toInteger() == 1);
    CHECK(limited.value(QStringLiteral("lowest")).toDouble() == -0.5);
    const QJsonArray said = limited.value(QStringLiteral("warnings")).toArray();
    REQUIRE(said.size() == 1);
    CHECK(said[0].toString().contains(QStringLiteral("The tool worked on the limited image, so "
                                                     "what lay above 1 or below 0 is lost to its "
                                                     "result.")));
    CHECK(said[0].toString().contains(QStringLiteral("v / 46 before and v * 46 after")));
}

TEST_CASE("mcp tools: cancel_step stops the step on an image, whoever started it",
          "[app][mcp][cancel]") {
    const ExternalToolsRestored restored;
    Fixture fixture("cancel_step");
    // A bridge looks for the stop before it runs its program, wherever its work starts.
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::Process& starnet = starbench::app::test::process("starnet_star_removal");
    const auto step_of = [&] {
        const QJsonObject image = fixture.success(QStringLiteral("list_images"))
                                      .value(QStringLiteral("images"))
                                      .toArray()
                                      .first()
                                      .toObject();
        return image.value(QStringLiteral("step")).toObject();
    };

    // Nothing runs: nothing to stop.
    const QJsonObject idle = fixture.success(QStringLiteral("cancel_step"), image_arguments(id));
    CHECK(idle.value(QStringLiteral("state")) == QStringLiteral("idle"));
    CHECK(step_of().isEmpty());

    {
        // A step that the user started in a window: list_images says what runs, where, since
        // when, who started it and that it can be stopped.
        PoolGate gate(fixture.pool);
        QObject user;
        QSignalSpy ended(&session, &ImageSession::step_finished);
        REQUIRE(session.apply(&user, starnet, starnet.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        const QJsonObject step = step_of();
        CHECK(step.value(QStringLiteral("text")) == session.busy_text());
        CHECK(step.value(QStringLiteral("text")) ==
              QStringLiteral("Star Removal (StarNet) is running"));
        // StarNet runs its network where it finds a graphics card, whatever device was chosen.
        CHECK(step.value(QStringLiteral("device")).isNull());
        CHECK(step.value(QStringLiteral("tool_device")) == QStringLiteral("tool_chooses"));
        CHECK(QDateTime::fromString(step.value(QStringLiteral("started")).toString(), Qt::ISODate)
                  .isValid());
        CHECK(step.value(QStringLiteral("seconds")).toDouble() >= 0.0);
        CHECK(step.value(QStringLiteral("can_cancel")) == true);
        CHECK(step.value(QStringLiteral("started_by")) == QStringLiteral("program"));
        CHECK_FALSE(step.contains(QStringLiteral("cancel_asked_seconds_ago")));
        CHECK_FALSE(step.contains(QStringLiteral("waiting_for")));

        // close_image refuses a busy image and says how to stop its step.
        CHECK(fixture.failure(QStringLiteral("close_image"), image_arguments(id))
                  .contains(QStringLiteral("cancel_step")));

        // Without waiting, the step was asked to stop and still runs: its work has not started.
        const QJsonObject stopping =
            fixture.success(QStringLiteral("cancel_step"),
                            image_arguments(id, {{QStringLiteral("wait_seconds"), 0}}));
        CHECK(stopping.value(QStringLiteral("state")) == QStringLiteral("stopping"));
        CHECK(stopping.value(QStringLiteral("step"))
                  .toObject()
                  .contains(QStringLiteral("cancel_asked_seconds_ago")));
        CHECK(session.busy());
        CHECK(step_of().contains(QStringLiteral("cancel_asked_seconds_ago")));

        // Asked again later: the answer says how long ago it was first asked.
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const QString again =
            Fixture::text(fixture.call(QStringLiteral("cancel_step"),
                                       image_arguments(id, {{QStringLiteral("wait_seconds"), 0}})));
        const QRegularExpressionMatch ago =
            QRegularExpression(QStringLiteral("asked to stop ([0-9.]+) s ago")).match(again);
        REQUIRE(ago.hasMatch());
        CHECK(ago.captured(1).toDouble() >= 0.3);

        // A short wait answers when it is over, not sooner, while the step cannot end (the pool
        // is held).
        const auto asked = std::chrono::steady_clock::now();
        const auto short_wait =
            start_call(fixture, QStringLiteral("cancel_step"),
                       image_arguments(id, {{QStringLiteral("wait_seconds"), 0.2}}));
        REQUIRE(wait_until([&] { return short_wait->has_value(); }));
        CHECK(std::chrono::steady_clock::now() - asked >= std::chrono::milliseconds(200));
        CHECK((*short_wait)->structured.toObject().value(QStringLiteral("state")) ==
              QStringLiteral("stopping"));
        CHECK(session.busy());

        // With a longer wait, it answers when the step has ended, not before.
        const auto stopped =
            start_call(fixture, QStringLiteral("cancel_step"), image_arguments(id));
        run_due_events();
        CHECK_FALSE(stopped->has_value());
        gate.release();
        REQUIRE(wait_until([&] { return stopped->has_value(); }));
        REQUIRE_FALSE((*stopped)->error);
        const QJsonObject answer = (*stopped)->structured.toObject();
        CHECK(answer.value(QStringLiteral("state")) == QStringLiteral("cancelled"));
        CHECK(answer.value(QStringLiteral("outcome")) == QStringLiteral("cancelled"));
        CHECK(answer.value(QStringLiteral("message"))
                  .toString()
                  .contains(QStringLiteral("was cancelled")));
        CHECK_FALSE(session.busy());
        REQUIRE(ended.count() == 1);
        CHECK(ended.first().at(0).value<QObject*>() == &user);
        CHECK(fixture.logged(QStringLiteral("Assistant tester stops the step on field")));
    }

    {
        // A step of an assistant's call that its client no longer waits for.
        PoolGate gate(fixture.pool);
        const auto applied =
            start_call(fixture, QStringLiteral("apply_process"),
                       apply_arguments(id, QStringLiteral("starnet_star_removal")));
        REQUIRE(session.busy());
        const QJsonObject step = step_of();
        CHECK(step.value(QStringLiteral("started_by")) == QStringLiteral("mcp"));
        CHECK(step.value(QStringLiteral("client")) == QStringLiteral("tester"));
        CHECK(step.value(QStringLiteral("tool")) == QStringLiteral("apply_process"));
        const auto stopped =
            start_call(fixture, QStringLiteral("cancel_step"), image_arguments(id));
        gate.release();
        REQUIRE(wait_until([&] { return stopped->has_value() && applied->has_value(); }));
        CHECK((*stopped)->structured.toObject().value(QStringLiteral("state")) ==
              QStringLiteral("cancelled"));
        // The call that started it ends with the stop.
        CHECK((*applied)->error);
        CHECK(Fixture::text(**applied).contains(QStringLiteral("was cancelled")));
    }

    {
        // A save cannot be stopped once it writes: cancel_step says so.
        PoolGate gate(fixture.pool);
        const auto saved = start_call(
            fixture, QStringLiteral("save_image"),
            image_arguments(id, {{QStringLiteral("path"), text_of(fixture.directory / "s.fits")}}));
        REQUIRE(session.busy());
        CHECK(step_of().value(QStringLiteral("can_cancel")) == false);
        CHECK(step_of().value(QStringLiteral("device")).isNull());
        CHECK(fixture.failure(QStringLiteral("cancel_step"), image_arguments(id))
                  .contains(QStringLiteral("cannot be stopped")));
        gate.release();
        REQUIRE(wait_until([&] { return saved->has_value(); }));
        CHECK_FALSE((*saved)->error);
    }

    {
        // A close that its client cancels while it waits for the step does nothing more: the
        // image stays open when the step has ended.
        PoolGate gate(fixture.pool);
        QObject user;
        REQUIRE(session.apply(&user, starnet, starnet.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        std::function<void()> cancel;
        const auto closed =
            start_call(fixture, QStringLiteral("close_image"),
                       image_arguments(id, {{QStringLiteral("cancel_step"), true},
                                            {QStringLiteral("discard_changes"), true}}),
                       &cancel);
        run_due_events();
        CHECK_FALSE(closed->has_value());
        REQUIRE(cancel);
        cancel();
        REQUIRE(closed->has_value());
        CHECK((*closed)->error);
        CHECK(Fixture::text(**closed).contains(
            QStringLiteral("close_image was cancelled while it waited for the step on the image "
                           "to end; it does nothing more.")));
        gate.release();
        REQUIRE(wait_until([&] { return !session.busy(); }));
        run_due_events();
        CHECK(fixture.window.image_windows().size() == 1);
    }

    {
        // close_image with cancel_step stops the step and closes the image once it has ended,
        // not before.
        PoolGate gate(fixture.pool);
        QObject user;
        // Saved, the image has the name of its file.
        const QString name = session.name();
        REQUIRE(session.apply(&user, starnet, starnet.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        const auto closed =
            start_call(fixture, QStringLiteral("close_image"),
                       image_arguments(id, {{QStringLiteral("cancel_step"), true}}));
        run_due_events();
        CHECK_FALSE(closed->has_value());
        CHECK(fixture.window.image_windows().size() == 1);
        CHECK(session.busy());
        gate.release();
        REQUIRE(wait_until([&] { return closed->has_value(); }));
        INFO(Fixture::text(**closed).toStdString());
        REQUIRE_FALSE((*closed)->error);
        CHECK((*closed)->structured.toObject().value(QStringLiteral("closed")) == true);
        CHECK(fixture.window.image_windows().empty());
        CHECK(fixture.logged(
            QStringLiteral("Assistant tester stops the step on %1 to close it").arg(name)));
    }

    {
        // The image closed in the program while close_image waits for its step: the call says
        // so.
        const int other =
            fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "other.fits"));
        ImageSession& closing = fixture.session(other);
        PoolGate gate(fixture.pool);
        QObject user;
        REQUIRE(closing.apply(&user, starnet, starnet.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        const auto closed =
            start_call(fixture, QStringLiteral("close_image"),
                       image_arguments(other, {{QStringLiteral("cancel_step"), true}}));
        run_due_events();
        CHECK_FALSE(closed->has_value());
        fixture.workspace.close(other);
        REQUIRE(wait_until([&] { return closed->has_value(); }));
        CHECK((*closed)->error);
        CHECK(Fixture::text(**closed).contains(
            QStringLiteral("The image was closed while its step was stopping.")));
    }

    {
        // A change on the CPU of an image without adjustment layers names the CPU, whatever
        // device renders the image's layers.
        const int plain =
            fixture.open(fixture.write(ramp_image(64, 48, 0.0, 1.0 / 64.0), "plain.fits"));
        ImageSession& changing = fixture.session(plain);
        changing.set_device_source([] {
            return starbench::app::ComputeChoice{std::nullopt, QStringLiteral("Graphics card")};
        });
        PoolGate gate(fixture.pool);
        QObject user;
        // An empty layer: made on the CPU (from the composite, it would be rendered).
        REQUIRE(changing.add_pixel_layer(&user, false));
        const QJsonObject running = fixture.success(QStringLiteral("list_images"));
        for (const QJsonValue& image : running.value(QStringLiteral("images")).toArray()) {
            if (image.toObject().value(QStringLiteral("id")).toInt() == plain) {
                CHECK(image.toObject()
                          .value(QStringLiteral("step"))
                          .toObject()
                          .value(QStringLiteral("device")) == QStringLiteral("CPU"));
            }
        }
        gate.release();
        REQUIRE(wait_until([&] { return !changing.busy(); }));
    }
}

TEST_CASE("mcp tools: close_image leaves an image open whose step ended only after its wait",
          "[app][mcp][cancel]") {
    const ExternalToolsRestored restored;
    Fixture fixture("late_close");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::Process& starnet = starbench::app::test::process("starnet_star_removal");
    PoolGate gate(fixture.pool);
    QObject user;
    REQUIRE(session.apply(&user, starnet, starnet.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    const auto closed =
        start_call(fixture, QStringLiteral("close_image"),
                   image_arguments(id, {{QStringLiteral("cancel_step"), true},
                                        {QStringLiteral("discard_changes"), true}}));
    run_due_events();
    CHECK_FALSE(closed->has_value());
    // The step ends while the GUI thread is busy beyond the wait: it hears of the end only
    // after the wait is over.
    gate.release();
    std::this_thread::sleep_for(std::chrono::seconds(McpTools::default_stop_wait) +
                                std::chrono::milliseconds(500));
    REQUIRE(wait_until([&] { return closed->has_value(); }));
    INFO(Fixture::text(**closed).toStdString());
    CHECK((*closed)->error);
    run_due_events();
    CHECK(fixture.window.image_windows().size() == 1);
}

TEST_CASE("mcp tools: a step the program started in German is described in English",
          "[app][mcp][cancel][language]") {
    const ExternalToolsRestored restored;
    Fixture fixture("german_step");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::Process& starnet = starbench::app::test::process("starnet_star_removal");
    // German as the program installs it: its translation, then the source texts, asked first.
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    struct Installed {
        explicit Installed(QTranslator& language) : language_(language) {
            source_ = starbench::app::install_source_text_translator(*QCoreApplication::instance());
        }
        Installed(const Installed&) = delete;
        Installed& operator=(const Installed&) = delete;
        Installed(Installed&&) = delete;
        Installed& operator=(Installed&&) = delete;
        ~Installed() {
            QCoreApplication::removeTranslator(source_);
            delete source_;
            QCoreApplication::removeTranslator(&language_);
        }
        QTranslator& language_;
        QTranslator* source_ = nullptr;
    } installed(german);

    // The user's step: German in the program, English for the assistant.
    PoolGate gate(fixture.pool);
    QObject user;
    REQUIRE(session.apply(&user, starnet, starnet.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    CHECK(session.busy_text().endsWith(QStringLiteral(" läuft")));
    const QJsonObject step = fixture.success(QStringLiteral("list_images"))
                                 .value(QStringLiteral("images"))
                                 .toArray()
                                 .first()
                                 .toObject()
                                 .value(QStringLiteral("step"))
                                 .toObject();
    CHECK(step.value(QStringLiteral("text")) ==
          QStringLiteral("Star Removal (StarNet) is running"));
    CHECK(fixture.success(QStringLiteral("list_images"))
              .value(QStringLiteral("images"))
              .toArray()
              .first()
              .toObject()
              .value(QStringLiteral("running")) ==
          QStringLiteral("Star Removal (StarNet) is running"));
    CHECK(fixture.failure(QStringLiteral("close_image"), image_arguments(id))
              .contains(QStringLiteral("(Star Removal (StarNet) is running)")));
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       apply_arguments(id, QStringLiteral("auto_stretch")))
              .contains(QStringLiteral("is busy: Star Removal (StarNet) is running.")));

    // Its end, in English too, while the console has it in German.
    const auto stopped = start_call(fixture, QStringLiteral("cancel_step"), image_arguments(id));
    gate.release();
    REQUIRE(wait_until([&] { return stopped->has_value(); }));
    REQUIRE_FALSE((*stopped)->error);
    CHECK((*stopped)->structured.toObject().value(QStringLiteral("message")) ==
          QStringLiteral("Star Removal (StarNet) on field was cancelled. The image is unchanged."));
    CHECK(fixture.logged(QStringLiteral("wurde abgebrochen")));

    // A process that changes the size acts on all layers: the English message says so in
    // English, the message of the program in German.
    QObject layered;
    REQUIRE(session.add_pixel_layer(&layered, true));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    std::optional<starbench::app::StepResult> turned;
    QObject::connect(&session, &ImageSession::step_finished, &session,
                     [&turned](QObject* /*owner*/, const starbench::app::StepResult& result) {
                         turned = result;
                     });
    const starbench::Process& rotate = starbench::app::test::process("rotate");
    REQUIRE(session.apply(&user, rotate, rotate.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return turned.has_value(); }));
    INFO(turned->message.toStdString() << " / " << turned->english_message.toStdString());
    REQUIRE(turned->kind == starbench::app::StepResult::Kind::applied);
    CHECK(turned->english_message.contains(QStringLiteral("field › all layers")));
    CHECK_FALSE(turned->message.contains(QStringLiteral("all layers")));
}

TEST_CASE("mcp tools: a run that waits for the graphics card names the run it waits for",
          "[app][mcp][cancel][turns]") {
    const ExternalToolsRestored restored;
    Fixture fixture("graphics_turn");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    // Every run of the fake tool sleeps until it is stopped; the environment is restored after.
    struct Sleeping {
        Sleeping() { qputenv("STARBENCH_FAKE_TOOL", "sleep=60000"); }
        Sleeping(const Sleeping&) = delete;
        Sleeping& operator=(const Sleeping&) = delete;
        Sleeping(Sleeping&&) = delete;
        Sleeping& operator=(Sleeping&&) = delete;
        ~Sleeping() { qunsetenv("STARBENCH_FAKE_TOOL"); }
    } sleeping;
    const int first =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "first.fits"));
    const int second =
        fixture.open(fixture.write(ramp_image(560, 512, 0.1, 1.0 / 560.0), "second.fits"));
    const auto ran_first =
        start_call(fixture, QStringLiteral("apply_process"),
                   apply_arguments(first, QStringLiteral("starnet_star_removal")));
    // The first run holds the turn once its step text is its own and the second one waits.
    const auto applied_second =
        start_call(fixture, QStringLiteral("apply_process"),
                   apply_arguments(second, QStringLiteral("starnet_star_removal")));
    const auto image_of = [&](int id) {
        for (const QJsonValue& image : fixture.success(QStringLiteral("list_images"))
                                           .value(QStringLiteral("images"))
                                           .toArray()) {
            if (image.toObject().value(QStringLiteral("id")).toInt() == id) {
                return image.toObject();
            }
        }
        return QJsonObject();
    };
    // Which run holds the turn is the first to reach it; the other waits for it.
    QJsonObject waiting;
    int waiter = 0;
    REQUIRE(wait_until([&] {
        for (const int id : {first, second}) {
            const QJsonObject step = image_of(id).value(QStringLiteral("step")).toObject();
            if (step.contains(QStringLiteral("waiting_for"))) {
                waiting = step;
                waiter = id;
                return true;
            }
        }
        return false;
    }));
    const int holder = waiter == first ? second : first;
    const QString holder_name =
        waiter == first ? QStringLiteral("second") : QStringLiteral("first");
    const QJsonObject wait = waiting.value(QStringLiteral("waiting_for")).toObject();
    CHECK(wait.value(QStringLiteral("process")) == QStringLiteral("Star Removal (StarNet)"));
    CHECK(wait.value(QStringLiteral("image")) == holder_name);
    CHECK(wait.value(QStringLiteral("runs")) == 1);
    CHECK(wait.value(QStringLiteral("total_seconds")).toDouble() >=
          wait.value(QStringLiteral("seconds")).toDouble());
    CHECK(waiting.value(QStringLiteral("text")) ==
          QStringLiteral("Star Removal (StarNet) waits for Star Removal (StarNet) on %1 to "
                         "finish: one external tool that uses the graphics card runs at a time")
              .arg(holder_name));
    CHECK(waiting.value(QStringLiteral("can_cancel")) == true);

    // Stopping the waiting run ends its call at once; its answer names the wait.
    const QJsonObject stopped =
        fixture.success(QStringLiteral("cancel_step"),
                        image_arguments(waiter, {{QStringLiteral("wait_seconds"), 30}}));
    CHECK(stopped.value(QStringLiteral("state")) == QStringLiteral("cancelled"));
    const auto& waiter_result = waiter == first ? ran_first : applied_second;
    REQUIRE(wait_until([&] { return waiter_result->has_value(); }));
    CHECK((*waiter_result)->error);
    CHECK(Fixture::text(**waiter_result)
              .contains(QStringLiteral("s for Star Removal (StarNet) on %1: one external tool "
                                       "that uses the graphics card runs at a time.")
                            .arg(holder_name)));
    // Then the run that held the turn.
    CHECK(fixture
              .success(QStringLiteral("cancel_step"),
                       image_arguments(holder, {{QStringLiteral("wait_seconds"), 30}}))
              .value(QStringLiteral("state")) == QStringLiteral("cancelled"));
    REQUIRE(wait_until([&] { return ran_first->has_value() && applied_second->has_value(); }));
}

namespace {

/// A text without the durations it gives ("in 0.02 s"), which differ between two runs.
QString without_durations(QString text) {
    static const QRegularExpression duration(QStringLiteral(" in [0-9.]+ s\\b"));
    return text.replace(duration, QStringLiteral(" in ... s"));
}

/// The answer of a call that the test checks, without what differs between two runs of the same
/// step (how long it took) and without what step_result adds (step_state, result_of).
QJsonObject comparable(QJsonObject answer) {
    for (const char* key : {"seconds", "step_state", "result_of"}) {
        answer.remove(QLatin1String(key));
    }
    if (answer.contains(QStringLiteral("message"))) {
        answer.insert(QStringLiteral("message"),
                      without_durations(answer.value(QStringLiteral("message")).toString()));
    }
    return answer;
}

/// step_result for the image, waiting at most seconds; the call's whole result.
McpToolResult step_result(Fixture& fixture, int id, double seconds) {
    return fixture.call(QStringLiteral("step_result"),
                        image_arguments(id, {{QStringLiteral("wait_seconds"), seconds}}));
}

/// Sets the options of the fake external tool for the runs that start while it lives.
struct FakeToolOptions {
    explicit FakeToolOptions(const QByteArray& options) { set(options); }
    FakeToolOptions(const FakeToolOptions&) = delete;
    FakeToolOptions& operator=(const FakeToolOptions&) = delete;
    FakeToolOptions(FakeToolOptions&&) = delete;
    FakeToolOptions& operator=(FakeToolOptions&&) = delete;
    ~FakeToolOptions() { qunsetenv("STARBENCH_FAKE_TOOL"); }
    static void set(const QByteArray& options) { qputenv("STARBENCH_FAKE_TOOL", options); }
};

} // namespace

TEST_CASE("mcp tools: combine_frames makes a master and protects source files",
          "[app][mcp][background]") {
    Fixture fixture("combine_files");
    const auto tool = QStringLiteral("combine_frames");
    const auto frames = QJsonArray{fixture.write(ramp_image(16, 8, 0.1, 0.01), "a.fits"),
                                   fixture.write(ramp_image(16, 8, 0.3, 0.01), "b.fits")};
    const auto output = fixture.directory / "master.fits";
    QJsonObject arguments{{QStringLiteral("frames"), frames},
                          {QStringLiteral("output"), text_of(output)},
                          {QStringLiteral("rejection"), QStringLiteral("none")},
                          {QStringLiteral("background"), true}};
    const auto started = fixture.success(tool, arguments);
    const auto id = QStringLiteral("run_id");
    REQUIRE(started.value(id).isString());
    const auto result = fixture.success(QStringLiteral("run_result"), {{id, started.value(id)}});
    CHECK(result.value(QStringLiteral("combined")).toInt() == 2);
    CHECK(result.value(QStringLiteral("rejection")) == QStringLiteral("none"));
    CHECK(std::abs(starbench::load_image(output).at(0, 0) - 0.205F) < 1e-6F);
    CHECK(fixture.failure(tool, arguments).contains(QStringLiteral("exists")));
    arguments.insert(QStringLiteral("overwrite"), true);
    arguments.insert(QStringLiteral("output"), frames.at(0));
    CHECK(fixture.failure(tool, arguments).contains(QStringLiteral("differ")));
    arguments.insert(QStringLiteral("output"), text_of(output));
    arguments.insert(QStringLiteral("background"), false);
    CHECK(fixture.success(tool, arguments).value(QStringLiteral("combined")).toInt() == 2);
}

TEST_CASE("mcp tools: the console has every call, with who makes it", "[app][mcp][console]") {
    Fixture fixture("console");
    const auto entries = [&] { return fixture.window.log().entries().size(); };
    const auto last = [&] { return fixture.window.log().entries().back().text; };
    // Every tool of the list, called without arguments.
    for (const QJsonValue& definition : fixture.tools.definitions()) {
        const QString tool = definition.toObject().value(QStringLiteral("name")).toString();
        INFO(tool.toStdString());
        const auto before = entries();
        fixture.call(tool);
        CHECK(entries() > before);
        CHECK(last().contains(fixture.client.name));
    }
    // An unknown tool, whose name is text of the client, and a wrong background.
    fixture.failure(QStringLiteral("no_such\ntool"));
    CHECK(last() == QStringLiteral("Assistant %1 called no_such tool, which was refused: there is "
                                   "no tool of this name.")
                        .arg(fixture.client.name));
    fixture.failure(QStringLiteral("integrate_frames"), {{QStringLiteral("background"), 2}});
    CHECK(last().contains(QStringLiteral("called integrate_frames, which was refused: ")));

    // Preprocessing planned and checked, without a file written.
    const QJsonArray frames{fixture.write(ramp_image(16, 8, 0.1, 0.01), "a.fits"),
                            fixture.write(ramp_image(16, 8, 0.3, 0.01), "b.fits")};
    const QJsonObject planned = fixture.success(QStringLiteral("preprocessing_arrangement"),
                                                {{QStringLiteral("frames"), frames}});
    CHECK(last().contains(QStringLiteral("plans an arrangement of Preprocessing with 2")));
    fixture.call(QStringLiteral("preprocessing_check"),
                 {{QStringLiteral("arrangement"), planned.value(QStringLiteral("arrangement"))}});
    CHECK(last().contains(QStringLiteral("checks an arrangement of Preprocessing with 2")));

    // A master: its start and its end.
    const QJsonObject combination{{QStringLiteral("frames"), frames},
                                  {QStringLiteral("output"), text_of(fixture.directory / "m.fits")},
                                  {QStringLiteral("rejection"), QStringLiteral("none")}};
    fixture.success(QStringLiteral("combine_frames"), combination);
    CHECK(fixture.logged(QStringLiteral("Assistant %1 combines 2").arg(fixture.client.name)));
    CHECK(last().startsWith(
        QStringLiteral("Frame combination for Assistant %1: ").arg(fixture.client.name)));
}

TEST_CASE("mcp tools: the console shows who asks for and stops a file run, once while it runs",
          "[app][mcp][console][background]") {
    Fixture fixture("console_runs");
    const QJsonArray frames{fixture.write(ramp_image(16, 8, 0.1, 0.01), "a.fits"),
                            fixture.write(ramp_image(16, 8, 0.3, 0.01), "b.fits")};
    PoolGate gate(fixture.pool);
    const auto key = QStringLiteral("run_id");
    const auto id = fixture
                        .success(QStringLiteral("combine_frames"),
                                 {{QStringLiteral("frames"), frames},
                                  {QStringLiteral("output"), text_of(fixture.directory / "m.fits")},
                                  {QStringLiteral("background"), true}})
                        .value(key)
                        .toString();
    const auto count = [&](const QString& part) {
        const auto& entries = fixture.window.log().entries();
        return std::count_if(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.text.startsWith(QStringLiteral("Assistant %1 ").arg(fixture.client.name) +
                                         part);
        });
    };
    const QString run = QStringLiteral("combine_frames (run %1)").arg(id);
    const QJsonObject ask{{key, id}, {QStringLiteral("wait_seconds"), 0}};
    for (int i = 0; i < 5; ++i) {
        fixture.success(QStringLiteral("run_result"), ask);
    }
    CHECK(count(QStringLiteral("asks for the answer of ") + run) == 1);
    CHECK(count(QStringLiteral("gets the answer of ") + run) == 0);
    fixture.success(QStringLiteral("cancel_run"), {{key, id}});
    CHECK(count(QStringLiteral("stops ") + run) == 1);
    fixture.success(QStringLiteral("cancel_run"), {{key, id}});
    CHECK(count(QStringLiteral("asks to stop ") + run) == 1);
    gate.release();
    fixture.failure(QStringLiteral("run_result"), {{key, id}});
    CHECK(count(QStringLiteral("asks for the answer of ") + run) == 1);
    CHECK(count(QStringLiteral("gets the answer of ") + run) == 1);
}

TEST_CASE("mcp tools: background file runs keep independent results and cancellation",
          "[app][mcp][background]") {
    Fixture fixture("file_runs");
    fixture.pool.setMaxThreadCount(2);
    QJsonArray frames;
    for (unsigned i = 1; i <= 4; ++i) {
        const auto name = "frame" + std::to_string(i) + ".fits";
        frames.append(fixture.write(starbench::test::varied_image(32, 24, 1, i), name.c_str()));
    }
    const auto integrate = QStringLiteral("integrate_frames");
    const auto result = QStringLiteral("run_result");
    const auto stop = QStringLiteral("cancel_run");
    const auto key = QStringLiteral("run_id");
    const auto state = QStringLiteral("run_state");
    const QJsonObject arguments{{QStringLiteral("frames"), frames},
                                {QStringLiteral("weights"), QStringLiteral("none")},
                                {QStringLiteral("rejection_maps"), false},
                                {QStringLiteral("background"), true}};
    CHECK(fixture.failure(integrate, {{QStringLiteral("background"), true}}) ==
          fixture.failure(integrate, {}));
    CHECK(fixture.failure(integrate, {{QStringLiteral("background"), 2}})
              .contains(QStringLiteral("true or false")));
    CHECK(fixture.failure(result, {{key, QStringLiteral("unknown")}})
              .contains(QStringLiteral("expired")));
    PoolGate gate(fixture.pool);
    std::function<void()> cancel;
    const auto first = start_call(fixture, integrate, arguments, &cancel);
    REQUIRE_FALSE(cancel);
    REQUIRE(first->has_value());
    const auto id = first->value().structured.toObject().value(key).toString();
    REQUIRE_FALSE(id.isEmpty());
    const auto second = fixture.success(integrate, arguments).value(key).toString();
    REQUIRE_FALSE(second.isEmpty());
    REQUIRE(second != id);
    CHECK(fixture.success(result, {{key, id}, {QStringLiteral("wait_seconds"), 0}}).value(state) ==
          QStringLiteral("running"));
    auto wait = start_call(fixture, result, {{key, id}}, &cancel);
    REQUIRE(cancel);
    cancel();
    REQUIRE(wait->has_value());
    CHECK(wait->value().error);
    const auto pending = start_call(fixture, result, {{key, id}});
    CHECK_FALSE(pending->has_value());
    CHECK(fixture.success(stop, {{key, second}}).value(state) == QStringLiteral("stopping"));
    gate.release();
    REQUIRE(wait_until([&] { return pending->has_value(); }));
    const auto answer = pending->value().structured.toObject();
    CHECK(answer.value(state) == QStringLiteral("ended"));
    CHECK(answer.value(key) == id);
    CHECK(answer.value(QStringLiteral("images")).toArray().size() == 1);
    CHECK(answer.value(QStringLiteral("included")).toInt() == 4);
    CHECK(fixture.success(result, {{key, id}}) == answer);
    const auto cancelled = fixture.call(result, {{key, second}});
    CHECK(cancelled.error);
    CHECK(cancelled.structured.toObject().value(state) == QStringLiteral("ended"));
    CHECK(Fixture::text(cancelled).contains(QStringLiteral("cancelled")));
}

TEST_CASE("mcp tools: a step started in the background gives its answer through step_result",
          "[app][mcp][background]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const QJsonObject removal = apply_arguments(id, QStringLiteral("starnet_star_removal"));
    QJsonObject in_background = removal;
    in_background.insert(QStringLiteral("background"), true);

    // Nothing ran yet: nothing is kept.
    const McpToolResult none = step_result(fixture, id, 5);
    REQUIRE_FALSE(none.error);
    CHECK(none.structured.toObject().value(QStringLiteral("step_state")) == QStringLiteral("none"));

    // The answer of the call in the foreground, to compare with; then the image as it was.
    const McpToolResult foreground = fixture.call(QStringLiteral("apply_process"), removal);
    REQUIRE_FALSE(foreground.error);
    fixture.success(QStringLiteral("undo"), image_arguments(id));
    // undo ran a step on the image: its answer is the one kept now.
    CHECK(step_result(fixture, id, 0)
              .structured.toObject()
              .value(QStringLiteral("result_of"))
              .toObject()
              .value(QStringLiteral("tool")) == QStringLiteral("undo"));

    {
        PoolGate gate(fixture.pool);
        // The call answers while the step cannot even begin its work.
        const McpToolResult started = fixture.call(QStringLiteral("apply_process"), in_background);
        INFO(Fixture::text(started).toStdString());
        REQUIRE_FALSE(started.error);
        CHECK(session.busy());
        const QJsonObject answer = started.structured.toObject();
        CHECK(answer.value(QStringLiteral("image")) == id);
        CHECK(answer.value(QStringLiteral("tool")) == QStringLiteral("apply_process"));
        CHECK(answer.value(QStringLiteral("background")) == true);
        CHECK(answer.value(QStringLiteral("step_state")) == QStringLiteral("running"));
        const QJsonObject step = answer.value(QStringLiteral("step")).toObject();
        CHECK(step.value(QStringLiteral("text")) ==
              QStringLiteral("Star Removal (StarNet) is running"));
        CHECK(step.value(QStringLiteral("started_by")) == QStringLiteral("mcp"));
        CHECK(step.value(QStringLiteral("tool")) == QStringLiteral("apply_process"));
        CHECK(Fixture::summary(started).contains(
            QStringLiteral("step_result with image %1").arg(id)));
        CHECK(fixture.logged(QStringLiteral("Assistant tester leaves the step on field running in "
                                            "the background")));
        // While it runs: the step, at once without a wait, after the wait with one.
        const McpToolResult at_once = step_result(fixture, id, 0);
        REQUIRE_FALSE(at_once.error);
        CHECK(at_once.structured.toObject().value(QStringLiteral("step_state")) ==
              QStringLiteral("running"));
        CHECK(at_once.structured.toObject()
                  .value(QStringLiteral("step"))
                  .toObject()
                  .value(QStringLiteral("tool")) == QStringLiteral("apply_process"));
        const auto asked = std::chrono::steady_clock::now();
        const McpToolResult waited = step_result(fixture, id, 0.2);
        CHECK(std::chrono::steady_clock::now() - asked >= std::chrono::milliseconds(200));
        CHECK(waited.structured.toObject().value(QStringLiteral("step_state")) ==
              QStringLiteral("running"));
        CHECK(waited.structured.toObject().value(QStringLiteral("waited_seconds")).toDouble() >=
              0.2);
        // A wait answers as soon as the step has ended, with the call's answer.
        const auto fetched =
            start_call(fixture, QStringLiteral("step_result"),
                       image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}));
        run_due_events();
        CHECK_FALSE(fetched->has_value());
        gate.release();
        REQUIRE(wait_until([&] { return fetched->has_value(); }));
        const McpToolResult& result = **fetched;
        INFO(Fixture::text(result).toStdString());
        REQUIRE_FALSE(result.error);
        const QJsonObject ended = result.structured.toObject();
        CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
        // The answer the call would have given in the foreground.
        CHECK(comparable(ended) == comparable(foreground.structured.toObject()));
        CHECK(without_durations(Fixture::summary(result))
                  .endsWith(without_durations(Fixture::summary(foreground))));
        const QJsonObject of = ended.value(QStringLiteral("result_of")).toObject();
        CHECK(of.value(QStringLiteral("image")) == id);
        CHECK(of.value(QStringLiteral("tool")) == QStringLiteral("apply_process"));
        CHECK(of.value(QStringLiteral("client")) == QStringLiteral("tester"));
        CHECK(of.value(QStringLiteral("background")) == true);
        CHECK(of.value(QStringLiteral("fetched_before")) == 0);
        const QDateTime begun =
            QDateTime::fromString(of.value(QStringLiteral("started")).toString(), Qt::ISODate);
        const QDateTime finished =
            QDateTime::fromString(of.value(QStringLiteral("ended")).toString(), Qt::ISODate);
        REQUIRE(begun.isValid());
        REQUIRE(finished.isValid());
        CHECK(begun <= finished);
    }

    // A second fetch gives it again, and says so.
    const McpToolResult again = step_result(fixture, id, 0);
    REQUIRE_FALSE(again.error);
    CHECK(comparable(again.structured.toObject()) == comparable(foreground.structured.toObject()));
    CHECK(again.structured.toObject()
              .value(QStringLiteral("result_of"))
              .toObject()
              .value(QStringLiteral("fetched_before")) == 1);
    CHECK(Fixture::summary(again).contains(QStringLiteral("(given 1 time(s) before)")));

    // The next step on the image drops it, whoever starts it.
    QObject user;
    const starbench::Process& invert = starbench::app::test::process("invert");
    REQUIRE(session.apply(&user, invert, invert.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(step_result(fixture, id, 0).structured.toObject().value(QStringLiteral("step_state")) ==
          QStringLiteral("none"));

    // A step the program runs while step_result waits: its outcome, no answer of a call.
    {
        PoolGate gate(fixture.pool);
        REQUIRE(session.apply(&user, invert, invert.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        const auto fetched =
            start_call(fixture, QStringLiteral("step_result"),
                       image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}));
        run_due_events();
        CHECK_FALSE(fetched->has_value());
        gate.release();
        REQUIRE(wait_until([&] { return fetched->has_value(); }));
        const QJsonObject ended = (*fetched)->structured.toObject();
        CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
        CHECK(ended.value(QStringLiteral("outcome")) == QStringLiteral("applied"));
        CHECK(ended.value(QStringLiteral("started_by")) == QStringLiteral("program"));
        CHECK_FALSE(ended.contains(QStringLiteral("result_of")));
    }

    // Closing the image drops its answer with it.
    fixture.success(QStringLiteral("apply_process"), apply_arguments(id, QStringLiteral("invert")));
    CHECK(fixture.tools.kept_answers() == 1);
    fixture.success(QStringLiteral("close_image"),
                    image_arguments(id, {{QStringLiteral("discard_changes"), true}}));
    CHECK(fixture.tools.kept_answers() == 0);
    CHECK(fixture.failure(QStringLiteral("step_result"), image_arguments(id))
              .contains(QStringLiteral("There is no image")));
}

TEST_CASE("mcp tools: the render that follows a new device choice keeps the answer of a step",
          "[app][mcp][background][gpu]") {
    Fixture fixture("background_device");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(64, 48, 3, 7), "sky.fits"));
    ImageSession& session = fixture.session(id);
    if (fixture.window.devices().devices().devices.empty()) {
        SKIP("no usable GPU device");
    }
    fixture.window.devices().choose(std::nullopt);
    // A layer whose render follows the accuracy of the device (its fast variant may be kept).
    const starbench::Process& stretch = starbench::app::test::process("masked_stretch");
    ParameterSet parameters = stretch.default_parameters();
    parameters.set("steps", std::int64_t{300});
    parameters.set("background_ceiling", 0.3);
    QObject user;
    REQUIRE(session.add_adjustment_layer(&user, stretch, parameters));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().depends_on_accuracy());
    REQUIRE(session.document().last_render_statistics().device_layers == 0);

    QSignalSpy steps(&session, &ImageSession::step_started);
    QJsonObject arguments = apply_arguments(id, QStringLiteral("invert"));
    arguments.insert(QStringLiteral("background"), true);
    {
        PoolGate gate(fixture.pool);
        REQUIRE_FALSE(fixture.call(QStringLiteral("apply_process"), arguments).error);
        REQUIRE(session.busy());
        // The device chosen while the step runs: the render for it follows the step, and is no
        // step itself.
        fixture.window.devices().choose(starbench::test::device_under_test());
    }
    REQUIRE(wait_until([&] {
        return !session.busy() && session.document().last_render_statistics().device_layers > 0;
    }));
    CHECK(steps.count() == 1);
    const QJsonObject ended = step_result(fixture, id, 0).structured.toObject();
    CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(ended.value(QStringLiteral("result_of")).toObject().value(QStringLiteral("tool")) ==
          QStringLiteral("apply_process"));
    CHECK(fixture.tools.kept_answers() == 1);
}

TEST_CASE("mcp tools: step_result while the image closes, and after a step of several images",
          "[app][mcp][background]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background_close");
    const int id = fixture.open(fixture.write(ramp_image(64, 48, 0.0, 1.0 / 64.0), "plain.fits"));
    {
        // The image closes in the program while step_result waits: one answer, an error, and no
        // answer is kept for the closed image.
        PoolGate gate(fixture.pool);
        QJsonObject arguments = apply_arguments(id, QStringLiteral("invert"));
        arguments.insert(QStringLiteral("background"), true);
        fixture.success(QStringLiteral("apply_process"), arguments);
        int answers = 0;
        std::optional<McpToolResult> answer;
        fixture.tools.call(QStringLiteral("step_result"),
                           image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}),
                           fixture.client, [&](McpToolResult result) {
                               ++answers;
                               answer = std::move(result);
                           });
        run_due_events();
        CHECK(answers == 0);
        fixture.workspace.close(id);
        REQUIRE(wait_until([&] { return answers > 0; }));
        gate.release();
        run_due_events();
        CHECK(answers == 1);
        CHECK(answer->error);
        CHECK(Fixture::text(*answer).contains(QStringLiteral("closed")));
        CHECK(fixture.tools.kept_answers() == 0);
    }

    // A step of match_fields, which runs steps on several images: started by a call of the
    // server, whose answer is that call's, not one of each field.
    const starbench::SkyPosition centre{201.4, 41.2};
    const starbench::SkyGrid grid{centre, 2.0, 0.0};
    const auto sky = starbench::test::truth_sky(centre, 0.2, 2500, 6.0, 3);
    auto tiles = starbench::test::grid_layout(2, 1, 160, 120, 40);
    std::vector<int> ids;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i].noise = 0.002;
        ids.push_back(
            fixture.open(fixture.write(starbench::test::render_grid_field(sky, grid, tiles[i]),
                                       ("Tile_" + std::to_string(i + 1) + ".fits").c_str())));
    }
    PoolGate gate(fixture.pool);
    const auto matched = start_call(fixture, QStringLiteral("match_fields"),
                                    {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}},
                                     {QStringLiteral("reference"), QStringLiteral("Tile_2")}});
    REQUIRE(fixture.session(ids[0]).busy());
    const auto waited = start_call(fixture, QStringLiteral("step_result"),
                                   image_arguments(ids[0], {{QStringLiteral("wait_seconds"), 60}}));
    run_due_events();
    CHECK_FALSE(waited->has_value());
    gate.release();
    REQUIRE(wait_until([&] { return waited->has_value() && matched->has_value(); }));
    INFO(Fixture::text(**waited).toStdString());
    REQUIRE_FALSE((*waited)->error);
    const QJsonObject ended = (*waited)->structured.toObject();
    CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(ended.value(QStringLiteral("started_by")) == QStringLiteral("mcp"));
    CHECK(ended.value(QStringLiteral("tool")) == QStringLiteral("match_fields"));
    CHECK(ended.value(QStringLiteral("client")) == QStringLiteral("tester"));
    CHECK(Fixture::text(**waited).contains(QStringLiteral("no answer of a single image")));
}

TEST_CASE("mcp tools: step_result answers for the step it waited for, not the next one",
          "[app][mcp][background]") {
    Fixture fixture("background_next");
    const int id = fixture.open(fixture.write(ramp_image(64, 48, 0.0, 1.0 / 64.0), "plain.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::Process& invert = starbench::app::test::process("invert");
    const starbench::Process& rotate = starbench::app::test::process("rotate");
    QObject user;
    // As a process icon applies its processes one after the other: the next one starts at the
    // end of the one before, before anyone else hears of that end.
    bool chained = false;
    QObject::connect(&session, &ImageSession::step_finished, &session,
                     [&](QObject* owner, const starbench::app::StepResult& /*result*/) {
                         if (owner == &user && !chained) {
                             chained = true;
                             REQUIRE(session.apply(&user, rotate, rotate.default_parameters(),
                                                   starbench::app::ComputeDevices::cpu()));
                         }
                     });
    PoolGate gate(fixture.pool);
    REQUIRE(session.apply(&user, invert, invert.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    const auto waited = start_call(fixture, QStringLiteral("step_result"),
                                   image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}));
    run_due_events();
    CHECK_FALSE(waited->has_value());
    gate.release();
    REQUIRE(wait_until([&] { return waited->has_value(); }));
    INFO(Fixture::text(**waited).toStdString());
    const QJsonObject ended = (*waited)->structured.toObject();
    CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(ended.value(QStringLiteral("started_by")) == QStringLiteral("program"));
    CHECK(ended.value(QStringLiteral("outcome")) == QStringLiteral("applied"));
    // The message of the program's step, in English as the program shows it.
    CHECK(ended.value(QStringLiteral("message")).toString().startsWith(QStringLiteral("Invert")));
    CHECK(ended.value(QStringLiteral("running_now"))
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .startsWith(QStringLiteral("Rotate")));
    CHECK(Fixture::text(**waited).contains(QStringLiteral("Another step runs on the image now")));
    REQUIRE(wait_until([&] { return !session.busy(); }));

    // A save the program started: its message, which the session gives in English too.
    PoolGate saving(fixture.pool);
    REQUIRE(session.save_as(&user, text_of(fixture.directory / "saved.fits"),
                            starbench::SaveOptions{}, std::nullopt));
    const auto saved = start_call(fixture, QStringLiteral("step_result"),
                                  image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}));
    saving.release();
    REQUIRE(wait_until([&] { return saved->has_value(); }));
    INFO(Fixture::text(**saved).toStdString());
    CHECK((*saved)->structured.toObject().value(QStringLiteral("outcome")) ==
          QStringLiteral("saved"));
    CHECK((*saved)
              ->structured.toObject()
              .value(QStringLiteral("message"))
              .toString()
              .startsWith(QStringLiteral("Saved ")));
}

TEST_CASE("mcp tools: background refuses as the call does and belongs to steps on an image",
          "[app][mcp][background]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background_refusals");
    const int id = fixture.open(fixture.write(ramp_image(64, 48, 0.0, 1.0 / 64.0), "plain.fits"));
    ImageSession& session = fixture.session(id);
    const auto with_background = [](QJsonObject arguments, const QJsonValue& value = true) {
        arguments.insert(QStringLiteral("background"), value);
        return arguments;
    };
    const QJsonObject invert = apply_arguments(id, QStringLiteral("invert"));

    // Refusals come at once, the same as without background.
    {
        PoolGate gate(fixture.pool);
        QObject user;
        const starbench::Process& process = starbench::app::test::process("invert");
        REQUIRE(session.apply(&user, process, process.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        CHECK(fixture.failure(QStringLiteral("apply_process"), with_background(invert)) ==
              fixture.failure(QStringLiteral("apply_process"), invert));
        const QJsonObject save{{QStringLiteral("image"), id},
                               {QStringLiteral("path"), text_of(fixture.directory / "p.fits")}};
        CHECK(fixture.failure(QStringLiteral("save_image"), with_background(save)) ==
              fixture.failure(QStringLiteral("save_image"), save));
        gate.release();
        REQUIRE(wait_until([&] { return !session.busy(); }));
    }
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       with_background(apply_arguments(id, QStringLiteral("no_such"))))
              .contains(QStringLiteral("There is no process")));
    CHECK(fixture.failure(QStringLiteral("apply_process"), with_background(invert, 1))
              .contains(QStringLiteral("\"background\" must be true or false")));
    // New images are no step on the image.
    QJsonObject new_image = with_background(
        apply_arguments(id, QStringLiteral("pixel_math"),
                        {{QStringLiteral("expression"), QStringLiteral("$T")}}, {}));
    new_image.insert(QStringLiteral("new_image"), true);
    CHECK(fixture.failure(QStringLiteral("apply_process"), new_image)
              .contains(QStringLiteral("background belongs to a step on the image")));
    QJsonObject mask = with_background(apply_arguments(id, QStringLiteral("star_selection")));
    mask.insert(QStringLiteral("result"), QStringLiteral("mask_image"));
    CHECK(fixture.failure(QStringLiteral("make_selection"), mask)
              .contains(QStringLiteral("result mask_image makes a new image")));
    // Tools of short steps take no background.
    CHECK(fixture.failure(QStringLiteral("undo"), with_background(image_arguments(id)))
              .contains(QStringLiteral("unknown argument \"background\"")));
    CHECK(fixture
              .failure(QStringLiteral("step_result"),
                       image_arguments(id, {{QStringLiteral("wait_seconds"), 61}}))
              .contains(QStringLiteral("\"wait_seconds\" must be a number from 0 to 60")));

    // false is the call in the foreground; a save in the background answers when it has
    // started, and its answer follows through step_result.
    CHECK(fixture.success(QStringLiteral("apply_process"), with_background(invert, false))
              .value(QStringLiteral("process")) == QStringLiteral("invert"));
    {
        PoolGate gate(fixture.pool);
        const QJsonObject saving = fixture.success(
            QStringLiteral("save_image"),
            with_background({{QStringLiteral("image"), id},
                             {QStringLiteral("path"), text_of(fixture.directory / "s.fits")}}));
        CHECK(saving.value(QStringLiteral("step_state")) == QStringLiteral("running"));
        CHECK(saving.value(QStringLiteral("step")).toObject().value(QStringLiteral("can_cancel")) ==
              false);
        gate.release();
        const McpToolResult saved = step_result(fixture, id, 60);
        INFO(Fixture::text(saved).toStdString());
        REQUIRE_FALSE(saved.error);
        CHECK(saved.structured.toObject().value(QStringLiteral("format")) ==
              QStringLiteral("FITS"));
        CHECK(std::filesystem::exists(fixture.directory / "s.fits"));
    }
    // make_selection with a selection as result runs in the background as well.
    {
        PoolGate gate(fixture.pool);
        const QJsonObject selecting = fixture.success(
            QStringLiteral("make_selection"),
            with_background(apply_arguments(id, QStringLiteral("brightness_selection"))));
        CHECK(selecting.value(QStringLiteral("tool")) == QStringLiteral("make_selection"));
        gate.release();
        const McpToolResult selected = step_result(fixture, id, 60);
        INFO(Fixture::text(selected).toStdString());
        REQUIRE_FALSE(selected.error);
        CHECK(selected.structured.toObject().value(QStringLiteral("selection")).isObject());
    }
}

TEST_CASE("mcp tools: step_result gives a failed, a cancelled and a forsaken call's answer",
          "[app][mcp][background]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background_ends");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const QJsonObject removal = apply_arguments(id, QStringLiteral("starnet_star_removal"));
    QJsonObject in_background = removal;
    in_background.insert(QStringLiteral("background"), true);

    {
        // A failure: the answer is the call's failure, an error as it was.
        const FakeToolOptions failing("fail=1");
        const QString failed = fixture.failure(QStringLiteral("apply_process"), removal);
        fixture.success(QStringLiteral("apply_process"), in_background);
        const McpToolResult result = step_result(fixture, id, 60);
        INFO(Fixture::text(result).toStdString());
        CHECK(result.error);
        CHECK(result.structured.toObject().value(QStringLiteral("step_state")) ==
              QStringLiteral("ended"));
        CHECK(Fixture::text(result).contains(failed));
        CHECK_FALSE(session.busy());
    }

    {
        // A step stopped with cancel_step: the call's answer says it was cancelled.
        PoolGate gate(fixture.pool);
        fixture.success(QStringLiteral("apply_process"), in_background);
        const auto stopped =
            start_call(fixture, QStringLiteral("cancel_step"), image_arguments(id));
        gate.release();
        REQUIRE(wait_until([&] { return stopped->has_value(); }));
        const McpToolResult result = step_result(fixture, id, 60);
        INFO(Fixture::text(result).toStdString());
        CHECK(result.error);
        CHECK(Fixture::text(result).contains(QStringLiteral("was cancelled")));
    }

    {
        // A call in the foreground whose client stopped waiting: its answer is kept as well.
        PoolGate gate(fixture.pool);
        const auto forsaken = start_call(fixture, QStringLiteral("apply_process"), removal);
        const QJsonObject running = step_result(fixture, id, 0).structured.toObject();
        CHECK(running.value(QStringLiteral("step_state")) == QStringLiteral("running"));
        CHECK(running.value(QStringLiteral("step")).toObject().value(QStringLiteral("tool")) ==
              QStringLiteral("apply_process"));
        gate.release();
        const McpToolResult result = step_result(fixture, id, 60);
        INFO(Fixture::text(result).toStdString());
        REQUIRE_FALSE(result.error);
        REQUIRE(forsaken->has_value());
        CHECK(comparable(result.structured.toObject()) ==
              comparable((*forsaken)->structured.toObject()));
        CHECK(result.structured.toObject()
                  .value(QStringLiteral("result_of"))
                  .toObject()
                  .value(QStringLiteral("background")) == false);
    }

    {
        // Cancelling step_result ends the wait, not the step: the step is not asked to stop
        // and ends well, as one more step of the history.
        const std::size_t steps = session.document().history_position();
        PoolGate gate(fixture.pool);
        fixture.success(QStringLiteral("apply_process"), in_background);
        std::function<void()> cancel;
        const auto waiting =
            start_call(fixture, QStringLiteral("step_result"),
                       image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}), &cancel);
        run_due_events();
        REQUIRE(cancel);
        cancel();
        REQUIRE(waiting->has_value());
        CHECK((*waiting)->error);
        CHECK(Fixture::text(**waiting).contains(QStringLiteral("the step runs on")));
        CHECK(session.busy());
        const std::optional<starbench::app::RunningStep> running = session.running_step();
        REQUIRE(running);
        CHECK_FALSE(running->cancel_asked.has_value());
        gate.release();
        const McpToolResult ended = step_result(fixture, id, 60);
        INFO(Fixture::text(ended).toStdString());
        CHECK_FALSE(ended.error);
        CHECK(ended.structured.toObject().value(QStringLiteral("process")) ==
              QStringLiteral("starnet_star_removal"));
        CHECK(session.document().history_position() == steps + 1);
    }
}

TEST_CASE("mcp tools: a background step queued behind a graphics run, with its progress",
          "[app][mcp][background][turns]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background_turn");
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const std::filesystem::path runs = fixture.directory / "runs.txt";
    // Every run of the fake tool reports progress, counts itself and sleeps until it is stopped.
    const FakeToolOptions options("progress,sleep=60000,count=" +
                                  QByteArray::fromStdString(runs.string()));
    const int first =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "first.fits"));
    const int second =
        fixture.open(fixture.write(ramp_image(560, 512, 0.1, 1.0 / 560.0), "second.fits"));
    ImageSession& first_session = fixture.session(first);
    QSignalSpy reported(&first_session, &ImageSession::step_progress);
    const auto ran_first =
        start_call(fixture, QStringLiteral("apply_process"),
                   apply_arguments(first, QStringLiteral("starnet_star_removal")));
    // The first run's tool runs: it holds the turn.
    REQUIRE(wait_until([&] { return std::filesystem::exists(runs); }));
    // Its progress, as the step reported it last: one of the tool's 10, 40 and 70 % (reports
    // that come at once reach the session as the first of them), of which the bridge reports
    // 99 % (the rest once the result is in place) and the process takes 90 % of the step (the
    // render the rest).
    const auto last_reported = [&] {
        return reported.isEmpty() ? 0.0 : reported.last().at(1).toDouble();
    };
    REQUIRE(wait_until([&] { return last_reported() > 0.0; }));
    const double tool_share = last_reported() / (0.99 * 0.9);
    CHECK((tool_share == Catch::Approx(0.1).margin(0.002) ||
           tool_share == Catch::Approx(0.4).margin(0.002) ||
           tool_share == Catch::Approx(0.7).margin(0.002)));
    const double expected = std::round(last_reported() * 1000.0) / 1000.0;
    const QJsonObject progressing = step_result(fixture, first, 0)
                                        .structured.toObject()
                                        .value(QStringLiteral("step"))
                                        .toObject();
    CHECK(progressing.value(QStringLiteral("progress")).toDouble() == expected);
    // list_images says the same.
    for (const QJsonValue& image :
         fixture.success(QStringLiteral("list_images")).value(QStringLiteral("images")).toArray()) {
        if (image.toObject().value(QStringLiteral("id")).toInt() == first) {
            CHECK(image.toObject()
                      .value(QStringLiteral("step"))
                      .toObject()
                      .value(QStringLiteral("progress"))
                      .toDouble() == expected);
        }
    }

    // The second, in the background, answers at once although it waits for the turn.
    QJsonObject in_background = apply_arguments(second, QStringLiteral("starnet_star_removal"));
    in_background.insert(QStringLiteral("background"), true);
    const QJsonObject started = fixture.success(QStringLiteral("apply_process"), in_background);
    CHECK(started.value(QStringLiteral("step_state")) == QStringLiteral("running"));
    QJsonObject queued;
    REQUIRE(wait_until([&] {
        queued = step_result(fixture, second, 0)
                     .structured.toObject()
                     .value(QStringLiteral("step"))
                     .toObject();
        return queued.contains(QStringLiteral("waiting_for"));
    }));
    CHECK(queued.value(QStringLiteral("waiting_for")).toObject().value(QStringLiteral("image")) ==
          QStringLiteral("first"));
    // A run that waits has done nothing of its own yet.
    CHECK(queued.value(QStringLiteral("progress")).toDouble() == 0.0);

    // Once the first has ended, the second runs (now without sleeping) and its answer says
    // what it waited for.
    FakeToolOptions::set("count=" + QByteArray::fromStdString(runs.string()));
    CHECK(fixture
              .success(QStringLiteral("cancel_step"),
                       image_arguments(first, {{QStringLiteral("wait_seconds"), 30}}))
              .value(QStringLiteral("state")) == QStringLiteral("cancelled"));
    REQUIRE(wait_until([&] { return ran_first->has_value(); }));
    const McpToolResult result = step_result(fixture, second, 60);
    INFO(Fixture::text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject ended = result.structured.toObject();
    CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(ended.value(QStringLiteral("process")) == QStringLiteral("starnet_star_removal"));
    CHECK(ended.value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("for Star Removal (StarNet) on first")));

    // The next step on the first image has reported nothing yet: it does not show the fraction
    // of the step before it.
    PoolGate gate(fixture.pool);
    QObject user;
    const starbench::Process& invert = starbench::app::test::process("invert");
    REQUIRE(first_session.apply(&user, invert, invert.default_parameters(),
                                starbench::app::ComputeDevices::cpu()));
    const std::optional<starbench::app::RunningStep> next = first_session.running_step();
    REQUIRE(next);
    CHECK_FALSE(next->progress.has_value());
    CHECK_FALSE(step_result(fixture, first, 0)
                    .structured.toObject()
                    .value(QStringLiteral("step"))
                    .toObject()
                    .contains(QStringLiteral("progress")));
    gate.release();
    REQUIRE(wait_until([&] { return !first_session.busy(); }));
}

TEST_CASE("mcp tools: a background step answers in English under a German interface",
          "[app][mcp][background][language]") {
    const ExternalToolsRestored restored;
    Fixture fixture("background_german");
    const int id = fixture.open(fixture.write(ramp_image(64, 48, 0.0, 1.0 / 64.0), "plain.fits"));
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    struct Installed {
        explicit Installed(QTranslator& language) : language_(language) {
            source_ = starbench::app::install_source_text_translator(*QCoreApplication::instance());
        }
        Installed(const Installed&) = delete;
        Installed& operator=(const Installed&) = delete;
        Installed(Installed&&) = delete;
        Installed& operator=(Installed&&) = delete;
        ~Installed() {
            QCoreApplication::removeTranslator(source_);
            delete source_;
            QCoreApplication::removeTranslator(&language_);
        }
        QTranslator& language_;
        QTranslator* source_ = nullptr;
    } installed(german);

    PoolGate gate(fixture.pool);
    QJsonObject arguments = apply_arguments(id, QStringLiteral("invert"));
    arguments.insert(QStringLiteral("background"), true);
    const McpToolResult started = fixture.call(QStringLiteral("apply_process"), arguments);
    REQUIRE_FALSE(started.error);
    CHECK(Fixture::summary(started).startsWith(
        QStringLiteral("apply_process runs in the background on plain (image %1): Invert is "
                       "running on CPU.")
            .arg(id)));
    CHECK(fixture.logged(QStringLiteral("im Hintergrund")));
    const McpToolResult running = step_result(fixture, id, 0);
    CHECK(Fixture::summary(running).startsWith(QStringLiteral("A step still runs on plain")));
    CHECK(running.structured.toObject()
              .value(QStringLiteral("step"))
              .toObject()
              .value(QStringLiteral("text")) == QStringLiteral("Invert is running on CPU"));
    gate.release();
    const McpToolResult result = step_result(fixture, id, 60);
    INFO(Fixture::text(result).toStdString());
    REQUIRE_FALSE(result.error);
    CHECK(Fixture::summary(result).startsWith(
        QStringLiteral("The step that apply_process ran on image %1 has ended").arg(id)));
    CHECK(result.structured.toObject()
              .value(QStringLiteral("message"))
              .toString()
              .startsWith(QStringLiteral("Invert")));
    CHECK(fixture.logged(QStringLiteral("fragt nach dem Ergebnis")));

    // A save the program started gives its message in English as well.
    {
        PoolGate saving(fixture.pool);
        QObject user;
        REQUIRE(fixture.session(id).save_as(&user, text_of(fixture.directory / "saved.fits"),
                                            starbench::SaveOptions{}, std::nullopt));
        const auto saved = start_call(fixture, QStringLiteral("step_result"),
                                      image_arguments(id, {{QStringLiteral("wait_seconds"), 60}}));
        saving.release();
        REQUIRE(wait_until([&] { return saved->has_value(); }));
        INFO(Fixture::text(**saved).toStdString());
        CHECK((*saved)
                  ->structured.toObject()
                  .value(QStringLiteral("message"))
                  .toString()
                  .startsWith(QStringLiteral("Saved ")));
    }

    // The words for want of memory, which a step's worker words in the program's language, are
    // English in the answers of the server.
    const starbench::app::Failure memory{
        starbench::app::Failure::Kind::out_of_memory,
        QStringLiteral("Für diesen Schritt reicht der Speicher nicht.")};
    CHECK(starbench::app::failure_message(memory).startsWith(QStringLiteral("Für diesen Schritt")));
    {
        const starbench::app::SourceTexts english;
        CHECK(starbench::app::failure_message(memory) ==
              QStringLiteral("There is not enough memory for this step. Close other images or "
                             "programs and try again."));
    }
}

TEST_CASE("mcp tools: apply_process keeps the part a process takes out", "[app][mcp][removed]") {
    const ExternalToolsRestored restored;
    Fixture fixture("keep_removed");
    // After the window, which sets the tools as its settings have them. The fake tool gives
    // 0.5 x input + 0.25: it takes something away where the image is brighter than 0.5.
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    const int id =
        fixture.open(fixture.write(ramp_image(560, 512, 0.0, 1.0 / 560.0), "field.fits"));
    ImageSession& session = fixture.session(id);
    const starbench::Document& document = session.document();
    const auto removal = [&](const QString& keep) {
        QJsonObject arguments = apply_arguments(id, QStringLiteral("starnet_star_removal"));
        arguments.insert(QStringLiteral("keep_removed"), keep);
        return arguments;
    };

    // describe_process says what a process takes out and what model it fits.
    const QJsonObject described =
        fixture.success(QStringLiteral("describe_process"),
                        {{QStringLiteral("process"), QStringLiteral("starnet_star_removal")}});
    CHECK(described.value(QStringLiteral("takes_out")) == QStringLiteral("Stars"));
    CHECK(described.value(QStringLiteral("fits_model")).isNull());
    CHECK(fixture
              .success(QStringLiteral("describe_process"),
                       {{QStringLiteral("process"), QStringLiteral("curves")}})
              .value(QStringLiteral("takes_out"))
              .isNull());

    // As a layer to add: one run, the layer above, named in the result; the layer is steps of
    // its own, which undo takes back with the step of the process.
    const auto undo_all = [&] {
        fixture.success(QStringLiteral("undo"),
                        image_arguments(id, {{QStringLiteral("count"),
                                              static_cast<qint64>(document.history_position())}}));
    };
    const QJsonObject layered =
        fixture.success(QStringLiteral("apply_process"), removal(QStringLiteral("layer_added")));
    // StarNet runs its network where it finds a graphics card: the result names no device of
    // Starbench's, as list_images does while it runs.
    CHECK(layered.value(QStringLiteral("device")).isNull());
    CHECK(layered.value(QStringLiteral("tool_device")) == QStringLiteral("tool_chooses"));
    CHECK_FALSE(
        layered.value(QStringLiteral("message")).toString().contains(QStringLiteral(" on CPU")));
    REQUIRE(document.layer_count() == 2);
    const starbench::Layer& stars = document.layer_at(1);
    CHECK(stars.name() == "Stars");
    CHECK(stars.blend_mode() == starbench::BlendMode::add);
    const QJsonObject part = layered.value(QStringLiteral("kept_part")).toObject();
    CHECK(part.value(QStringLiteral("part")) == QStringLiteral("Stars"));
    CHECK(part.value(QStringLiteral("as")) == QStringLiteral("layer_added"));
    CHECK(part.value(QStringLiteral("layer")).toInteger() == static_cast<qint64>(stars.id()));
    CHECK(part.value(QStringLiteral("layer_name")) == QStringLiteral("Stars"));
    CHECK(layered.value(QStringLiteral("opened_images")).toArray().isEmpty());
    undo_all();
    REQUIRE(document.layer_count() == 1);

    // As a layer to screen.
    fixture.success(QStringLiteral("apply_process"), removal(QStringLiteral("layer_screened")));
    REQUIRE(document.layer_count() == 2);
    CHECK(document.layer_at(1).blend_mode() == starbench::BlendMode::screen);
    undo_all();
    REQUIRE(document.layer_count() == 1);

    // As an image of its own: no layer, the image opens and the result names it.
    const auto before = fixture.window.image_windows().size();
    const McpToolResult imaged =
        fixture.call(QStringLiteral("apply_process"), removal(QStringLiteral("image_added")));
    INFO(Fixture::text(imaged).toStdString());
    REQUIRE_FALSE(imaged.error);
    CHECK(document.layer_count() == 1);
    REQUIRE(fixture.window.image_windows().size() == before + 1);
    const QJsonArray opened =
        imaged.structured.toObject().value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].toObject().value(QStringLiteral("name")) == QStringLiteral("field_stars"));
    const int stars_id = opened[0].toObject().value(QStringLiteral("id")).toInt();
    CHECK(stars_id > id);
    CHECK(fixture.session(stars_id).name() == QStringLiteral("field_stars"));
    CHECK(Fixture::summary(imaged).endsWith(
        QStringLiteral("Opened image %1 (field_stars).").arg(stars_id)));
    CHECK(imaged.structured.toObject()
              .value(QStringLiteral("kept_part"))
              .toObject()
              .value(QStringLiteral("as")) == QStringLiteral("image_added"));

    // Refused: a word that is none of the choices, a process that takes nothing out, together
    // with keep_model, and a mask as the target; the image stays as it was.
    const auto steps = document.history().size();
    CHECK(fixture.failure(QStringLiteral("apply_process"), removal(QStringLiteral("kept")))
              .contains(QStringLiteral("keep_removed must be discarded, layer_added")));
    QJsonObject curves = apply_arguments(id, QStringLiteral("curves"));
    curves.insert(QStringLiteral("keep_removed"), QStringLiteral("layer_added"));
    CHECK(fixture.failure(QStringLiteral("apply_process"), curves)
              .contains(QStringLiteral("curves takes nothing out of the image")));
    QJsonObject stars_only = removal(QStringLiteral("image_added"));
    stars_only.insert(QStringLiteral("parameters"),
                      QJsonObject{{QStringLiteral("result"), QStringLiteral("stars")}});
    CHECK(fixture.failure(QStringLiteral("apply_process"), stars_only)
              .contains(QStringLiteral("takes nothing out")));
    QJsonObject both = removal(QStringLiteral("layer_added"));
    both.insert(QStringLiteral("keep_model"), QStringLiteral("layer"));
    CHECK(fixture.failure(QStringLiteral("apply_process"), both)
              .contains(QStringLiteral("fits no model to keep")));
    const qint64 bottom = static_cast<qint64>(document.layer_at(0).id());
    fixture.success(
        QStringLiteral("change_layer"),
        image_arguments(id, {{QStringLiteral("layer"), bottom},
                             {QStringLiteral("action"), QStringLiteral("add_mask_showing_all")}}));
    fixture.success(QStringLiteral("change_layer"),
                    image_arguments(id, {{QStringLiteral("layer"), bottom},
                                         {QStringLiteral("action"), QStringLiteral("set_active")},
                                         {QStringLiteral("mask"), true}}));
    CHECK(fixture.failure(QStringLiteral("apply_process"), removal(QStringLiteral("layer_added")))
              .contains(QStringLiteral("keep_removed needs the pixels of a layer")));
    CHECK(document.history().size() == steps + 1);
}

TEST_CASE("mcp tools: apply_process makes new images as the process windows do",
          "[app][mcp][new_image]") {
    Fixture fixture("new_image");
    const Image red = ramp_image(48, 32, 0.1, 0.01);
    const Image green = ramp_image(48, 32, 0.2, 0.005);
    const Image blue = ramp_image(48, 32, 0.3, 0.002);
    const int ha = fixture.open(fixture.write(red, "Ha.fits"));
    fixture.open(fixture.write(green, "OIII.fits"));
    fixture.open(fixture.write(blue, "B.fits"));
    const auto images = fixture.window.image_windows().size();

    // Pixel Math into a new image of three channels; the image stays as it is.
    const QJsonObject palette = fixture.success(
        QStringLiteral("apply_process"),
        {{QStringLiteral("image"), QStringLiteral("Ha")},
         {QStringLiteral("process"), QStringLiteral("pixel_math")},
         {QStringLiteral("parameters"),
          QJsonObject{
              {QStringLiteral("expression"),
               QStringLiteral("by_channel(image(\"Ha\"), (image(\"Ha\") + image(\"OIII\")) / 2, "
                              "image(\"OIII\"))")}}},
         {QStringLiteral("new_image"), true}});
    REQUIRE(fixture.window.image_windows().size() == images + 1);
    const QJsonArray opened = palette.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].toObject().value(QStringLiteral("name")) == QStringLiteral("Ha_pixel_math"));
    const int made = opened[0].toObject().value(QStringLiteral("id")).toInt();
    REQUIRE(fixture.session(made).image()->channels() == 3);
    CHECK(fixture.session(made).image()->plane(0)[7] == red.samples()[7]);
    CHECK(fixture.session(made).image()->plane(2)[7] == green.samples()[7]);
    CHECK(fixture.session(ha).document().history().empty());
    CHECK(palette.value(QStringLiteral("images")).toArray().size() == 1);
    CHECK(fixture.logged(QStringLiteral("Assistant tester makes new images from Ha with "
                                        "Pixel Math.")));

    // With a name of the call's own.
    const QJsonObject named =
        fixture.success(QStringLiteral("apply_process"),
                        {{QStringLiteral("image"), ha},
                         {QStringLiteral("process"), QStringLiteral("pixel_math")},
                         {QStringLiteral("parameters"),
                          QJsonObject{{QStringLiteral("expression"), QStringLiteral("v * 2")}}},
                         {QStringLiteral("new_image"), true},
                         {QStringLiteral("name"), QStringLiteral("Doubled")}});
    CHECK(named.value(QStringLiteral("opened_images"))
              .toArray()[0]
              .toObject()
              .value(QStringLiteral("name")) == QStringLiteral("Doubled"));

    // LRGB Combination needs no image to start from.
    const QJsonObject lrgb =
        fixture.success(QStringLiteral("apply_process"),
                        {{QStringLiteral("process"), QStringLiteral("lrgb_combination")},
                         {QStringLiteral("parameters"),
                          QJsonObject{{QStringLiteral("red"), QStringLiteral("Ha")},
                                      {QStringLiteral("green"), QStringLiteral("OIII")},
                                      {QStringLiteral("blue"), QStringLiteral("B")}}},
                         {QStringLiteral("new_image"), true}});
    const QJsonArray combined = lrgb.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(combined.size() == 1);
    CHECK(combined[0].toObject().value(QStringLiteral("name")) == QStringLiteral("LRGB"));
    CHECK(fixture.session(combined[0].toObject().value(QStringLiteral("id")).toInt())
              .image()
              ->channels() == 3);

    // Dual-band separation into the images of its two lines.
    Image colour = starbench::app::test::linear_image(40, 30, 3, 5);
    for (float& sample : colour.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    const int field = fixture.open(fixture.write(colour, "field.fits"));
    const QJsonObject lines = fixture.success(
        QStringLiteral("apply_process"),
        {{QStringLiteral("image"), field},
         {QStringLiteral("process"), QString::fromLatin1(starbench::dual_band_identifier)},
         {QStringLiteral("new_image"), true},
         {QStringLiteral("name"), QStringLiteral("Lines")}});
    const QJsonArray separated = lines.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(separated.size() == 2);
    CHECK(separated[0].toObject().value(QStringLiteral("name")) == QStringLiteral("Lines_Ha"));
    CHECK(separated[1].toObject().value(QStringLiteral("name")) == QStringLiteral("Lines_OIII"));
    CHECK(fixture.session(field).document().history().empty());

    // Refusals, with nothing made.
    const auto count = fixture.window.image_windows().size();
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       {{QStringLiteral("image"), ha},
                        {QStringLiteral("process"), QStringLiteral("curves")},
                        {QStringLiteral("new_image"), true}})
              .contains(QStringLiteral("curves makes no new image")));
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       {{QStringLiteral("process"), QStringLiteral("pixel_math")},
                        {QStringLiteral("new_image"), true}})
              .contains(QStringLiteral("the argument \"image\" is missing")));
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       {{QStringLiteral("image"), ha},
                        {QStringLiteral("process"), QStringLiteral("pixel_math")},
                        {QStringLiteral("name"), QStringLiteral("Named")}})
              .contains(QStringLiteral("name belongs to new_image")));
    for (const auto& [argument, value] :
         {std::pair{"device", QJsonValue(QStringLiteral("cpu"))},
          std::pair{"keep_removed", QJsonValue(QStringLiteral("layer_added"))},
          std::pair{"keep_model", QJsonValue(QStringLiteral("layer"))}}) {
        CAPTURE(argument);
        CHECK(fixture
                  .failure(QStringLiteral("apply_process"),
                           {{QStringLiteral("image"), ha},
                            {QStringLiteral("process"), QStringLiteral("pixel_math")},
                            {QStringLiteral("new_image"), true},
                            {QString::fromLatin1(argument), value}})
                  .contains(QStringLiteral("does not apply with new_image")));
    }
    CHECK(fixture
              .failure(QStringLiteral("apply_process"),
                       {{QStringLiteral("image"), ha},
                        {QStringLiteral("process"), QStringLiteral("pixel_math")},
                        {QStringLiteral("new_image"), true},
                        {QStringLiteral("name"), QStringLiteral("  ")}})
              .contains(QStringLiteral("name cannot be empty")));
    // A process failure of the new image: an image the expression names that is not open.
    CHECK(fixture
              .failure(
                  QStringLiteral("apply_process"),
                  {{QStringLiteral("image"), ha},
                   {QStringLiteral("process"), QStringLiteral("pixel_math")},
                   {QStringLiteral("parameters"),
                    QJsonObject{{QStringLiteral("expression"), QStringLiteral("image(\"SII\")")}}},
                   {QStringLiteral("new_image"), true}})
              .contains(QStringLiteral("no open image is called \"SII\"")));
    // LRGB Combination without blue makes nothing.
    CHECK_FALSE(fixture
                    .failure(QStringLiteral("apply_process"),
                             {{QStringLiteral("process"), QStringLiteral("lrgb_combination")},
                              {QStringLiteral("parameters"),
                               QJsonObject{{QStringLiteral("red"), QStringLiteral("Ha")},
                                           {QStringLiteral("green"), QStringLiteral("OIII")}}},
                              {QStringLiteral("new_image"), true}})
                    .isEmpty());
    CHECK(fixture.window.image_windows().size() == count);
}

TEST_CASE("mcp tools: combine_channels makes a colour image of one-channel images",
          "[app][mcp][combine_channels]") {
    Fixture fixture("combine_channels");
    const Image red = ramp_image(40, 24, 0.1, 0.01);
    const Image green = ramp_image(40, 24, 0.2, 0.005);
    const Image blue = ramp_image(40, 24, 0.3, 0.002);
    fixture.open(fixture.write(red, "M42_R.fits"));
    fixture.open(fixture.write(green, "M42_G.fits"));
    fixture.open(fixture.write(blue, "M42_B.fits"));
    const QJsonArray rgb{QStringLiteral("M42_R"), QStringLiteral("M42_G"), QStringLiteral("M42_B")};
    const auto plane_equals = [](const Image& image, std::size_t channel, const Image& grey) {
        const auto plane = image.plane(channel);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            if (std::abs(plane[i] - grey.samples()[i]) > 1e-6F) {
                return false;
            }
        }
        return true;
    };

    // Three images without a mix: red, green and blue in their order.
    const QJsonObject plain =
        fixture.success(QStringLiteral("combine_channels"), {{QStringLiteral("images"), rgb}});
    QJsonArray opened = plain.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    {
        const Image& made =
            *fixture.session(opened[0].toObject().value(QStringLiteral("id")).toInt()).image();
        REQUIRE(made.channels() == 3);
        CHECK(plane_equals(made, 0, red));
        CHECK(plane_equals(made, 1, green));
        CHECK(plane_equals(made, 2, blue));
    }
    CHECK(fixture.logged(
        QStringLiteral("Assistant tester combines M42_R, M42_G, M42_B into a colour image.")));

    // A preset by the filters, guessed from the names or given; with a name of its own.
    fixture.open(fixture.write(red, "M42_Ha.fits"));
    fixture.open(fixture.write(green, "M42_OIII.fits"));
    const QJsonArray lines{QStringLiteral("M42_Ha"), QStringLiteral("M42_OIII")};
    const QJsonObject hoo = fixture.success(QStringLiteral("combine_channels"),
                                            {{QStringLiteral("images"), lines},
                                             {QStringLiteral("preset"), QStringLiteral("hoo")},
                                             {QStringLiteral("name"), QStringLiteral("HOO")}});
    opened = hoo.value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].toObject().value(QStringLiteral("name")) == QStringLiteral("HOO"));
    {
        const Image& made =
            *fixture.session(opened[0].toObject().value(QStringLiteral("id")).toInt()).image();
        CHECK(plane_equals(made, 0, red));
        CHECK(plane_equals(made, 1, green));
        CHECK(plane_equals(made, 2, green));
    }
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), lines},
                        {QStringLiteral("preset"), QStringLiteral("hoo")},
                        {QStringLiteral("filters"),
                         QJsonArray{QStringLiteral("red"), QStringLiteral("green")}}})
              .contains(QStringLiteral("hoo needs")));

    // Weights per colour, and colours by hue.
    const QJsonObject weighted = fixture.success(
        QStringLiteral("combine_channels"),
        {{QStringLiteral("images"), lines},
         {QStringLiteral("weights"),
          QJsonArray{QJsonArray{1.0, 0.0}, QJsonArray{0.0, 1.0}, QJsonArray{0.0, 1.0}}}});
    {
        const Image& made = *fixture
                                 .session(weighted.value(QStringLiteral("opened_images"))
                                              .toArray()[0]
                                              .toObject()
                                              .value(QStringLiteral("id"))
                                              .toInt())
                                 .image();
        CHECK(plane_equals(made, 0, red));
        CHECK(plane_equals(made, 2, green));
    }
    fixture.success(
        QStringLiteral("combine_channels"),
        {{QStringLiteral("images"), lines},
         {QStringLiteral("colours"), QJsonArray{QJsonObject{{QStringLiteral("hue"), 0.0}},
                                                QJsonObject{{QStringLiteral("hue"), 180.0}}}}});
    // Another colour space, and the lightness of another image.
    fixture.success(
        QStringLiteral("combine_channels"),
        {{QStringLiteral("images"), rgb}, {QStringLiteral("space"), QStringLiteral("hsv")}});
    fixture.success(QStringLiteral("combine_channels"),
                    {{QStringLiteral("images"), rgb},
                     {QStringLiteral("lightness"), QStringLiteral("M42_Ha")},
                     {QStringLiteral("lightness_strength"), 0.5}});

    // Refusals, with nothing made.
    const auto count = fixture.window.image_windows().size();
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), lines},
                        {QStringLiteral("preset"), QStringLiteral("hoo")},
                        {QStringLiteral("weights"), QJsonArray{}}})
              .contains(QStringLiteral("Give one of preset, weights and colours")));
    CHECK(fixture.failure(QStringLiteral("combine_channels"), {{QStringLiteral("images"), lines}})
              .contains(QStringLiteral("which takes three images, not 2")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), lines},
                        {QStringLiteral("preset"), QStringLiteral("rainbow")}})
              .contains(QStringLiteral("preset must be one of rgb, sho")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), lines},
                        {QStringLiteral("weights"), QJsonArray{QJsonArray{1.0}}}})
              .contains(QStringLiteral("\"weights\" must hold three lists")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), rgb},
                        {QStringLiteral("space"), QStringLiteral("lab")},
                        {QStringLiteral("lightness"), QStringLiteral("M42_Ha")}})
              .contains(QStringLiteral("lightness belongs to rgb, hsv and hsi")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), rgb},
                        {QStringLiteral("space"), QStringLiteral("cmyk")}})
              .contains(QStringLiteral("space must be one of rgb, hsv")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"),
                         QJsonArray{QStringLiteral("M42_R"), QStringLiteral("M42_R"),
                                    QStringLiteral("M42_B")}}})
              .contains(QStringLiteral("named twice")));
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"),
                         QJsonArray{QStringLiteral("HOO"), QStringLiteral("M42_G"),
                                    QStringLiteral("M42_B")}}})
              .contains(QStringLiteral("HOO has 3 channels")));
    CHECK(
        fixture
            .failure(QStringLiteral("combine_channels"),
                     {{QStringLiteral("images"), rgb}, {QStringLiteral("lightness_strength"), 0.5}})
            .contains(QStringLiteral("lightness_strength belongs to lightness")));
    CHECK(fixture.failure(QStringLiteral("combine_channels"), {{QStringLiteral("images"), 3}})
              .contains(QStringLiteral("\"images\" must be a list")));
    CHECK(fixture.window.image_windows().size() == count);
}

TEST_CASE("mcp tools: describe_process is compact by default and lists choices on request",
          "[app][mcp][describe_process]") {
    Fixture fixture("describe_compact");
    const auto describe = [&](const char* process, QJsonObject more = {}) {
        more.insert(QStringLiteral("process"), QString::fromLatin1(process));
        return fixture.success(QStringLiteral("describe_process"), more);
    };
    const auto size_of = [](const QJsonObject& object) {
        return QJsonDocument(object).toJson(QJsonDocument::Compact).size();
    };

    // Compact: the parameters with type, default and range; no help, schema or credits.
    const QJsonObject compact = describe("spectrophotometric_colour_calibration");
    CHECK(compact.value(QStringLiteral("detail")) == QStringLiteral("compact"));
    CHECK_FALSE(compact.contains(QStringLiteral("parameters_schema")));
    CHECK_FALSE(compact.contains(QStringLiteral("credits")));
    const QJsonObject full = describe("spectrophotometric_colour_calibration",
                                      {{QStringLiteral("detail"), QStringLiteral("full")}});
    CHECK(full.contains(QStringLiteral("parameters_schema")));
    const QJsonArray parameters = compact.value(QStringLiteral("parameters")).toArray();
    REQUIRE(parameters.size() == full.value(QStringLiteral("parameters")).toArray().size());
    QString long_choice;
    for (const QJsonValue& value : parameters) {
        const QJsonObject entry = value.toObject();
        CHECK_FALSE(entry.contains(QStringLiteral("help")));
        CHECK(entry.contains(QStringLiteral("default")));
        if (entry.contains(QStringLiteral("options_count"))) {
            long_choice = entry.value(QStringLiteral("identifier")).toString();
        }
    }
    // The largest descriptions shrink to a fraction: an agent's first call must not overflow.
    for (const char* process :
         {"spectrophotometric_colour_calibration", "broadband_star_colour", "flux_calibration",
          "pixel_math", "curves", "dual_band_separation", "generalised_hyperbolic_stretch"}) {
        CAPTURE(process);
        const auto compact_size = size_of(describe(process));
        const auto full_size =
            size_of(describe(process, {{QStringLiteral("detail"), QStringLiteral("full")}}));
        CHECK(compact_size * 2 < full_size);
        CHECK(compact_size < 16 * 1024);
    }

    // The options of a long choice in full, narrowed by a filter.
    REQUIRE_FALSE(long_choice.isEmpty());
    const QJsonObject choices = describe("spectrophotometric_colour_calibration",
                                         {{QStringLiteral("choices_of"), long_choice}});
    const QJsonArray options = choices.value(QStringLiteral("options")).toArray();
    CHECK(options.size() == choices.value(QStringLiteral("count")).toInteger());
    CHECK(options.size() > starbench::app::mcp_listed_options);
    const QString first_label = options[0].toObject().value(QStringLiteral("label")).toString();
    const QJsonObject filtered = describe("spectrophotometric_colour_calibration",
                                          {{QStringLiteral("choices_of"), long_choice},
                                           {QStringLiteral("filter"), first_label.toUpper()}});
    const QJsonArray narrowed = filtered.value(QStringLiteral("options")).toArray();
    CHECK_FALSE(narrowed.isEmpty());
    CHECK(narrowed.size() < options.size());
    for (const QJsonValue& option : narrowed) {
        const QJsonObject entry = option.toObject();
        CHECK((entry.value(QStringLiteral("label"))
                   .toString()
                   .contains(first_label, Qt::CaseInsensitive) ||
               entry.value(QStringLiteral("identifier"))
                   .toString()
                   .contains(first_label, Qt::CaseInsensitive) ||
               entry.value(QStringLiteral("help"))
                   .toString()
                   .contains(first_label, Qt::CaseInsensitive) ||
               entry.value(QStringLiteral("group"))
                   .toString()
                   .contains(first_label, Qt::CaseInsensitive)));
    }
    // The reference of a text.
    const QJsonObject reference =
        describe("pixel_math", {{QStringLiteral("choices_of"), QStringLiteral("expression")},
                                {QStringLiteral("filter"), QStringLiteral("median")}});
    CHECK_FALSE(reference.value(QStringLiteral("reference")).toArray().isEmpty());
    CHECK(reference.value(QStringLiteral("reference")).toArray().size() <
          reference.value(QStringLiteral("count")).toInteger());

    // Refusals.
    const auto refused = [&](QJsonObject arguments) {
        return fixture.failure(QStringLiteral("describe_process"), arguments);
    };
    CHECK(refused({{QStringLiteral("process"), QStringLiteral("curves")},
                   {QStringLiteral("detail"), QStringLiteral("short")}})
              .contains(QStringLiteral("detail must be compact or full")));
    CHECK(refused({{QStringLiteral("process"), QStringLiteral("curves")},
                   {QStringLiteral("filter"), QStringLiteral("x")}})
              .contains(QStringLiteral("filter belongs to choices_of")));
    CHECK(refused({{QStringLiteral("process"), QStringLiteral("curves")},
                   {QStringLiteral("choices_of"), QStringLiteral("interpolation")},
                   {QStringLiteral("detail"), QStringLiteral("full")}})
              .contains(QStringLiteral("leave detail out")));
    CHECK(refused({{QStringLiteral("process"), QStringLiteral("curves")},
                   {QStringLiteral("choices_of"), QStringLiteral("nope")}})
              .contains(QStringLiteral("has no parameter \"nope\"")));
    CHECK(refused({{QStringLiteral("process"), QStringLiteral("curves")},
                   {QStringLiteral("choices_of"), QStringLiteral("points")}})
              .contains(QStringLiteral("has no choices to list")));
}

TEST_CASE("mcp tools: line_profile reads the values along a line and across it",
          "[app][mcp][line_profile]") {
    Fixture fixture("line_profile");
    // Grey, 0.1 + 0.02 x: exact between the centres.
    const int id = fixture.open(fixture.write(ramp_image(40, 30, 0.1, 0.02), "ramp.fits"));
    const QJsonObject along = fixture.success(
        QStringLiteral("line_profile"),
        image_arguments(id, {{QStringLiteral("points"),
                              QJsonArray{QJsonArray{5.5, 10.5}, QJsonArray{25.5, 10.5}}}}));
    CHECK(along.value(QStringLiteral("length")).toDouble() == Catch::Approx(20.0));
    CHECK(along.value(QStringLiteral("channels")) == 1);
    const QJsonArray samples = along.value(QStringLiteral("samples")).toArray();
    REQUIRE(samples.size() == 21);
    CHECK(along.value(QStringLiteral("count")) == 21);
    for (const QJsonValue& value : samples) {
        const QJsonArray row = value.toArray();
        REQUIRE(row.size() == 5);
        const double x = row[1].toDouble();
        CHECK(row[0].toDouble() == Catch::Approx(x - 5.5));
        CHECK(row[2].toDouble() == Catch::Approx(10.5));
        CHECK(row[3].toInt() == 1);
        CHECK(row[4].toDouble() == Catch::Approx(0.1 + 0.02 * x).margin(1e-6));
    }
    CHECK(fixture.logged(QStringLiteral("Assistant tester reads a profile of ramp.")));

    // A cross profile at the middle runs from the left of the path to its right: for a path to
    // the right, from top to bottom; the values stay those of its x.
    const QJsonObject crossed = fixture.success(
        QStringLiteral("line_profile"),
        image_arguments(id, {{QStringLiteral("points"),
                              QJsonArray{QJsonArray{5.5, 15.0}, QJsonArray{25.5, 15.0}}},
                             {QStringLiteral("cross_at"), 10.0},
                             {QStringLiteral("cross_length"), 10.0}}));
    const QJsonObject cross = crossed.value(QStringLiteral("cross")).toObject();
    CHECK(cross.value(QStringLiteral("at")).toDouble() == 10.0);
    const QJsonArray ends = cross.value(QStringLiteral("points")).toArray();
    REQUIRE(ends.size() == 2);
    CHECK(ends[0].toArray()[1].toDouble() < ends[1].toArray()[1].toDouble());
    for (const QJsonValue& value : cross.value(QStringLiteral("samples")).toArray()) {
        CHECK(value.toArray()[4].toDouble() == Catch::Approx(0.1 + 0.02 * 15.5).margin(1e-6));
    }

    // A width averages across the line; the selection limits the pixels read.
    const QJsonObject wide = fixture.success(
        QStringLiteral("line_profile"),
        image_arguments(id, {{QStringLiteral("points"),
                              QJsonArray{QJsonArray{5.5, 10.5}, QJsonArray{25.5, 10.5}}},
                             {QStringLiteral("width"), 5}}));
    CHECK(wide.value(QStringLiteral("across")) == 5);
    CHECK(wide.value(QStringLiteral("samples")).toArray()[0].toArray()[3].toInt() == 5);
    fixture.success(QStringLiteral("select_shape"),
                    image_arguments(id, {{QStringLiteral("shape"), QStringLiteral("rectangle")},
                                         {QStringLiteral("left"), 0},
                                         {QStringLiteral("top"), 0},
                                         {QStringLiteral("width"), 15},
                                         {QStringLiteral("height"), 30}}));
    const QJsonObject selected = fixture.success(
        QStringLiteral("line_profile"),
        image_arguments(id, {{QStringLiteral("points"),
                              QJsonArray{QJsonArray{5.5, 10.5}, QJsonArray{25.5, 10.5}}},
                             {QStringLiteral("selection"), true}}));
    CHECK_FALSE(selected.value(QStringLiteral("selection")).isNull());
    for (const QJsonValue& value : selected.value(QStringLiteral("samples")).toArray()) {
        const QJsonArray row = value.toArray();
        CAPTURE(row[1].toDouble());
        CHECK((row[1].toDouble() < 15.0) == (row[3].toInt() == 1));
    }

    // Spacing, and a limit on the samples that widens it.
    const QJsonObject spaced = fixture.success(
        QStringLiteral("line_profile"),
        image_arguments(id, {{QStringLiteral("points"),
                              QJsonArray{QJsonArray{0.5, 0.5}, QJsonArray{39.5, 29.5}}},
                             {QStringLiteral("spacing"), 0.25},
                             {QStringLiteral("most_samples"), 20}}));
    CHECK(spaced.value(QStringLiteral("count")).toInt() <= 20);
    CHECK(spaced.value(QStringLiteral("spacing")).toDouble() > 0.25);

    // Refusals.
    const auto refused = [&](QJsonObject more) {
        return fixture.failure(QStringLiteral("line_profile"), image_arguments(id, more));
    };
    CHECK(refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}}}})
              .contains(QStringLiteral("points must be a list of 2 to")));
    CHECK(refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{1.0}}}})
              .contains(QStringLiteral("is no point")));
    CHECK(
        refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{5.0, 1.0}}},
                 {QStringLiteral("cross_at"), 10.0}})
            .contains(QStringLiteral("lies beyond the end of the path")));
    CHECK(
        refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{5.0, 1.0}}},
                 {QStringLiteral("cross_length"), 10.0}})
            .contains(QStringLiteral("cross_length belongs to cross_at")));
    CHECK(
        refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{5.0, 1.0}}},
                 {QStringLiteral("width"), 500}})
            .contains(QStringLiteral("width")));
    fixture.success(QStringLiteral("change_selection"),
                    image_arguments(id, {{QStringLiteral("action"), QStringLiteral("disable")}}));
    CHECK(
        refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{5.0, 1.0}}},
                 {QStringLiteral("selection"), true}})
            .contains(QStringLiteral("switched off")));
    fixture.success(QStringLiteral("change_selection"),
                    image_arguments(id, {{QStringLiteral("action"), QStringLiteral("clear")}}));
    CHECK(
        refused({{QStringLiteral("points"), QJsonArray{QJsonArray{1.0, 1.0}, QJsonArray{5.0, 1.0}}},
                 {QStringLiteral("selection"), true}})
            .contains(QStringLiteral("has no selection")));
}

#ifdef STARBENCH_WITH_TRANSLATIONS

TEST_CASE("mcp tools: the server answers in English while the interface is in German",
          "[app][mcp][language]") {
    Fixture fixture("german");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(300, 200, 3), "m31.fits"));
    const QJsonObject crop =
        apply_arguments(id, QStringLiteral("crop"), QJsonObject{{QStringLiteral("left"), 400}});
    const QString english_failure = fixture.failure(QStringLiteral("apply_process"), crop);

    // German as the program installs it: its translation, then the source texts, asked first.
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    struct Installed {
        explicit Installed(QTranslator& language) : language_(language) {
            source_ = starbench::app::install_source_text_translator(*QCoreApplication::instance());
        }
        Installed(const Installed&) = delete;
        Installed& operator=(const Installed&) = delete;
        Installed(Installed&&) = delete;
        Installed& operator=(Installed&&) = delete;
        ~Installed() {
            QCoreApplication::removeTranslator(source_);
            delete source_;
            QCoreApplication::removeTranslator(&language_);
        }
        QTranslator& language_;
        QTranslator* source_ = nullptr;
    } installed(german);
    // The interface is German.
    CHECK(QCoreApplication::translate("starbench::app::MainWindow", "&File") ==
          QStringLiteral("&Datei"));

    // A success: the text of the result is English, the console line German.
    const McpToolResult opened = fixture.call(
        QStringLiteral("open_image"),
        {{QStringLiteral("path"),
          fixture.write(starbench::app::test::linear_image(30, 20, 1), "second.fits")}});
    REQUIRE_FALSE(opened.error);
    CHECK(Fixture::summary(opened) == QStringLiteral("Opened the file. Opened image 2 (second)."));
    CHECK(fixture.logged(QStringLiteral("Assistent tester öffnet")));

    // A refusal and a failure of the step: English, the same words as without German.
    CHECK(fixture
              .failure(QStringLiteral("describe_process"),
                       {{QStringLiteral("process"), QStringLiteral("nope")}})
              .startsWith(QStringLiteral("There is no process \"nope\"")));
    CHECK(fixture.failure(QStringLiteral("apply_process"), crop) == english_failure);
    CHECK(fixture.logged(QStringLiteral("Assistent tester wendet Crop auf m31")));

    // describe_process.
    const McpToolResult described =
        fixture.call(QStringLiteral("describe_process"),
                     {{QStringLiteral("process"), QStringLiteral("pixel_math")}});
    CHECK(Fixture::text(described).startsWith(QStringLiteral("Compact description of pixel_math")));
    CHECK(described.structured.toObject().value(QStringLiteral("label")) ==
          QStringLiteral("Pixel Math"));

    // A copy: the text English, the generated name in the user's language, as the program names
    // a copy the user makes; the image's history starts in German.
    const McpToolResult copied =
        fixture.call(QStringLiteral("duplicate_image"), image_arguments(id));
    REQUIRE_FALSE(copied.error);
    const QJsonObject copy = copied.structured.toObject();
    CHECK(copy.value(QStringLiteral("name")) == QStringLiteral("m31 Kopie"));
    CHECK(Fixture::summary(copied) ==
          QStringLiteral("Made a copy of m31. Opened image 3 (m31 Kopie)."));
    CHECK(fixture.session(3).start_text() == QStringLiteral("Kopie von m31"));
    CHECK(fixture.success(QStringLiteral("history"), image_arguments(3))
              .value(QStringLiteral("start")) == QStringLiteral("Copy of m31"));
    // The history panel, filled while the call ran, shows it in German.
    const auto first_row = [&] {
        starbench::app::HistoryPanel& panel = fixture.window.history_panel();
        return panel.model().data(panel.model().index(0), Qt::DisplayRole).toString();
    };
    CHECK(fixture.window.history_panel().session() == &fixture.session(3));
    CHECK(first_row() == QStringLiteral("Kopie von m31"));

    // A kept model: the step's message English, the model image named as the program names it.
    QJsonObject removal = apply_arguments(id, QStringLiteral("gradient_removal"));
    removal.insert(QStringLiteral("keep_model"), QStringLiteral("separate_image"));
    const McpToolResult kept = fixture.call(QStringLiteral("apply_process"), removal);
    INFO(Fixture::text(kept).toStdString());
    REQUIRE_FALSE(kept.error);
    const QJsonArray model =
        kept.structured.toObject().value(QStringLiteral("opened_images")).toArray();
    REQUIRE(model.size() == 1);
    const QString model_name = model[0].toObject().value(QStringLiteral("name")).toString();
    CHECK(Fixture::summary(kept).endsWith(QStringLiteral("Opened image 4 (%1).").arg(model_name)));
    const QString message = kept.structured.toObject().value(QStringLiteral("message")).toString();
    CHECK_FALSE(message.isEmpty());
    // The same message as without German, which the session gives for every step: no umlaut, no
    // German word of the translation's own.
    for (const QString& word : {QStringLiteral("ä"), QStringLiteral("ö"), QStringLiteral("ü"),
                                QStringLiteral(" und "), QStringLiteral(" auf ")}) {
        CHECK_FALSE(message.contains(word));
    }
    const auto images =
        fixture.success(QStringLiteral("list_images")).value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 4);
    CHECK(images.last().toObject().value(QStringLiteral("copied_from")) ==
          QStringLiteral("the background of m31"));
    CHECK(fixture.success(QStringLiteral("history"), image_arguments(4))
              .value(QStringLiteral("start")) == QStringLiteral("Copy of the background of m31"));
    CHECK(fixture.session(4).copied_from() != QStringLiteral("the background of m31"));
    // Why an undo stopped short: English too.
    const McpToolResult undone =
        fixture.call(QStringLiteral("undo"), image_arguments(id, {{QStringLiteral("count"), 3}}));
    CHECK(undone.error);
    CHECK(undone.structured.toObject().value(QStringLiteral("steps")).toInt() == 1);
    CHECK(Fixture::text(undone).contains(QStringLiteral("There is nothing more to undo in m31.")));
    // A new image of a combination: the answer and what it says the image came from are
    // English, also when they are built after the work, outside the call.
    const McpToolResult joined =
        fixture.call(QStringLiteral("apply_process"),
                     {{QStringLiteral("process"), QStringLiteral("lrgb_combination")},
                      {QStringLiteral("parameters"),
                       QJsonObject{{QStringLiteral("red"), QStringLiteral("second")},
                                   {QStringLiteral("green"), QStringLiteral("second")},
                                   {QStringLiteral("blue"), QStringLiteral("second")}}},
                      {QStringLiteral("new_image"), true}});
    INFO(Fixture::text(joined).toStdString());
    REQUIRE_FALSE(joined.error);
    CHECK(Fixture::text(joined).contains(QStringLiteral("from the LRGB combination of second")));
    // What the image itself says it came from stays in the user's language, as a copy's does.
    CHECK_FALSE(Fixture::summary(joined).contains(QStringLiteral("Kombination")));

    // A copy with the history: the answer English, the panel German.
    const QJsonObject with_history =
        fixture.success(QStringLiteral("duplicate_image"),
                        image_arguments(id, {{QStringLiteral("history"), true}}));
    const int copy_id = with_history.value(QStringLiteral("id")).toInt();
    CHECK(fixture.window.history_panel().session() == &fixture.session(copy_id));
    CHECK(first_row() == QStringLiteral("Geöffnet (Protokoll von m31)"));
    CHECK(fixture.success(QStringLiteral("history"), image_arguments(copy_id))
              .value(QStringLiteral("start")) == QStringLiteral("Opened (history of m31)"));

    fixture.success(QStringLiteral("apply_process"),
                    apply_arguments(id, QStringLiteral("statistical_stretch")));
    CHECK(Fixture::summary(fixture.call(QStringLiteral("undo"), image_arguments(id))) ==
          QStringLiteral("Statistical Stretch was undone in m31."));
    fixture.success(QStringLiteral("add_adjustment_layer"),
                    apply_arguments(id, QStringLiteral("curves"), {}, QString()));
    const auto steps = fixture.success(QStringLiteral("history"), image_arguments(id))
                           .value(QStringLiteral("steps"))
                           .toArray();
    REQUIRE_FALSE(steps.isEmpty());
    // The layer's name is a name in the document: the label of the process as the program shows
    // it (its translated declaration; the processes of the tests keep the English one). The
    // process in brackets is English.
    const auto& curves = *starbench::find_process("curves");
    const auto& layered = fixture.session(id).document();
    CHECK(layered.layer(layered.active_layer()).name() == curves.declaration().label);
    CHECK(steps.last().toObject().value(QStringLiteral("description")) ==
          QStringLiteral("Add the adjustment layer '%1' (Curves)")
              .arg(QString::fromStdString(curves.declaration().label)));

    // The texts of the interface outside a call are German again.
    CHECK(QCoreApplication::translate("starbench::app::ImageSession", "Opened") ==
          QStringLiteral("Geöffnet"));
}

#endif

namespace {

/// Two fields of a mosaic with a gain between them, open in the fixture; their ids.
std::vector<int> open_two_fields(Fixture& fixture) {
    const starbench::SkyPosition centre{201.4, 41.2};
    const starbench::SkyGrid grid{centre, 2.0, 0.0};
    const auto sky = starbench::test::truth_sky(centre, 0.2, 2500, 6.0, 3);
    auto tiles = starbench::test::grid_layout(2, 1, 160, 120, 40);
    tiles[0].gain = {0.9};
    std::vector<int> ids;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i].noise = 0.002;
        ids.push_back(
            fixture.open(fixture.write(starbench::test::render_grid_field(sky, grid, tiles[i]),
                                       ("Tile_" + std::to_string(i + 1) + ".fits").c_str())));
    }
    return ids;
}

/// Delivers the end of the step of one session that has been computed, and nothing else: the
/// ends of the other sessions' steps stay queued.
void end_computed_step(ImageSession& session) {
    for (QFutureWatcherBase* watcher : session.findChildren<QFutureWatcherBase*>()) {
        QCoreApplication::sendPostedEvents(watcher);
    }
}

} // namespace

TEST_CASE("mcp tools: an empty image selector names no image", "[app][mcp][names]") {
    Fixture fixture("empty_selector");
    const int saved =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 1), "s.fits"));
    // A copy has no file, so no file name to match.
    const QJsonObject copy =
        fixture.success(QStringLiteral("duplicate_image"), image_arguments(saved));
    CHECK(fixture.session(copy.value(QStringLiteral("id")).toInt()).file_name().isEmpty());
    for (const QString& selector : {QString(), QStringLiteral("   ")}) {
        CHECK(
            fixture
                .failure(QStringLiteral("close_image"), {{QStringLiteral("image"), selector},
                                                         {QStringLiteral("discard_changes"), true}})
                .contains(QStringLiteral("not an empty text")));
    }
    CHECK(fixture.window.image_windows().size() == 2);
}

TEST_CASE("mcp tools: arguments that do not fit are refused before anything happens",
          "[app][mcp][arguments]") {
    Fixture fixture("arguments");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 3), "a.fits"));
    const int other =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 3, 2), "b.fits"));
    ImageSession& session = fixture.session(id);

    // A reference longer than the engine takes: refused, not thrown.
    CHECK(fixture
              .failure(QStringLiteral("match_fields"),
                       {{QStringLiteral("images"), QJsonArray{id, other}},
                        {QStringLiteral("reference"), QString(1025, QLatin1Char('x'))}})
              .contains(QStringLiteral("reference_field")));

    // A value of the wrong type, read after the general check before.
    QJsonObject crop = apply_arguments(id, QStringLiteral("crop"));
    crop.insert(QStringLiteral("common_area"), QStringLiteral("true"));
    CHECK(fixture.failure(QStringLiteral("apply_process"), crop)
              .contains(QStringLiteral("must be true or false")));
    QJsonObject mask =
        apply_arguments(id, QStringLiteral("star_selection"), {}, QStringLiteral("tpu"));
    mask.insert(QStringLiteral("result"), QStringLiteral("mask_image"));
    CHECK(fixture.failure(QStringLiteral("make_selection"), mask)
              .contains(QStringLiteral("device must be")));
    CHECK(fixture
              .failure(QStringLiteral("add_group"),
                       image_arguments(id, {{QStringLiteral("layer"), 0}}))
              .contains(QStringLiteral("\"layer\" must be from 1")));
    CHECK(fixture
              .failure(QStringLiteral("register_frames"),
                       {{QStringLiteral("frames"), QJsonArray{QStringLiteral("/x.fits")}},
                        {QStringLiteral("folder"), text_of(fixture.directory)},
                        {QStringLiteral("record"), 123}})
              .contains(QStringLiteral("\"record\"")));

    // An explicit null is no omission.
    CHECK(fixture
              .failure(QStringLiteral("undo"),
                       image_arguments(id, {{QStringLiteral("count"), QJsonValue::Null}}))
              .contains(QStringLiteral("not null")));
    QJsonObject no_parameters = apply_arguments(id, QStringLiteral("arcsinh_stretch"));
    no_parameters.insert(QStringLiteral("parameters"), QJsonValue::Null);
    CHECK(fixture.failure(QStringLiteral("apply_process"), no_parameters)
              .contains(QStringLiteral("parameters must be an object")));
    CHECK(fixture
              .failure(QStringLiteral("render_view"), {{QStringLiteral("image"), QJsonValue::Null}})
              .contains(QStringLiteral("not null")));
    CHECK(session.document().history().empty());

    // Defaults given explicitly are as good as left out.
    fixture.success(QStringLiteral("describe_process"),
                    {{QStringLiteral("process"), QStringLiteral("dual_band_separation")},
                     {QStringLiteral("choices_of"), QStringLiteral("camera")},
                     {QStringLiteral("detail"), QStringLiteral("compact")}});
    fixture.success(
        QStringLiteral("save_image"),
        image_arguments(id, {{QStringLiteral("path"), text_of(fixture.directory / "explicit.fits")},
                             {QStringLiteral("as_shown"), false},
                             {QStringLiteral("quality"), starbench::default_jpeg_quality}}));
    CHECK(fixture
              .failure(QStringLiteral("save_image"),
                       image_arguments(
                           id, {{QStringLiteral("path"), text_of(fixture.directory / "shown.fits")},
                                {QStringLiteral("as_shown"), true}}))
              .contains(QStringLiteral("only")));

    // What the schemas publish is what the tools take.
    const QJsonArray definitions = fixture.tools.definitions();
    const auto property = [&](const char* tool, const char* name) {
        for (const QJsonValue& entry : definitions) {
            const QJsonObject definition = entry.toObject();
            if (definition.value(QStringLiteral("name")) == QLatin1String(tool)) {
                return definition.value(QStringLiteral("inputSchema"))
                    .toObject()
                    .value(QStringLiteral("properties"))
                    .toObject()
                    .value(QLatin1String(name))
                    .toObject();
            }
        }
        FAIL("no tool " << tool);
        return QJsonObject();
    };
    CHECK(property("get_sample_values", "width").value(QStringLiteral("maximum")).toInt() ==
          McpTools::largest_sample_region);
    CHECK(property("render_view", "display_stretch").value(QStringLiteral("enum")).toArray() ==
          QJsonArray{true, false, QStringLiteral("window")});
    CHECK(property("line_profile", "spacing").value(QStringLiteral("maximum")).toDouble() ==
          McpTools::largest_profile_length);
    CHECK(property("fill", "opacity").value(QStringLiteral("exclusiveMinimum")).toInt() == 0);
    CHECK_FALSE(property("save_image", "sample_format").contains(QStringLiteral("default")));
    CHECK(property("integrate_frames", "common_area_share")
              .value(QStringLiteral("minimum"))
              .toDouble() == 1e-9);
    CHECK(property("combine_channels", "colours")
              .value(QStringLiteral("items"))
              .toObject()
              .value(QStringLiteral("additionalProperties")) == false);
}

TEST_CASE("mcp tools: a misspelt property of a colour of combine_channels is refused",
          "[app][mcp][arguments]") {
    Fixture fixture("combine_misspelt");
    QJsonArray images;
    QJsonArray colours;
    for (int i = 0; i < 3; ++i) {
        images.append(fixture.open(fixture.write(
            starbench::app::test::linear_image(40, 30, 1, static_cast<unsigned>(i + 1)),
            ("c" + std::to_string(i) + ".fits").c_str())));
        colours.append(QJsonObject{{QStringLiteral("hue"), 120.0 * i}});
    }
    QJsonArray misspelt = colours;
    misspelt[0] = QJsonObject{{QStringLiteral("hue"), 0}, {QStringLiteral("strenght"), 0.1}};
    CHECK(fixture
              .failure(QStringLiteral("combine_channels"),
                       {{QStringLiteral("images"), images}, {QStringLiteral("colours"), misspelt}})
              .contains(QStringLiteral("colours:")));
    CHECK(fixture.window.image_windows().size() == 3);
}

TEST_CASE("mcp tools: apply_process names only the image its own step opened",
          "[app][mcp][gradient_removal]") {
    Fixture fixture("kept_model_alone");
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(160, 120, 3), "g.fits"));
    const int other =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 1), "o.fits"));
    QJsonObject arguments = apply_arguments(id, QStringLiteral("gradient_removal"));
    arguments.insert(QStringLiteral("keep_model"), QStringLiteral("separate_image"));
    auto result = std::make_shared<std::optional<McpToolResult>>();
    fixture.tools.call(QStringLiteral("apply_process"), arguments, fixture.client,
                       [result](McpToolResult value) { *result = value; });
    REQUIRE(fixture.session(id).busy());
    // An unrelated image opens while the step runs (its end has not reached the GUI thread).
    const std::optional<int> copy = fixture.workspace.duplicate(other, false);
    REQUIRE(copy.has_value());
    REQUIRE(wait_until([&] { return result->has_value(); }));
    INFO(Fixture::text(**result).toStdString());
    REQUIRE_FALSE((*result)->error);
    const QJsonArray opened =
        (*result)->structured.toObject().value(QStringLiteral("opened_images")).toArray();
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].toObject().value(QStringLiteral("id")).toInt() != *copy);
    CHECK(fixture.window.image_windows().size() == 4);
}

TEST_CASE("mcp tools: match_fields settles each field once and finds a renamed field",
          "[app][mcp][sky_mosaic]") {
    Fixture fixture("match_fields_settled");
    const std::vector<int> ids = open_two_fields(fixture);
    ImageSession& first = fixture.session(ids[0]);
    auto result = std::make_shared<std::optional<McpToolResult>>();
    fixture.tools.call(QStringLiteral("match_fields"),
                       {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}},
                        {QStringLiteral("reference"), QStringLiteral("Tile_2")}},
                       fixture.client, [result](McpToolResult value) { *result = value; });
    // The second field is renamed while its step runs; its report keeps the name it had.
    REQUIRE(fixture.workspace.rename(ids[1], QStringLiteral("Renamed")).isEmpty());
    fixture.pool.waitForDone();
    // The first field's step ends, then the field is closed while the second's end is queued.
    end_computed_step(first);
    REQUIRE_FALSE(first.busy());
    fixture.workspace.close(ids[0]);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    REQUIRE(wait_until([&] { return result->has_value(); }));
    INFO(Fixture::text(**result).toStdString());
    REQUIRE_FALSE((*result)->error);
    const QJsonArray fields =
        (*result)->structured.toObject().value(QStringLiteral("fields")).toArray();
    REQUIRE(fields.size() == 2);
    for (const QJsonValue& entry : fields) {
        CHECK(entry.toObject().value(QStringLiteral("channels")).toArray().size() == 1);
    }
}

TEST_CASE("mcp tools: cancelling match_fields leaves a step another started on a field",
          "[app][mcp][sky_mosaic]") {
    Fixture fixture("match_fields_cancel");
    const std::vector<int> ids = open_two_fields(fixture);
    ImageSession& first = fixture.session(ids[0]);
    auto result = std::make_shared<std::optional<McpToolResult>>();
    const auto cancel = fixture.tools.call(
        QStringLiteral("match_fields"), {{QStringLiteral("images"), QJsonArray{ids[0], ids[1]}}},
        fixture.client, [result](McpToolResult value) { *result = value; });
    REQUIRE(cancel);
    fixture.pool.waitForDone();
    end_computed_step(first);
    REQUIRE(first.document().history().size() == 1);

    // Every thread of the pool waits, so that the next step cannot start before the
    // cancellation.
    QSemaphore gate;
    std::atomic<int> waiting{0};
    const int threads = fixture.pool.maxThreadCount();
    for (int i = 0; i < threads; ++i) {
        fixture.pool.start([&] {
            ++waiting;
            gate.acquire();
        });
    }
    while (waiting.load() < threads) {
        QThread::yieldCurrentThread();
    }
    // The user's step on the field that has finished.
    QObject user;
    const auto& stretch = starbench::app::test::process("arcsinh_stretch");
    REQUIRE(first.apply(&user, stretch, stretch.default_parameters(),
                        starbench::app::ComputeDevices::cpu()));
    cancel();
    gate.release(threads);
    REQUIRE(wait_until([&] { return result->has_value() && !first.busy(); }));
    CHECK(first.document().history().size() == 2);
}

TEST_CASE("mcp tools: overlapping saves to one new file never replace each other",
          "[app][mcp][save]") {
    Fixture fixture("overlapping_saves");
    const int a =
        fixture.open(fixture.write(starbench::app::test::linear_image(64, 48, 1, 1), "a.fits"));
    const int b =
        fixture.open(fixture.write(starbench::app::test::linear_image(64, 48, 1, 2), "b.fits"));
    const QString target = text_of(fixture.directory / "both.fits");
    std::vector<std::shared_ptr<std::optional<McpToolResult>>> results;
    // Both pass the check for an existing file before either has written it.
    for (const int id : {a, b}) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        fixture.tools.call(QStringLiteral("save_image"),
                           image_arguments(id, {{QStringLiteral("path"), target}}), fixture.client,
                           [result](McpToolResult value) { *result = value; });
        results.push_back(result);
    }
    REQUIRE(wait_until([&] { return results[0]->has_value() && results[1]->has_value(); }));
    const bool first_saved = !(*results[0])->error;
    CHECK(first_saved != !(*results[1])->error);
    const McpToolResult& refused = first_saved ? **results[1] : **results[0];
    CHECK(Fixture::text(refused).contains(QStringLiteral("exists")));
    CHECK(identical(starbench::load_image(fixture.directory / "both.fits"),
                    *fixture.session(first_saved ? a : b).image()));
}

TEST_CASE("mcp tools: two opens of one file give two images", "[app][mcp]") {
    Fixture fixture("open_twice");
    const QString path = fixture.write(starbench::app::test::linear_image(40, 30, 1), "twice.fits");
    std::vector<std::shared_ptr<std::optional<McpToolResult>>> results;
    for (int i = 0; i < 2; ++i) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        fixture.tools.call(QStringLiteral("open_image"), {{QStringLiteral("path"), path}},
                           fixture.client, [result](McpToolResult value) { *result = value; });
        results.push_back(result);
    }
    REQUIRE(wait_until([&] { return results[0]->has_value() && results[1]->has_value(); }));
    REQUIRE_FALSE((*results[0])->error);
    REQUIRE_FALSE((*results[1])->error);
    CHECK((*results[0])->structured.toObject().value(QStringLiteral("id")) !=
          (*results[1])->structured.toObject().value(QStringLiteral("id")));
    CHECK(fixture.window.image_windows().size() == 2);
}

TEST_CASE("mcp tools: a flat file named by a name that several have is refused",
          "[app][mcp][illumination]") {
    Fixture fixture("flat_twice");
    const Image flat = illumination_flat();
    fixture.write(flat, "master_flat.fits");
    std::filesystem::create_directories(fixture.directory / "masters");
    starbench::save_image(flat, fixture.directory / "masters" / "master_flat.fits");
    Image stack = illumination_flat();
    stack.metadata().keywords.clear();
    stack.metadata().keywords.push_back({"NCOMBINE", std::int64_t{40}, ""});
    stack.metadata().keywords.push_back(
        {"HISTORY", std::monostate{}, "Calibrated: bias/dark sub, flat division"});
    const int id = fixture.open(fixture.write(stack, "stack.fits"));
    CHECK(fixture
              .failure(QStringLiteral("inspect_illumination"),
                       image_arguments(
                           id, {{QStringLiteral("flat_file"), QStringLiteral("master_flat.fits")}}))
              .contains(QStringLiteral("names several")));
    const QJsonObject chosen = fixture.success(
        QStringLiteral("inspect_illumination"),
        image_arguments(id, {{QStringLiteral("flat_file"),
                              text_of(fixture.directory / "masters" / "master_flat.fits")}}));
    CHECK(chosen.value(QStringLiteral("flat_place")) == QStringLiteral("beside_folder"));
}

TEST_CASE("mcp tools: a frame tool whose every frame failed is an error",
          "[app][mcp][frame_batch]") {
    Fixture fixture("frames_failed");
    const QString colour =
        fixture.write(starbench::app::test::linear_image(40, 30, 3), "colour.fits");
    const McpToolResult result =
        fixture.call(QStringLiteral("debayer_frames"),
                     {{QStringLiteral("frames"), QJsonArray{colour}},
                      {QStringLiteral("folder"), text_of(fixture.directory / "out")}});
    INFO(Fixture::text(result).toStdString());
    CHECK(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("debayered")).toInt() == 0);
    CHECK(report.value(QStringLiteral("failed")).toInt() == 1);
}

TEST_CASE("mcp tools: a call without a way to stop it gives no cancellation", "[app][mcp]") {
    Fixture fixture("no_cancel");
    CHECK_FALSE(fixture.tools.call(QStringLiteral("list_images"), {}, fixture.client,
                                   [](const McpToolResult&) {}));
    const int id =
        fixture.open(fixture.write(starbench::app::test::linear_image(40, 30, 1), "n.fits"));
    auto saved = std::make_shared<std::optional<McpToolResult>>();
    CHECK_FALSE(fixture.tools.call(
        QStringLiteral("save_image"),
        image_arguments(id, {{QStringLiteral("path"), text_of(fixture.directory / "m.fits")}}),
        fixture.client, [saved](McpToolResult value) { *saved = value; }));
    REQUIRE(wait_until([&] { return saved->has_value(); }));
    CHECK_FALSE((*saved)->error);
    // A step that can stop gives one.
    auto stretched = std::make_shared<std::optional<McpToolResult>>();
    CHECK(fixture.tools.call(QStringLiteral("apply_process"),
                             apply_arguments(id, QStringLiteral("arcsinh_stretch")), fixture.client,
                             [stretched](McpToolResult value) { *stretched = value; }));
    REQUIRE(wait_until([&] { return stretched->has_value(); }));
}

TEST_CASE("mcp tools: save_image says what integer samples limited", "[app][mcp][range]") {
    Fixture fixture("saved_range");
    Image image(64, 48, 1);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    image.at(3, 4) = 45.6F;
    image.at(5, 6) = -0.5F;
    const int id = fixture.open(fixture.write(image, "range.fits"));
    const auto save = [&](const char* name, const char* samples, bool background = false) {
        QJsonObject arguments =
            image_arguments(id, {{QStringLiteral("path"), text_of(fixture.directory / name)},
                                 {QStringLiteral("sample_format"), QString::fromLatin1(samples)}});
        if (!background) {
            return fixture.success(QStringLiteral("save_image"), arguments);
        }
        arguments.insert(QStringLiteral("background"), true);
        fixture.success(QStringLiteral("save_image"), arguments);
        const McpToolResult ended = step_result(fixture, id, 60);
        REQUIRE_FALSE(ended.error);
        return ended.structured.toObject();
    };

    // Integers: the counts, the extremes, the file and one warning, in the foreground and in the
    // background alike.
    for (const bool background : {false, true}) {
        INFO("background " << background);
        const QJsonObject saved =
            save(background ? "background.tif" : "foreground.tif", "uint16", background);
        const QJsonObject range = saved.value(QStringLiteral("sample_range")).toObject();
        CHECK(range.value(QStringLiteral("kind")) == QStringLiteral("stored"));
        CHECK(range.value(QStringLiteral("file")) ==
              QString::fromLatin1(background ? "background.tif" : "foreground.tif"));
        CHECK(range.value(QStringLiteral("above")).toInteger() == 1);
        CHECK(range.value(QStringLiteral("highest")).toDouble() == static_cast<double>(45.6F));
        CHECK(range.value(QStringLiteral("below")).toInteger() == 1);
        CHECK(range.value(QStringLiteral("lowest")).toDouble() == -0.5);
        CHECK(range.value(QStringLiteral("infinite")).toInteger() == 0);
        CHECK(range.value(QStringLiteral("without_value")).toInteger() == 0);
        const QJsonArray warnings = range.value(QStringLiteral("warnings")).toArray();
        REQUIRE(warnings.size() == 1);
        CHECK(
            warnings[0].toString().contains(QStringLiteral("written with integer samples (u16)")));
    }
    // An export too; floating point says nothing.
    CHECK(save("shared.png", "uint8")
              .value(QStringLiteral("sample_range"))
              .toObject()
              .value(QStringLiteral("kind")) == QStringLiteral("stored"));
    CHECK_FALSE(save("kept.fits", "float32").contains(QStringLiteral("sample_range")));
}

namespace {

/// The synthetic frames of one night (bias, darks, flats and lights of L and R) in the test's
/// directory, and the arguments of preprocessing_arrangement for them.
QJsonObject night_arguments(const Fixture& fixture) {
    starbench::app::test::SyntheticNights nights;
    nights.nights = 1;
    nights.odd_lights = false;
    starbench::app::test::write_synthetic_nights(fixture.directory / "night", nights);
    return {{QStringLiteral("frames"), QJsonArray{text_of(fixture.directory / "night")}},
            {QStringLiteral("output_folder"), text_of(fixture.directory / "out")}};
}

/// The key of the scope of the first step of the kind whose title ends so.
QString step_key(const QJsonObject& plan, const QString& kind, const QString& title_end) {
    for (const QJsonValue& value : plan.value(QStringLiteral("steps")).toArray()) {
        const QJsonObject step = value.toObject();
        if (step.value(QStringLiteral("kind")).toString() == kind &&
            step.value(QStringLiteral("title")).toString().endsWith(title_end)) {
            for (const char* scope : {"group", "target", "stack"}) {
                if (step.contains(QLatin1String(scope))) {
                    return step.value(QLatin1String(scope)).toString();
                }
            }
        }
    }
    FAIL("no step " << kind.toStdString() << " ending in " << title_end.toStdString());
    return {};
}

} // namespace

TEST_CASE("mcp tools: the schemas of preprocessing", "[app][mcp][preprocessing]") {
    Fixture fixture("preprocessing_schemas");
    std::map<QString, QJsonObject> tools;
    for (const QJsonValue& value : fixture.tools.definitions()) {
        tools[value.toObject().value(QStringLiteral("name")).toString()] = value.toObject();
    }
    const auto properties = [&](const char* tool) {
        return tools.at(QString::fromLatin1(tool))
            .value(QStringLiteral("inputSchema"))
            .toObject()
            .value(QStringLiteral("properties"))
            .toObject();
    };
    CHECK(properties("preprocessing_arrangement").keys() ==
          QStringList{QStringLiteral("arrangement"), QStringLiteral("compare_content"),
                      QStringLiteral("existing"), QStringLiteral("file"), QStringLiteral("format"),
                      QStringLiteral("frames"), QStringLiteral("intermediate"),
                      QStringLiteral("left_out"), QStringLiteral("memory"),
                      QStringLiteral("output_folder"), QStringLiteral("preset"),
                      QStringLiteral("replace_file"), QStringLiteral("settings"),
                      QStringLiteral("switches"), QStringLiteral("taken_back")});
    // Every process of the engine, by its identifier.
    QJsonArray processes;
    for (const auto process : starbench::preprocessing::all_process_ids()) {
        processes.append(to_qstring(starbench::preprocessing::process_identifier(process)));
    }
    const QJsonObject setting = properties("preprocessing_arrangement")
                                    .value(QStringLiteral("settings"))
                                    .toObject()
                                    .value(QStringLiteral("items"))
                                    .toObject();
    CHECK(setting.value(QStringLiteral("properties"))
              .toObject()
              .value(QStringLiteral("process"))
              .toObject()
              .value(QStringLiteral("enum"))
              .toArray() == processes);
    CHECK(setting.value(QStringLiteral("required")).toArray().size() == 3);
    // The memory budget in the range of the arrangement file.
    const QJsonObject memory =
        properties("preprocessing_arrangement").value(QStringLiteral("memory")).toObject();
    CHECK(memory.value(QStringLiteral("minimum")).toInteger() == 64);
    CHECK(memory.value(QStringLiteral("maximum")).toInteger() == 1048576);
    CHECK(properties("preprocessing_check").keys() ==
          QStringList{QStringLiteral("arrangement"), QStringLiteral("left_out"),
                      QStringLiteral("resume"), QStringLiteral("taken_back")});
    const auto run = properties("preprocessing_run");
    CHECK(run.keys() == QStringList{QStringLiteral("arrangement"), QStringLiteral("background"),
                                    QStringLiteral("left_out"), QStringLiteral("resume"),
                                    QStringLiteral("taken_back")});
    CHECK(run.value(QStringLiteral("background")).toObject().value(QStringLiteral("default")) ==
          false);
    const QJsonObject run_hints = tools.at(QStringLiteral("preprocessing_run"))
                                      .value(QStringLiteral("annotations"))
                                      .toObject();
    CHECK_FALSE(run_hints.value(QStringLiteral("readOnlyHint")).toBool());
}

TEST_CASE("mcp tools: the tools that reach beyond this computer say so", "[app][mcp]") {
    Fixture fixture("open_world");
    QStringList open;
    for (const QJsonValue& value : fixture.tools.definitions()) {
        const QJsonObject tool = value.toObject();
        const QJsonValue hint = tool.value(QStringLiteral("annotations"))
                                    .toObject()
                                    .value(QStringLiteral("openWorldHint"));
        REQUIRE(hint.isBool());
        if (hint.toBool()) {
            open << tool.value(QStringLiteral("name")).toString();
        }
    }
    open.sort();
    // The star catalogue's online services, and external programs and scripts.
    CHECK(open == QStringList{QStringLiteral("apply_process"), QStringLiteral("match_fields"),
                              QStringLiteral("plate_solve"), QStringLiteral("preprocessing_run")});
}

TEST_CASE("mcp tools: an arrangement of preprocessing is made, checked and run",
          "[app][mcp][preprocessing]") {
    Fixture fixture("preprocessing_run");
    QJsonObject arguments = night_arguments(fixture);

    // Without the output folder the check finds the problem.
    QJsonObject without = arguments;
    without.remove(QStringLiteral("output_folder"));
    const QJsonObject unplaced =
        fixture.success(QStringLiteral("preprocessing_arrangement"), without);
    const QJsonObject unplaced_plan = unplaced.value(QStringLiteral("plan")).toObject();
    CHECK_FALSE(unplaced_plan.value(QStringLiteral("runnable")).toBool());
    QStringList problems;
    for (const QJsonValue& finding : unplaced_plan.value(QStringLiteral("findings")).toArray()) {
        if (finding.toObject().value(QStringLiteral("severity")) == QStringLiteral("problem")) {
            problems << finding.toObject().value(QStringLiteral("text")).toString();
        }
    }
    CHECK(problems == QStringList{QStringLiteral("Choose an output folder.")});
    CHECK(fixture
              .failure(
                  QStringLiteral("preprocessing_run"),
                  {{QStringLiteral("arrangement"), unplaced.value(QStringLiteral("arrangement"))}})
              .contains(QStringLiteral("Choose an output folder.")));
    CHECK_FALSE(std::filesystem::exists(fixture.directory / "out"));

    // With it: the plan and its keys; own settings of the stack of L, written to a file.
    const QJsonObject made =
        fixture.success(QStringLiteral("preprocessing_arrangement"), arguments);
    const QJsonObject plan = made.value(QStringLiteral("plan")).toObject();
    REQUIRE(plan.value(QStringLiteral("runnable")).toBool());
    CHECK(plan.value(QStringLiteral("steps")).toArray().size() == 15);
    const QString stack = step_key(plan, QStringLiteral("integration"), QStringLiteral(" L"));
    CHECK(stack == QStringLiteral("m31|L|60"));
    const QString file = text_of(fixture.directory / "arrangement.json");
    const QJsonObject changed = fixture.success(
        QStringLiteral("preprocessing_arrangement"),
        {{QStringLiteral("arrangement"), made.value(QStringLiteral("arrangement"))},
         {QStringLiteral("settings"),
          QJsonArray{QJsonObject{{QStringLiteral("process"), QStringLiteral("integration")},
                                 {QStringLiteral("parameter"), QStringLiteral("sigma_high")},
                                 {QStringLiteral("value"), 2.5},
                                 {QStringLiteral("scope"), QStringLiteral("stack:") + stack}}}},
         {QStringLiteral("switches"),
          QJsonArray{QJsonObject{{QStringLiteral("process"), QStringLiteral("frame_review")},
                                 {QStringLiteral("on"), false}}}},
         {QStringLiteral("file"), file}});
    const QJsonObject processes = changed.value(QStringLiteral("arrangement"))
                                      .toObject()
                                      .value(QStringLiteral("processes"))
                                      .toObject();
    CHECK(processes.value(QStringLiteral("integration"))
              .toObject()
              .value(QStringLiteral("own"))
              .toArray()
              .first()
              .toObject()
              .value(QStringLiteral("values"))
              .toObject()
              .value(QStringLiteral("sigma_high"))
              .toString() == QStringLiteral("2.5"));
    CHECK(changed.value(QStringLiteral("plan"))
              .toObject()
              .value(QStringLiteral("steps"))
              .toArray()
              .size() == 13);
    REQUIRE(QFileInfo::exists(file));
    CHECK(fixture.logged(QStringLiteral("wrote an arrangement of Preprocessing")));
    // Not over the file unless asked.
    CHECK(
        fixture
            .failure(QStringLiteral("preprocessing_arrangement"), {{QStringLiteral("file"), file}})
            .contains(QStringLiteral("replace_file")));
    // A memory budget outside the range of the arrangement file is refused.
    QJsonObject too_little = arguments;
    too_little.insert(QStringLiteral("memory"), 32);
    CHECK(fixture.failure(QStringLiteral("preprocessing_arrangement"), too_little)
              .contains(QStringLiteral("from 64 to 1048576")));

    // The check of the file.
    const McpToolResult checked = fixture.call(QStringLiteral("preprocessing_check"),
                                               {{QStringLiteral("arrangement"), file}});
    REQUIRE_FALSE(checked.error);
    CHECK(Fixture::summary(checked).startsWith(
        QStringLiteral("The arrangement can run: 13 step(s); 0 problem(s)")));
    CHECK(checked.structured.toObject().value(QStringLiteral("runnable")).toBool());

    // The run of the file: every step done, the stacks and the logs written.
    const McpToolResult ran =
        fixture.call(QStringLiteral("preprocessing_run"), {{QStringLiteral("arrangement"), file}});
    INFO(Fixture::text(ran).toStdString());
    REQUIRE_FALSE(ran.error);
    const QJsonObject report = ran.structured.toObject();
    CHECK_FALSE(report.value(QStringLiteral("cancelled")).toBool());
    CHECK_FALSE(report.value(QStringLiteral("log")).toArray().isEmpty());
    for (const QJsonValue& step : report.value(QStringLiteral("steps")).toArray()) {
        CHECK(step.toObject().value(QStringLiteral("state")).toString() == QStringLiteral("done"));
    }
    CHECK(Fixture::summary(ran).endsWith(QStringLiteral("13 of 13 step(s) done, 0 with failures "
                                                        "or failed.")));
    for (const char* name : {"stacks/M_31_L.fits", "stacks/M_31_R.fits", "logs/report.json"}) {
        CAPTURE(name);
        CHECK(std::filesystem::is_regular_file(fixture.directory / "out" / name));
    }
    CHECK(fixture.logged(QStringLiteral("runs Preprocessing of 20 frame(s)")));

    // Again: the results exist and keep it from starting.
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_run"), {{QStringLiteral("arrangement"), file}})
              .contains(QStringLiteral("exists already")));
}

TEST_CASE("mcp tools: preprocessing solves the stacks and resumes a run",
          "[app][mcp][preprocessing]") {
    Fixture fixture("preprocessing_resume");
    // Lights of L that say where they point, and a local catalogue of their stars; no online
    // queries.
    starbench::test::SyntheticNights nights;
    nights.nights = 1;
    nights.odd_lights = false;
    nights.filters = {"L"};
    nights.pointing = true;
    starbench::test::write_synthetic_nights(fixture.directory / "night", nights);
    starbench::test::build_nights_catalogue(fixture.directory / "catalogue");
    starbench::app::CatalogueChoice offline;
    offline.online = starbench::app::OnlineCatalogueAccess::never;
    offline.local_folder = text_of(fixture.directory / "catalogue");
    starbench::app::store_catalogue_choice(fixture.settings.store, offline);

    const QString out = text_of(fixture.directory / "out");
    const QJsonObject made = fixture.success(
        QStringLiteral("preprocessing_arrangement"),
        {{QStringLiteral("frames"), QJsonArray{text_of(fixture.directory / "night")}},
         {QStringLiteral("output_folder"), out},
         {QStringLiteral("switches"),
          QJsonArray{QJsonObject{{QStringLiteral("process"), QStringLiteral("plate_solve")},
                                 {QStringLiteral("on"), true}}}},
         {QStringLiteral("existing"), QStringLiteral("skip")}});
    const auto steps_of = [](const QJsonObject& report, const char* kind) {
        QJsonArray steps;
        for (const QJsonValue& step : report.value(QStringLiteral("steps")).toArray()) {
            if (step.toObject().value(QStringLiteral("kind")).toString() == QLatin1String(kind)) {
                steps.append(step);
            }
        }
        return steps;
    };
    const auto all_done = [](const QJsonObject& report) {
        for (const QJsonValue& step : report.value(QStringLiteral("steps")).toArray()) {
            CAPTURE(step.toObject().value(QStringLiteral("title")).toString().toStdString());
            CHECK(step.toObject().value(QStringLiteral("state")).toString() ==
                  QStringLiteral("done"));
        }
    };

    // The run solves the stack against the local catalogue and keeps the record of the run.
    const QJsonObject report = fixture.success(
        QStringLiteral("preprocessing_run"),
        {{QStringLiteral("arrangement"), made.value(QStringLiteral("arrangement"))}});
    CHECK(report.value(QStringLiteral("runnable")).toBool());
    CHECK_FALSE(report.value(QStringLiteral("cancelled")).toBool());
    CHECK(report.value(QStringLiteral("catalogue_note")).toString().isEmpty());
    all_done(report);
    const QJsonArray solved = steps_of(report, "plate_solve");
    REQUIRE(solved.size() == 1);
    CHECK(solved[0]
              .toObject()
              .value(QStringLiteral("summary"))
              .toString()
              .startsWith(QStringLiteral("Solved M_31_L.fits")));
    CHECK(std::filesystem::is_regular_file(fixture.directory / "out" / "logs" / "journal.json"));

    // The check of the run resumed: every step is taken from it.
    const QJsonObject checked =
        fixture.success(QStringLiteral("preprocessing_check"), {{QStringLiteral("resume"), out}});
    CHECK(checked.value(QStringLiteral("runnable")).toBool());
    bool taken_note = false;
    for (const QJsonValue& finding : checked.value(QStringLiteral("findings")).toArray()) {
        taken_note = taken_note || finding.toObject()
                                       .value(QStringLiteral("text"))
                                       .toString()
                                       .contains(QStringLiteral("taken from an earlier run"));
    }
    CHECK(taken_note);

    // Resumed as it is: every step is taken.
    const QJsonObject taken =
        fixture.success(QStringLiteral("preprocessing_run"), {{QStringLiteral("resume"), out}});
    for (const QJsonValue& step : taken.value(QStringLiteral("steps")).toArray()) {
        CHECK_FALSE(step.toObject().value(QStringLiteral("earlier")).toString().isEmpty());
    }

    // The stack gone: resuming makes it and its solution again and takes the masters.
    std::filesystem::remove(fixture.directory / "out" / "stacks" / "M_31_L.fits");
    const QJsonObject resumed =
        fixture.success(QStringLiteral("preprocessing_run"), {{QStringLiteral("resume"), out}});
    all_done(resumed);
    for (const char* kind : {"integration", "plate_solve"}) {
        CAPTURE(kind);
        CHECK(steps_of(resumed, kind)[0]
                  .toObject()
                  .value(QStringLiteral("earlier"))
                  .toString()
                  .isEmpty());
    }
    for (const QJsonValue& master : steps_of(resumed, "master")) {
        CHECK_FALSE(master.toObject().value(QStringLiteral("earlier")).toString().isEmpty());
    }
    CHECK(std::filesystem::is_regular_file(fixture.directory / "out" / "stacks" / "M_31_L.fits"));
    // The report says the time of the run and that no stack waits: assistants do not stop for
    // the review before integrating.
    CHECK(resumed.value(QStringLiteral("seconds")).toDouble() > 0.0);
    CHECK(resumed.value(QStringLiteral("waiting")).toArray().isEmpty());

    // A light left out by hand as the run is resumed: the stack is integrated without it, the
    // masters are taken; taken back, with it again.
    const QString light = text_of(fixture.directory / "night" / "lights" / "M31_L_0_0.fits");
    REQUIRE(QFileInfo::exists(light));
    const auto integrated = [&](const QJsonObject& run) {
        return steps_of(run, "integration")[0]
            .toObject()
            .value(QStringLiteral("frames_done"))
            .toInt();
    };
    const QJsonObject without = fixture.success(
        QStringLiteral("preprocessing_run"),
        {{QStringLiteral("resume"), out}, {QStringLiteral("left_out"), QJsonArray{light}}});
    all_done(without);
    CHECK(integrated(without) == integrated(resumed) - 1);
    for (const QJsonValue& master : steps_of(without, "master")) {
        CHECK_FALSE(master.toObject().value(QStringLiteral("earlier")).toString().isEmpty());
    }
    CHECK(starbench::test::read_file(fixture.directory / "out" / "logs" / "arrangement.json")
              .find("\"left_out\"") != std::string::npos);
    const QJsonObject back = fixture.success(
        QStringLiteral("preprocessing_run"),
        {{QStringLiteral("resume"), out}, {QStringLiteral("taken_back"), QJsonArray{light}}});
    CHECK(integrated(back) == integrated(resumed));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_check"),
                       {{QStringLiteral("resume"), out},
                        {QStringLiteral("left_out"),
                         QJsonArray{text_of(fixture.directory / "nowhere.fits")}}})
              .contains(QStringLiteral("is no frame of the arrangement")));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_check"),
                       {{QStringLiteral("resume"), out}, {QStringLiteral("left_out"), light}})
              .contains(QStringLiteral("must be a list of absolute paths")));

    // Arrangement or resume, one of them; a folder without a run.
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_run"),
                       {{QStringLiteral("resume"), out},
                        {QStringLiteral("arrangement"), made.value(QStringLiteral("arrangement"))}})
              .contains(QStringLiteral("give arrangement or resume")));
    CHECK(fixture.failure(QStringLiteral("preprocessing_run"), {})
              .contains(QStringLiteral("give arrangement or resume")));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_check"),
                       {{QStringLiteral("resume"), QStringLiteral("out")}})
              .contains(QStringLiteral("absolute path")));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_check"),
                       {{QStringLiteral("resume"), text_of(fixture.directory / "night")}})
              .contains(QStringLiteral("holds no record or arrangement of a run")));

    // Compare frames by content, kept in the arrangement and named by the check.
    const QJsonObject by_content =
        fixture.success(QStringLiteral("preprocessing_arrangement"),
                        {{QStringLiteral("arrangement"), made.value(QStringLiteral("arrangement"))},
                         {QStringLiteral("compare_content"), true}});
    CHECK(by_content.value(QStringLiteral("arrangement"))
              .toObject()
              .value(QStringLiteral("run"))
              .toObject()
              .value(QStringLiteral("compare_content"))
              .toBool());
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_arrangement"),
                       {{QStringLiteral("compare_content"), QStringLiteral("yes")}})
              .contains(QStringLiteral("compare_content must be true or false")));

    // While another run writes into the folder: the check has the problem, and the run is
    // refused with it.
    starbench::preprocessing::detail::FolderLock lock;
    REQUIRE(lock.take(fixture.directory / "out"));
    const QJsonObject held =
        fixture.success(QStringLiteral("preprocessing_check"), {{QStringLiteral("resume"), out}});
    CHECK_FALSE(held.value(QStringLiteral("runnable")).toBool());
    CHECK(fixture.failure(QStringLiteral("preprocessing_run"), {{QStringLiteral("resume"), out}})
              .contains(QStringLiteral("Another run of preprocessing writes into")));
}

TEST_CASE("mcp tools: preprocessing refuses what does not fit", "[app][mcp][preprocessing]") {
    Fixture fixture("preprocessing_refusals");
    const QJsonObject arguments = night_arguments(fixture);
    const auto refused = [&](const QJsonObject& more, const char* part) {
        QJsonObject call = arguments;
        for (auto entry = more.begin(); entry != more.end(); ++entry) {
            call.insert(entry.key(), entry.value());
        }
        CAPTURE(part);
        CHECK(fixture.failure(QStringLiteral("preprocessing_arrangement"), call)
                  .contains(QString::fromUtf8(part)));
    };
    const auto setting = [](const char* process, const char* parameter, const QJsonValue& value,
                            const char* scope = nullptr) {
        QJsonObject object{{QStringLiteral("process"), QString::fromLatin1(process)},
                           {QStringLiteral("parameter"), QString::fromLatin1(parameter)},
                           {QStringLiteral("value"), value}};
        if (scope != nullptr) {
            object.insert(QStringLiteral("scope"), QString::fromLatin1(scope));
        }
        return QJsonObject{{QStringLiteral("settings"), QJsonArray{object}}};
    };
    refused(setting("stretch", "amount", 1), "process must be one of masters");
    refused(setting("integration", "sigma_high", QStringLiteral("fast")), "integration: ");
    refused(setting("integration", "no_such_parameter", 1), "no_such_parameter");
    refused(setting("masters", "sigma_low", 3, "stack:m31"), "the scope \"stack:m31\" is none");
    refused({{QStringLiteral("preset"), QStringLiteral("slow")}}, "preset must be");
    refused({{QStringLiteral("output_folder"), QStringLiteral("out")}}, "absolute path");
    refused({{QStringLiteral("frames"), QJsonArray{text_of(fixture.directory / "nowhere")}}},
            "nowhere");
    refused({{QStringLiteral("memory"), 0}}, "memory must be");
    refused({{QStringLiteral("colour"), true}}, "unknown argument \"colour\"");

    CHECK(fixture.failure(QStringLiteral("preprocessing_check"), {})
              .contains(QStringLiteral("arrangement")));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_check"),
                       {{QStringLiteral("arrangement"), text_of(fixture.directory / "no.json")}})
              .contains(QStringLiteral("no.json")));
    CHECK(fixture
              .failure(QStringLiteral("preprocessing_run"),
                       {{QStringLiteral("arrangement"),
                         QJsonObject{
                             {QStringLiteral("format"), QStringLiteral("starbench-preprocessing")},
                             {QStringLiteral("version"), 1}}}})
              .contains(QStringLiteral("version 1")));
}

TEST_CASE("mcp tools: preprocessing reports a failed final record", "[app][mcp][preprocessing]") {
    namespace pre = starbench::preprocessing;
    Fixture fixture("preprocessing_final_record");
    const auto made =
        fixture.success(QStringLiteral("preprocessing_arrangement"), night_arguments(fixture));
    const auto count = made.value(QStringLiteral("plan"))
                           .toObject()
                           .value(QStringLiteral("steps"))
                           .toArray()
                           .size();
    REQUIRE(count > 0);
    const auto snapshot = pre::journal_path(fixture.directory / "out");
    pre::detail::run_seam = [&](pre::detail::RunPoint point, std::size_t step) {
        if (point == pre::detail::RunPoint::recorded && step + 1 == std::size_t(count)) {
            std::filesystem::remove(snapshot);
            std::filesystem::create_directory(snapshot);
        }
    };
    struct Clear {
        ~Clear() { pre::detail::run_seam = nullptr; }
    } clear;
    const auto ran =
        fixture.call(QStringLiteral("preprocessing_run"),
                     {{QStringLiteral("arrangement"), made.value(QStringLiteral("arrangement"))}});
    REQUIRE_FALSE(
        ran.structured.toObject().value(QStringLiteral("record_error")).toString().isEmpty());
    CHECK(ran.error);
    CHECK(Fixture::summary(ran).contains(QStringLiteral("could not be saved")));
}
