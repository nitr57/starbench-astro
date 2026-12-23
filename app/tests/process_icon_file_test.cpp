// SPDX-License-Identifier: GPL-3.0-or-later

// The file format of process icons (process_icon_file.h): round trips of every process with
// parameters that differ from the defaults, every way a file can be refused or an icon left out,
// the description in words, and mutated files that must never crash, hang or run a process.

#include "app_test_support.h"
#include "file_io.h"
#include "image_session.h"
#include "process_icon_file.h"

#include <starbench/process.h>
#include <starbench/version.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <string>
#include <variant>

using starbench::ParameterSet;
using starbench::Process;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIconReading;
using starbench::app::read_process_icons;
using starbench::app::to_qstring;
using starbench::app::write_process_icons;

namespace {

/// A process for the tests, with one parameter of each kind, that counts how often it computes.
class ProbeProcess final : public Process {
  public:
    ProbeProcess() : Process(declaration_of_probe()) {}

    mutable std::atomic<int> computed{0};

  protected:
    starbench::Image compute(const starbench::Image& input, const ParameterSet& /*parameters*/,
                             const starbench::ExecutionContext& /*context*/) const override {
        ++computed;
        return input;
    }

  private:
    static starbench::ProcessDeclaration declaration_of_probe() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "probe";
        declaration.label = "Probe";
        declaration.summary = "Counts how often it runs.";
        declaration.description = "A process of the tests.";
        starbench::IntegerParameter count;
        count.default_value = 3;
        count.maximum = 10;
        count.unit = "px";
        starbench::RealParameter amount;
        amount.default_value = 0.5;
        starbench::ChoiceParameter mode;
        mode.options = {{"plain", "Plain", "Plain."}, {"fancy", "Fancy", "Fancy."}};
        mode.default_value = "plain";
        const auto parameter = [](std::string identifier, std::string label,
                                  starbench::ParameterKind kind) {
            starbench::ParameterDeclaration declared;
            declared.identifier = std::move(identifier);
            declared.label = std::move(label);
            declared.help = "A parameter of the tests.";
            declared.kind = std::move(kind);
            return declared;
        };
        declaration.parameters = {parameter("flag", "Flag", starbench::BooleanParameter{}),
                                  parameter("count", "Count", count),
                                  parameter("amount", "Amount", amount),
                                  parameter("mode", "Mode", mode)};
        return declaration;
    }
};

const ProbeProcess& probe() {
    static const ProbeProcess process;
    return process;
}

/// Finds the processes of the engine and the probe.
const Process* resolve(std::string_view identifier) {
    if (identifier == "probe") {
        return &probe();
    }
    return starbench::find_process(identifier);
}

/// A set in which every parameter differs from its default, with values that
/// need many digits.
ParameterSet changed_parameters(const Process& process) {
    ParameterSet parameters = process.default_parameters();
    for (const auto& parameter : process.declaration().parameters) {
        if (const auto* boolean = std::get_if<starbench::BooleanParameter>(&parameter.kind)) {
            parameters.set(parameter.identifier, !boolean->default_value);
        } else if (const auto* integer =
                       std::get_if<starbench::IntegerParameter>(&parameter.kind)) {
            parameters.set(parameter.identifier, integer->default_value == integer->maximum
                                                     ? integer->minimum
                                                     : integer->maximum);
        } else if (const auto* real = std::get_if<starbench::RealParameter>(&parameter.kind)) {
            double value = real->minimum + (real->maximum - real->minimum) / 3.0;
            if (value == real->default_value) {
                value = std::nextafter(value, real->maximum);
            }
            parameters.set(parameter.identifier, value);
        } else if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
            for (const auto& option : starbench::choice_options(*choice)) {
                if (option.identifier != choice->default_value) {
                    parameters.set(parameter.identifier, option.identifier);
                    break;
                }
            }
        } else if (const auto* points =
                       std::get_if<starbench::PointListParameter>(&parameter.kind)) {
            REQUIRE_FALSE(points->examples.empty());
            parameters.set(parameter.identifier, points->examples.front());
        } else if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
                   text != nullptr && !text->settled) {
            // A settled text (the kept curves of Dual-Band Separation) is never kept in an icon.
            REQUIRE_FALSE(text->examples.empty());
            parameters.set(parameter.identifier, text->examples.front());
        }
    }
    return parameters;
}

QJsonObject root_of(const QByteArray& text) { return QJsonDocument::fromJson(text).object(); }

QByteArray text_of(const QJsonObject& root) { return QJsonDocument(root).toJson(); }

/// A file with one icon of the probe, changed by edit.
QByteArray probe_file(const std::function<void(QJsonObject&)>& edit) {
    ProcessIcon icon = ProcessIcon::with_defaults(probe());
    icon.name = QStringLiteral("Probe icon");
    icon.position = QPoint(10, 20);
    const ProcessIcon good = ProcessIcon::with_defaults(*starbench::find_process("crop"));
    const std::vector<ProcessIcon> icons{icon, good};
    QJsonObject root = root_of(write_process_icons(icons));
    QJsonArray array = root.value(QStringLiteral("icons")).toArray();
    QJsonObject first = array.at(0).toObject();
    edit(first);
    array.replace(0, first);
    root.insert(QStringLiteral("icons"), array);
    return text_of(root);
}

/// Reads a file of probe_file: the second icon is always read, the first as the test says.
ProcessIconReading read_probe(const std::function<void(QJsonObject&)>& edit) {
    const ProcessIconReading reading = read_process_icons(probe_file(edit), resolve);
    INFO("problems: " << reading.problems.join(QStringLiteral(" | ")).toStdString());
    REQUIRE(reading.error.isEmpty());
    REQUIRE_FALSE(reading.icons.empty());
    CHECK(reading.icons.back().process->declaration().identifier == "crop");
    return reading;
}

} // namespace

TEST_CASE("process icons: every process round-trips with changed parameters",
          "[app][process_icons]") {
    std::vector<ProcessIcon> icons;
    int x = 0;
    for (const Process* process : starbench::all_processes()) {
        icons.push_back(ProcessIcon{
            process, changed_parameters(*process),
            QStringLiteral("Icon of ") + to_qstring(process->declaration().label), QPoint(x, -x)});
        x += 37;
    }
    icons.push_back(ProcessIcon{&probe(), changed_parameters(probe()),
                                QStringLiteral("Ünïcode \"quoted\" name ★"), QPoint(-5, 99999)});
    const QByteArray text = write_process_icons(icons);
    const ProcessIconReading reading = read_process_icons(text, resolve);
    INFO(reading.problems.join(QStringLiteral(" | ")).toStdString());
    REQUIRE(reading.error.isEmpty());
    CHECK(reading.problems.isEmpty());
    CHECK(reading.program_version == to_qstring(starbench::version()));
    REQUIRE(reading.icons.size() == icons.size());
    for (std::size_t i = 0; i < icons.size(); ++i) {
        INFO("icon " << i);
        CHECK(reading.icons[i].process == icons[i].process);
        CHECK(reading.icons[i].parameters == icons[i].parameters);
        CHECK(reading.icons[i].name == icons[i].name);
        CHECK(reading.icons[i].position == icons[i].position);
        // Every parameter differs from its default, and the description says so in words; but
        // a choice listed where the program runs with one option (the sensor curves of a
        // program with no curve imported) has no other value, and a settled text is never kept.
        const auto& parameters = icons[i].process->declaration().parameters;
        const auto single = std::count_if(
            parameters.begin(), parameters.end(), [](const starbench::ParameterDeclaration& each) {
                const auto* choice = std::get_if<starbench::ChoiceParameter>(&each.kind);
                const auto* settled = std::get_if<starbench::TextParameter>(&each.kind);
                return (choice != nullptr && starbench::choice_options(*choice).size() < 2) ||
                       (settled != nullptr && settled->settled);
            });
        CHECK(starbench::app::parameter_differences(icons[i].parameters).size() ==
              static_cast<qsizetype>(parameters.size()) - single);
    }

    // The text names every parameter by identifier with its text form, and the format.
    const QJsonObject root = root_of(text);
    CHECK(root.value(QStringLiteral("format")).toString() ==
          QStringLiteral("starbench-process-icons"));
    CHECK(root.value(QStringLiteral("format_version")).toString() == QStringLiteral("1.6"));
    const QJsonObject probe_icon = root.value(QStringLiteral("icons")).toArray().last().toObject();
    CHECK(probe_icon.value(QStringLiteral("process")).toString() == QStringLiteral("probe"));
    const QJsonObject values = probe_icon.value(QStringLiteral("parameters")).toObject();
    CHECK(values.size() == 4);
    CHECK(values.value(QStringLiteral("flag")).toString() == QStringLiteral("true"));
    CHECK(values.value(QStringLiteral("mode")).toString() == QStringLiteral("fancy"));
    CHECK(values.value(QStringLiteral("count")).toString() == QStringLiteral("10"));

    // The icon is a process step of the engine with the same parameters.
    const starbench::ProcessStep step = reading.icons.front().step();
    CHECK(step.process == icons.front().process->declaration().identifier);
    CHECK(step.parameter_set(*icons.front().process) == icons.front().parameters);
}

TEST_CASE("process icons: the window's choices that are no parameters are kept",
          "[app][process_icons]") {
    using starbench::SelectionCombination;
    using starbench::app::RemovedPart;
    ProcessIcon stars =
        ProcessIcon::with_defaults(*starbench::find_process("starnet_star_removal"));
    ProcessIcon select = ProcessIcon::with_defaults(*starbench::find_process("star_selection"));
    const ProcessIcon plain = ProcessIcon::with_defaults(probe());
    stars.removed = RemovedPart::screened;
    select.combination = SelectionCombination::subtract;
    const std::vector<ProcessIcon> icons{stars, select, plain};
    const QByteArray text = starbench::app::write_process_icons(icons);

    // Written where they differ from a new window's, and read back.
    const QJsonArray written = root_of(text).value(QStringLiteral("icons")).toArray();
    CHECK(written.at(0).toObject().value(QStringLiteral("removed_part")).toString() ==
          QStringLiteral("layer_screened"));
    CHECK(written.at(1).toObject().value(QStringLiteral("selection")).toString() ==
          QStringLiteral("subtract"));
    CHECK_FALSE(written.at(2).toObject().contains(QStringLiteral("removed_part")));
    CHECK_FALSE(written.at(2).toObject().contains(QStringLiteral("selection")));
    const ProcessIconReading reading = read_process_icons(text, resolve);
    REQUIRE(reading.icons.size() == 3);
    CHECK(reading.problems.isEmpty());
    CHECK(reading.icons[0].removed == RemovedPart::screened);
    CHECK(reading.icons[1].combination == SelectionCombination::subtract);
    CHECK(reading.icons[2].removed == RemovedPart::discarded);
    CHECK(reading.icons[2].combination == SelectionCombination::replace);
    // The words of the icon say them.
    CHECK(starbench::app::process_icon_description(stars).contains(
        QStringLiteral("The part taken out: as a layer above, screened")));
    CHECK(starbench::app::process_icon_summary(select).contains(
        QStringLiteral("The new selection: subtracted from the selection")));

    // A word this version does not know is reported; the icon is read with a new window's
    // choice.
    QByteArray unknown = text;
    unknown.replace("layer_screened", "sideways");
    const ProcessIconReading odd = read_process_icons(unknown, resolve);
    REQUIRE(odd.icons.size() == 3);
    CHECK(odd.icons[0].removed == RemovedPart::discarded);
    REQUIRE(odd.problems.size() == 1);
    CHECK(odd.problems.front().contains(QStringLiteral("\"sideways\"")));
}

TEST_CASE("process icons: describing an icon in words", "[app][process_icons]") {
    ProcessIcon icon = ProcessIcon::with_defaults(probe());
    CHECK(starbench::app::parameter_differences(icon.parameters).isEmpty());
    CHECK(starbench::app::process_icon_description(icon).contains(
        QStringLiteral("every setting at its default")));
    icon.parameters.set("flag", true);
    icon.parameters.set("count", std::int64_t{7});
    icon.parameters.set("amount", 0.25);
    icon.parameters.set("mode", std::string("fancy"));
    const QStringList lines = starbench::app::parameter_differences(icon.parameters);
    CHECK(lines == QStringList{QStringLiteral("Flag: on instead of off"),
                               QStringLiteral("Count: 7 px instead of 3 px"),
                               QStringLiteral("Amount: 0.25 instead of 0.5"),
                               QStringLiteral("Mode: Fancy instead of Plain")});
    const QString summary = starbench::app::process_icon_summary(icon);
    CHECK(summary == QStringLiteral("Probe: Probe with Flag: on instead of off; Count: 7 px "
                                    "instead of 3 px; Amount: 0.25 instead of 0.5; Mode: Fancy "
                                    "instead of Plain."));

    // A combination the process refuses is named.
    ProcessIcon midtone = ProcessIcon::with_defaults(*starbench::find_process("midtone_stretch"));
    midtone.parameters.set("black_point", 0.5);
    midtone.parameters.set("white_point", 0.4);
    CHECK(starbench::app::process_icon_description(midtone).contains(
        QStringLiteral("cannot be applied")));
}

TEST_CASE("process icons: curves and expressions in words, kept exactly", "[app][process_icons]") {
    // Point lists: the number of points with the points, shortened to a line.
    ProcessIcon curves = ProcessIcon::with_defaults(*starbench::find_process("curves"));
    curves.parameters.set("points", starbench::PointList{{0.0, 0.0}, {0.25, 0.18}, {1.0, 1.0}});
    CHECK(starbench::app::parameter_differences(curves.parameters) ==
          QStringList{QStringLiteral("RGB, every channel alike: 3 points (0,0; 0.25,0.18; 1,1) "
                                     "instead of 2 points (0,0; 1,1)")});
    const starbench::PointList many{{0.0, 0.0},  {0.123456789, 0.2345678912}, {0.3, 0.35},
                                    {0.5, 0.55}, {0.87654321, 0.9},           {1.0, 1.0}};
    curves.parameters.set("points", many);
    const QString line = starbench::app::parameter_differences(curves.parameters).front();
    CHECK(line.startsWith(
        QStringLiteral("RGB, every channel alike: 6 points (0,0; 0.123456789,0.2345678912;")));
    CHECK(line.contains(QChar(0x2026)));
    CHECK(line.endsWith(QStringLiteral(" instead of 2 points (0,0; 1,1)")));

    // Texts: in quotation marks on one line, shortened.
    ProcessIcon pixel_math = ProcessIcon::with_defaults(*starbench::find_process("pixel_math"));
    pixel_math.parameters.set("expression", std::string("clamp(v,\n 0, 1)"));
    CHECK(starbench::app::parameter_differences(pixel_math.parameters) ==
          QStringList{QStringLiteral("Expression: “clamp(v, 0, 1)” instead of “v”")});
    const std::string expression = "if(v < 0.5,\r\n   mix(v, sqrt(v), 0.25),\r\n   v) * "
                                   "1.0123456789 - 0.000123456789\t";
    pixel_math.parameters.set("expression", expression);
    const QString text = starbench::app::parameter_differences(pixel_math.parameters).front();
    CHECK(text.startsWith(QStringLiteral("Expression: “if(v < 0.5, mix(v, sqrt(v), 0.25),")));
    CHECK(text.contains(QStringLiteral("…” instead of")));
    CHECK(starbench::app::process_icon_summary(pixel_math).size() < 160);

    // Both are kept exactly through a file: line breaks, carriage returns, tabs and every digit.
    curves.name = QStringLiteral("Curve");
    pixel_math.name = QStringLiteral("Expression");
    const ProcessIconReading reading =
        read_process_icons(write_process_icons(std::vector{curves, pixel_math}), resolve);
    REQUIRE(reading.error.isEmpty());
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    CHECK(reading.icons[0].parameters.points("points") == many);
    CHECK(reading.icons[1].parameters.text("expression") == expression);
}

TEST_CASE("process icons: every text a process takes fits into an icon", "[app][process_icons]") {
    for (const Process* process : starbench::all_processes()) {
        for (const starbench::ParameterDeclaration& parameter : process->declaration().parameters) {
            // A settled text (the kept curves of Dual-Band Separation) is never kept in an icon.
            if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
                text != nullptr && !text->settled) {
                CAPTURE(process->declaration().identifier, parameter.identifier);
                CHECK(text->maximum_length <=
                      static_cast<std::size_t>(starbench::app::process_icon_max_value_length));
            }
        }
    }
}

TEST_CASE("process icons: names are cleaned and limited", "[app][process_icons]") {
    using starbench::app::clean_icon_name;
    CHECK(clean_icon_name(QStringLiteral("  a\nb\tc\u2028d  ")) == QStringLiteral("a b c d"));
    CHECK(clean_icon_name(QString(500, QLatin1Char('x'))).size() ==
          starbench::app::process_icon_max_name_length);
    // A character outside the basic plane is not cut in half.
    QString stars;
    for (int i = 0; i < 150; ++i) {
        stars += QString::fromUtf8("\xF0\x9F\x8C\x9F");
    }
    const QString cleaned = clean_icon_name(stars);
    CHECK(cleaned.size() <= starbench::app::process_icon_max_name_length);
    CHECK_FALSE(cleaned.back().isHighSurrogate());
}

TEST_CASE("process icons: files that are refused as a whole", "[app][process_icons]") {
    const auto refused = [](const QByteArray& text, const QString& words) {
        const ProcessIconReading reading = read_process_icons(text, resolve);
        INFO("error: " << reading.error.toStdString());
        CHECK(reading.icons.empty());
        CHECK(reading.error.contains(words));
    };
    const QByteArray good = probe_file([](QJsonObject&) {});
    refused(QByteArray(starbench::app::process_icon_max_file_bytes + 1, ' '),
            QStringLiteral("larger than 4 MiB"));
    refused(QByteArray(), QStringLiteral("not JSON"));
    refused(QByteArrayLiteral("[1, 2, 3]"), QStringLiteral("not JSON"));
    refused(QByteArrayLiteral("{\"format\": \"starbench-process-icons\""),
            QStringLiteral("not JSON"));
    refused(QByteArrayLiteral("{\"format\": \"something-else\", \"format_version\": \"1.0\", "
                              "\"icons\": []}"),
            QStringLiteral("format is not named"));
    QJsonObject root = root_of(good);
    root.remove(QStringLiteral("format_version"));
    refused(text_of(root), QStringLiteral("format version"));
    for (const QJsonValue& version :
         {QJsonValue(1.0), QJsonValue(QStringLiteral("1")), QJsonValue(QStringLiteral("1.x")),
          QJsonValue(QStringLiteral(" 1.0")), QJsonValue(QStringLiteral("1.0.0"))}) {
        root = root_of(good);
        root.insert(QStringLiteral("format_version"), version);
        refused(text_of(root), QStringLiteral("format version"));
    }
    for (const QString& version : {QStringLiteral("2.0"), QStringLiteral("0.9")}) {
        root = root_of(good);
        root.insert(QStringLiteral("format_version"), version);
        refused(text_of(root), QStringLiteral("cannot read"));
    }
    root = root_of(good);
    root.insert(QStringLiteral("icons"), QJsonObject{});
    refused(text_of(root), QStringLiteral("no list of icons"));
    root = root_of(good);
    root.remove(QStringLiteral("icons"));
    refused(text_of(root), QStringLiteral("no list of icons"));
    root = root_of(good);
    QJsonArray many;
    for (std::size_t i = 0; i <= starbench::app::process_icon_max_icons; ++i) {
        many.append(QJsonObject{{QStringLiteral("process"), QStringLiteral("crop")}});
    }
    root.insert(QStringLiteral("icons"), many);
    refused(text_of(root), QStringLiteral("at most 1000"));
    // Deeply nested arrays are refused by the JSON reader, without a crash.
    refused(QByteArray(100000, '[') + QByteArray(100000, ']'), QStringLiteral("not JSON"));
}

TEST_CASE("process icons: an icon of the first SCNR version keeps its meaning",
          "[app][process_icons]") {
    // The first version, then shown as Green Cast Removal, had Amount, Reference and Keep
    // luminance (off, shift or scale); its icons name no colour and no Preserve lightness.
    const Process& scnr = *starbench::find_process("green_cast_removal");
    for (const char* keep : {"off", "shift", "scale"}) {
        CAPTURE(keep);
        const ProcessIconReading reading = read_probe([&](QJsonObject& icon) {
            icon.insert(QStringLiteral("process"), QStringLiteral("green_cast_removal"));
            icon.insert(QStringLiteral("parameters"),
                        QJsonObject{{QStringLiteral("amount"), QStringLiteral("0.6")},
                                    {QStringLiteral("reference"), QStringLiteral("maximum")},
                                    {QStringLiteral("keep_luminance"), QString::fromLatin1(keep)}});
        });
        CHECK(reading.problems.isEmpty());
        REQUIRE(reading.icons.size() == 2);
        CHECK(reading.icons.front().process == &scnr);
        ParameterSet expected = scnr.default_parameters();
        expected.set("amount", 0.6);
        expected.set("reference", std::string("maximum"));
        expected.set("preserve_lightness", std::string(keep) != "off");
        expected.set("keep_luminance",
                     std::string(std::string(keep) == "off" ? "lightness" : keep));
        CHECK(expected.choice("colour") == "green");
        CHECK(reading.icons.front().parameters == expected);
    }
}

TEST_CASE("process icons: stretches from before the single channels' own stretches keep their "
          "meaning",
          "[app][process_icons]") {
    // Icons of Histogram Stretch, with Each channel by itself, and of the hyperbolic stretch,
    // written before red, green and blue had stretches of their own: those take their defaults,
    // which leave every channel as the icon's settings left it.
    const Process& midtone = *starbench::find_process("midtone_stretch");
    ProcessIconReading reading = read_probe([&](QJsonObject& icon) {
        icon.insert(QStringLiteral("process"), QStringLiteral("midtone_stretch"));
        icon.insert(QStringLiteral("parameters"),
                    QJsonObject{{QStringLiteral("black_point"), QStringLiteral("0.01")},
                                {QStringLiteral("midtone"), QStringLiteral("0.2")},
                                {QStringLiteral("channels_apart"), QStringLiteral("true")},
                                {QStringLiteral("green_midtone"), QStringLiteral("0.3")}});
    });
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    ParameterSet expected = midtone.default_parameters();
    expected.set("black_point", 0.01);
    expected.set("midtone", 0.2);
    expected.set("channels_apart", true);
    expected.set("green_midtone", 0.3);
    CHECK(reading.icons.front().parameters == expected);
    CHECK(reading.icons.front().parameters.real("midtone_green") == 0.5);

    const Process& hyperbolic = *starbench::find_process("generalised_hyperbolic_stretch");
    reading = read_probe([&](QJsonObject& icon) {
        icon.insert(QStringLiteral("process"), QStringLiteral("generalised_hyperbolic_stretch"));
        icon.insert(QStringLiteral("parameters"),
                    QJsonObject{{QStringLiteral("stretch_factor"), QStringLiteral("4")},
                                {QStringLiteral("symmetry_point"), QStringLiteral("0.002")},
                                {QStringLiteral("inverse"), QStringLiteral("true")}});
    });
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    expected = hyperbolic.default_parameters();
    expected.set("stretch_factor", 4.0);
    expected.set("symmetry_point", 0.002);
    expected.set("inverse", true);
    CHECK(reading.icons.front().parameters == expected);
    CHECK(reading.icons.front().parameters.real("stretch_factor_red") == 0.0);
}

TEST_CASE("process icons: a newer minor version is read, its additions ignored",
          "[app][process_icons]") {
    QJsonObject root = root_of(probe_file(
        [](QJsonObject& icon) { icon.insert(QStringLiteral("colour"), QStringLiteral("green")); }));
    root.insert(QStringLiteral("format_version"), QStringLiteral("1.7"));
    root.insert(QStringLiteral("program_version"), QStringLiteral("9.9.9"));
    root.insert(QStringLiteral("thumbnails"), QJsonArray{1, 2, 3});
    const ProcessIconReading reading = read_process_icons(text_of(root), resolve);
    CHECK(reading.error.isEmpty());
    CHECK(reading.problems.isEmpty());
    CHECK(reading.icons.size() == 2);
    CHECK(reading.program_version == QStringLiteral("9.9.9"));
    CHECK(reading.newer_version == QStringLiteral("1.7"));
    CHECK(starbench::app::newer_icon_file_text(reading.newer_version)
              .contains(QStringLiteral("format version 1.7")));
    // The version written here and those before it are not newer; a newer major version is.
    for (const auto& [version, newer] :
         {std::pair("1.0", false), std::pair("1.5", false), std::pair("1.6", false),
          std::pair("1.10", true), std::pair("2.0", true)}) {
        INFO(version);
        root.insert(QStringLiteral("format_version"), QString::fromLatin1(version));
        CHECK(read_process_icons(text_of(root), resolve).newer_version ==
              (newer ? QString::fromLatin1(version) : QString()));
    }
}

TEST_CASE("process icons: a file as version 1.5 wrote it reads whole", "[app][process_icons]") {
    // With the fields that files of version 1.5 already had before 1.6 named them.
    const QByteArray text = R"({
    "format": "starbench-process-icons",
    "format_version": "1.5",
    "icons": [
        {
            "name": "Gentle",
            "parameters": {"black_point": "0", "midtone": "0.15", "white_point": "1"},
            "position": {"x": 1128, "y": 874},
            "process": "midtone_stretch"
        },
        {
            "command": "calibration",
            "destination": "both",
            "fields": {
                "input_pedestal_keyword": "PEDESTAL",
                "master_dark": "",
                "master_dark_image": "Dark 300 s",
                "suffix": "_calibrated"
            },
            "lists": {"lights": [{"path": "/data/light_1.fits"}, {"image": "Light 2"}]},
            "name": "Night",
            "parameters": {"dark_optimisation": "always"},
            "paths": {"output_folder": "/data/out"}
        }
    ],
    "program_version": "0.2.0"
})";
    const ProcessIconReading reading = starbench::app::read_process_icons(text);
    CHECK(reading.error.isEmpty());
    INFO(reading.problems.join(QLatin1Char('\n')).toStdString());
    CHECK(reading.problems.isEmpty());
    CHECK(reading.newer_version.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    CHECK(reading.icons[0].parameters.real("midtone") == 0.15);
    CHECK(reading.icons[0].position == QPoint(1128, 874));
    const starbench::app::ProcessIcon& night = reading.icons[1];
    CHECK(night.destination == QStringLiteral("both"));
    CHECK(night.fields.at(QStringLiteral("master_dark_image")) == QStringLiteral("Dark 300 s"));
    CHECK(night.paths.at(QStringLiteral("output_folder")) == QStringLiteral("/data/out"));
    const std::vector<starbench::app::IconListFile> lights{
        {QStringLiteral("/data/light_1.fits")}, {QStringLiteral("Light 2"), true, false, true}};
    CHECK(night.lists.at(QStringLiteral("lights")) == lights);
}

TEST_CASE("process icons: icons that are left out, and the others kept", "[app][process_icons]") {
    const auto left_out = [](const std::function<void(QJsonObject&)>& edit, const QString& words) {
        const ProcessIconReading reading = read_probe(edit);
        CHECK(reading.icons.size() == 1);
        REQUIRE(reading.problems.size() == 1);
        INFO("problem: " << reading.problems.front().toStdString());
        CHECK(reading.problems.front().startsWith(QStringLiteral("Icon 1")));
        CHECK(reading.problems.front().contains(QStringLiteral("left out")));
        CHECK(reading.problems.front().contains(words));
    };
    left_out([](QJsonObject& icon) { icon = QJsonObject(); }, QStringLiteral("name a process"));
    left_out([](QJsonObject& icon) { icon.insert(QStringLiteral("name"), 5); },
             QStringLiteral("name is not text"));
    left_out(
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("process"), QStringLiteral("star_reduction"));
        },
        QStringLiteral("no process \"star_reduction\""));
    left_out([](QJsonObject& icon) { icon.insert(QStringLiteral("process"), 3); },
             QStringLiteral("does not name a process"));
    left_out([](QJsonObject& icon) { icon.insert(QStringLiteral("parameters"), QJsonArray{}); },
             QStringLiteral("not a list of parameters"));
    const auto with_value = [](const QString& parameter, const QJsonValue& value) {
        return [parameter, value](QJsonObject& icon) {
            QJsonObject values = icon.value(QStringLiteral("parameters")).toObject();
            values.insert(parameter, value);
            icon.insert(QStringLiteral("parameters"), values);
        };
    };
    left_out(with_value(QStringLiteral("strength"), QStringLiteral("1")),
             QStringLiteral("Probe has no parameter \"strength\""));
    left_out(with_value(QStringLiteral("amount"), 0.25), QStringLiteral("not written as text"));
    left_out(with_value(QStringLiteral("amount"), QStringLiteral("1.5")),
             QStringLiteral("Amount:"));
    left_out(with_value(QStringLiteral("amount"), QStringLiteral("0,25")),
             QStringLiteral("Amount:"));
    left_out(with_value(QStringLiteral("amount"), QStringLiteral("nan")),
             QStringLiteral("Amount:"));
    left_out(with_value(QStringLiteral("count"), QStringLiteral("2.5")), QStringLiteral("Count:"));
    left_out(with_value(QStringLiteral("flag"), QStringLiteral("maybe")), QStringLiteral("Flag:"));
    left_out(with_value(QStringLiteral("mode"), QStringLiteral("Fancy")), QStringLiteral("Mode:"));
    left_out(with_value(QStringLiteral("mode"), QString(40000, QLatin1Char('x'))),
             QStringLiteral("longer than 32000 characters"));

    // Not an object at all.
    QJsonObject root = root_of(probe_file([](QJsonObject&) {}));
    QJsonArray icons = root.value(QStringLiteral("icons")).toArray();
    icons.replace(0, QStringLiteral("an icon"));
    root.insert(QStringLiteral("icons"), icons);
    const ProcessIconReading reading = read_process_icons(text_of(root), resolve);
    CHECK(reading.icons.size() == 1);
    REQUIRE(reading.problems.size() == 1);
    CHECK(reading.problems.front().contains(QStringLiteral("not a process with its settings")));
}

TEST_CASE("process icons: what is kept with a remark or quietly", "[app][process_icons]") {
    // A position that is not valid: the icon is kept, without a position, with a remark.
    for (const QJsonValue& position :
         {QJsonValue(QStringLiteral("top")),
          QJsonValue(QJsonObject{{QStringLiteral("x"), 1.5}, {QStringLiteral("y"), 2}}),
          QJsonValue(QJsonObject{{QStringLiteral("x"), 1}}),
          QJsonValue(QJsonObject{{QStringLiteral("x"), 1}, {QStringLiteral("y"), 1e9}})}) {
        const ProcessIconReading reading = read_probe(
            [&](QJsonObject& icon) { icon.insert(QStringLiteral("position"), position); });
        REQUIRE(reading.icons.size() == 2);
        CHECK_FALSE(reading.icons.front().position.has_value());
        REQUIRE(reading.problems.size() == 1);
        CHECK(reading.problems.front().contains(QStringLiteral("no valid position")));
    }
    // No name: the process's label; missing parameters: their defaults; no position: none.
    const ProcessIconReading reading = read_probe([](QJsonObject& icon) {
        icon.remove(QStringLiteral("name"));
        icon.remove(QStringLiteral("position"));
        icon.insert(QStringLiteral("parameters"),
                    QJsonObject{{QStringLiteral("amount"), QStringLiteral("0.125")}});
    });
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    CHECK(reading.icons.front().name == QStringLiteral("Probe"));
    CHECK_FALSE(reading.icons.front().position.has_value());
    CHECK(reading.icons.front().parameters.real("amount") == 0.125);
    CHECK(reading.icons.front().parameters.integer("count") == 3);
    // A name with line breaks is cleaned.
    const ProcessIconReading cleaned = read_probe([](QJsonObject& icon) {
        icon.insert(QStringLiteral("name"), QStringLiteral("two\nlines"));
    });
    CHECK(cleaned.icons.front().name == QStringLiteral("two lines"));
}

TEST_CASE("process icons: a value below the least positive one is raised to it",
          "[app][process_icons]") {
    // Icons kept before the setting declared its least positive value can hold a smaller one.
    const Process* selection = starbench::find_process("brightness_selection");
    REQUIRE(selection != nullptr);
    const auto read = [&](const char* blur) {
        const std::vector<ProcessIcon> icons{ProcessIcon::with_defaults(*selection)};
        QJsonObject root = root_of(write_process_icons(icons));
        QJsonArray array = root.value(QStringLiteral("icons")).toArray();
        QJsonObject icon = array.at(0).toObject();
        QJsonObject values = icon.value(QStringLiteral("parameters")).toObject();
        values.insert(QStringLiteral("blur"), QString::fromLatin1(blur));
        icon.insert(QStringLiteral("parameters"), values);
        array.replace(0, icon);
        root.insert(QStringLiteral("icons"), array);
        return read_process_icons(text_of(root), resolve);
    };
    const ProcessIconReading raised = read("0.1");
    REQUIRE(raised.icons.size() == 1);
    CHECK(raised.icons.front().parameters.real("blur") == 0.3);
    REQUIRE(raised.problems.size() == 1);
    CHECK(raised.problems.front().contains(QStringLiteral("Blur")));
    CHECK(raised.problems.front().contains(QStringLiteral("0.3")));
    const ProcessIconReading kept = read("0.3");
    REQUIRE(kept.icons.size() == 1);
    CHECK(kept.problems.isEmpty());
    // Beyond the range on the other sides the icon is left out as before.
    CHECK(read("-0.1").icons.empty());
    CHECK(read("60").icons.empty());
}

TEST_CASE("process icons: mutated files never crash, hang or run a process",
          "[app][process_icons][fuzz]") {
    std::vector<ProcessIcon> icons;
    for (const Process* process : starbench::all_processes()) {
        icons.push_back(ProcessIcon{process, changed_parameters(*process),
                                    to_qstring(process->declaration().label), QPoint(1, 2)});
    }
    icons.push_back(
        ProcessIcon{&probe(), changed_parameters(probe()), QStringLiteral("Probe"), QPoint(3, 4)});
    const QByteArray original = write_process_icons(icons);
    const std::vector<QByteArray> fragments{
        "{",       "}",        "[",     "]",         ",",        ":",           "\"",
        "null",    "true",     "1e999", "-0",        "\\u0000",  "\"probe\"",   "\"crop\"",
        "\"2.0\"", "\"1.99\"", "\"x\"", "{\"x\":1}", "\xff\xfe", "\"\\ud800\"", "0.5"};

    std::mt19937 generator(20261204);
    const auto random_index = [&](std::size_t size) {
        return std::uniform_int_distribution<std::size_t>(0, size - 1)(generator);
    };
    const auto start = std::chrono::steady_clock::now();
    int read_some = 0;
    int refused = 0;
    constexpr int runs = 4000;
    for (int run = 0; run < runs; ++run) {
        QByteArray text = original;
        const int mutations = 1 + static_cast<int>(random_index(6));
        for (int m = 0; m < mutations && !text.isEmpty(); ++m) {
            const auto at =
                static_cast<qsizetype>(random_index(static_cast<std::size_t>(text.size())));
            switch (random_index(6)) {
            case 0: // flip a bit
                text[at] = static_cast<char>(text[at] ^ static_cast<char>(1 << random_index(8)));
                break;
            case 1: // delete a run
                text.remove(at, static_cast<qsizetype>(random_index(40)));
                break;
            case 2: // insert a fragment
                text.insert(at, fragments[random_index(fragments.size())]);
                break;
            case 3: // repeat a run
                text.insert(at, text.mid(at, static_cast<qsizetype>(random_index(200))));
                break;
            case 4: // cut the end
                text.truncate(at);
                break;
            default: // a random byte
                text[at] = static_cast<char>(random_index(256));
                break;
            }
        }
        const ProcessIconReading reading = read_process_icons(text, resolve);
        if (reading.error.isEmpty()) {
            ++read_some;
            for (const ProcessIcon& icon : reading.icons) {
                // Whatever was read is a valid icon: a process of the resolver, a full set of
                // allowed values (the set itself refuses others), a clean name.
                REQUIRE(icon.process != nullptr);
                REQUIRE(&icon.parameters.declaration() == &icon.process->declaration());
                REQUIRE_FALSE(icon.name.isEmpty());
                REQUIRE(icon.name == starbench::app::clean_icon_name(icon.name));
                (void)starbench::app::process_icon_description(icon);
            }
        } else {
            ++refused;
        }
    }
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    INFO(runs << " files: " << read_some << " read, " << refused << " refused, " << seconds
              << " s");
    CHECK(read_some > 0);
    CHECK(refused > 0);
    CHECK(seconds < 60.0);
    // Reading never runs a process.
    CHECK(probe().computed.load() == 0);
}
