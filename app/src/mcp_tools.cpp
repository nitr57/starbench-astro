// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_tools.h"

#include "background.h"
#include "calibration_options.h"
#include "channel_commands.h"
#include "channel_dialog.h"
#include "colour_calibration_panel.h"
#include "colour_profiles.h"
#include "compute_devices.h"
#include "drizzle_run.h"
#include "field_illumination_window.h"
#include "file_io.h"
#include "history_text.h"
#include "image_session.h"
#include "image_window.h"
#include "integration_run.h"
#include "licence_dialog.h"
#include "local_normalisation_run.h"
#include "log.h"
#include "mcp_schema.h"
#include "mcp_workspace.h"
#include "save_losses.h"
#include "selection_overlay.h"
#include "source_texts.h"
#include "star_alignment_run.h"

#include <starbench/background_model_check.h>
#include <starbench/calibration.h>
#include <starbench/camera_suggestions.h>
#include <starbench/colour_filter_array.h>
#include <starbench/common_area.h>
#include <starbench/continuum.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/drizzle.h>
#include <starbench/dual_band.h>
#include <starbench/external_tools.h>
#include <starbench/field_matching.h>
#include <starbench/frame_commands.h>
#include <starbench/halo_findings.h>
#include <starbench/header_keywords.h>
#include <starbench/illumination.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/layer_transform.h>
#include <starbench/line_pattern.h>
#include <starbench/line_profile.h>
#include <starbench/local_normalisation.h>
#include <starbench/pixel_math_images.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>
#include <starbench/reference_fit.h>
#include <starbench/sample_range.h>
#include <starbench/selection_shape.h>
#include <starbench/similarity.h>
#include <starbench/sky_mosaic.h>
#include <starbench/star_field.h>
#include <starbench/stretch_curve.h>
#include <starbench/superbias.h>

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QLocale>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::app {

namespace {

using Clock = std::chrono::steady_clock;

// Defined with the results of apply_process.
QJsonObject sample_range_json(const SampleRangeFindings& findings);

/// sample_range of a frame whose files' integer samples limited samples outside 0 to 1 (kind
/// stored, SaveResult::limited), naming the files; empty where nothing was limited.
QJsonObject stored_range_json(const std::vector<std::filesystem::path>& files,
                              SampleFormat sample_format, const SampleRangeCount& limited) {
    if (limited.empty()) {
        return {};
    }
    SampleRangeFindings findings;
    findings.kind = SampleRangeFindings::Kind::stored;
    for (const std::filesystem::path& file : files) {
        const std::u8string name = file.filename().u8string();
        findings.file +=
            (findings.file.empty() ? "" : ", ") + std::string(name.begin(), name.end());
    }
    findings.sample_format = std::string(sample_format_name(sample_format));
    findings.count = limited;
    findings.warnings.push_back(
        stored_range_caution(findings.file, findings.sample_format, limited));
    return sample_range_json(findings);
}

/// The longest side of a picture of render_view unless the call says otherwise.
constexpr int default_render = 1024;
/// The largest enlargement of render_view, for small regions.
constexpr double largest_enlargement = 8.0;
/// How long closing an image may take before close_image gives up waiting.
constexpr int close_wait_milliseconds = 10000;

QString who(const McpClient& client) {
    return client.name.isEmpty() ? McpTools::tr("An assistant")
                                 : McpTools::tr("Assistant %1").arg(client.name);
}

QString json_text(const QJsonValue& value) {
    return QString::fromUtf8(
        QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact).mid(1).chopped(1));
}

/// Sets a value of the parameters if it fits the parameter's declaration (its length, its
/// range); the engine's reason otherwise, with the parameters unchanged.
std::optional<QString> set_parameter(ParameterSet& parameters, std::string_view identifier,
                                     const ParameterValue& value) {
    try {
        parameters.set(identifier, value);
    } catch (const ParameterError& error) {
        return QString::fromUtf8(error.what());
    }
    return std::nullopt;
}

/// The result of a frame tool: an error when no frame gave a result and at least one failed, so
/// that an assistant does not go on as if the run had worked; a partial success is no error.
McpToolResult frame_result(const QString& summary, const QJsonObject& report, std::size_t made,
                           std::size_t failed) {
    McpToolResult result = McpToolResult::data(summary, report);
    result.error = made == 0 && failed > 0;
    return result;
}

/// Reads the arguments of a call; the first problem is kept in error.
class Arguments {
  public:
    explicit Arguments(const QJsonObject& arguments) : arguments_(arguments) {}

    QString error;

    [[nodiscard]] bool ok() const { return error.isEmpty(); }

    /// Fails if an argument other than these is given.
    void only(std::initializer_list<const char*> known) {
        for (auto entry = arguments_.begin(); entry != arguments_.end(); ++entry) {
            const bool listed = std::any_of(known.begin(), known.end(), [&](const char* name) {
                return entry.key() == QLatin1String(name);
            });
            if (!listed) {
                QStringList names;
                for (const char* name : known) {
                    names << QString::fromLatin1(name);
                }
                fail(QStringLiteral("unknown argument \"%1\"; this tool takes %2.")
                         .arg(entry.key(), names.isEmpty() ? QStringLiteral("no arguments")
                                                           : names.join(QStringLiteral(", "))));
                return;
            }
        }
    }

    /// Whether the argument is given: an explicit null is given, and refused by the readers
    /// below as a value of the wrong type (no argument read through them allows null).
    [[nodiscard]] bool has(const char* name) const {
        return !arguments_.value(QLatin1String(name)).isUndefined();
    }

    qint64 integer(const char* name, std::optional<qint64> fallback, qint64 minimum,
                   qint64 maximum) {
        const QJsonValue value = arguments_.value(QLatin1String(name));
        if (value.isUndefined()) {
            if (!fallback) {
                fail(QStringLiteral("the argument \"%1\" is missing.").arg(QLatin1String(name)));
                return 0;
            }
            return *fallback;
        }
        const double number = value.toDouble();
        if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number) {
            fail(QStringLiteral("\"%1\" must be an integer, not %2.")
                     .arg(QLatin1String(name), json_text(value)));
            return 0;
        }
        if (number < static_cast<double>(minimum) || number > static_cast<double>(maximum)) {
            fail(QStringLiteral("\"%1\" must be from %2 to %3, not %4.")
                     .arg(QLatin1String(name))
                     .arg(minimum)
                     .arg(maximum)
                     .arg(json_text(value)));
            return 0;
        }
        return static_cast<qint64>(number);
    }

    bool boolean(const char* name, bool fallback) {
        const QJsonValue value = arguments_.value(QLatin1String(name));
        if (value.isUndefined()) {
            return fallback;
        }
        if (!value.isBool()) {
            fail(QStringLiteral("\"%1\" must be true or false, not %2.")
                     .arg(QLatin1String(name), json_text(value)));
            return fallback;
        }
        return value.toBool();
    }

    double number(const char* name, std::optional<double> fallback, double minimum, double maximum,
                  double minimum_positive = 0.0) {
        const QJsonValue value = arguments_.value(QLatin1String(name));
        if (value.isUndefined()) {
            if (!fallback) {
                fail(QStringLiteral("the argument \"%1\" is missing.").arg(QLatin1String(name)));
                return 0.0;
            }
            return *fallback;
        }
        const double number = value.toDouble();
        if (!value.isDouble() || !std::isfinite(number) || number < minimum || number > maximum ||
            (number > 0.0 && number < minimum_positive)) {
            const QString message =
                minimum_positive > 0.0
                    ? QStringLiteral("\"%1\" must be 0 or a real number from %2 to %3, not %4.")
                    : QStringLiteral("\"%1\" must be a number from %2 to %3, not %4.");
            fail(message.arg(QLatin1String(name))
                     .arg(minimum_positive > 0.0 ? minimum_positive : minimum)
                     .arg(maximum)
                     .arg(json_text(value)));
            return 0.0;
        }
        return number;
    }

    /// The FWHM of the sharpest stars to keep: 0 for automatic (automatic_star_fwhm) or from
    /// 0.5 to 20 pixels.
    double star_fwhm(const char* name, double fallback) {
        const double value = number(name, fallback, 0.0, 20.0);
        if (ok() && value != automatic_star_fwhm && value < 0.5) {
            fail(QStringLiteral("\"%1\" must be 0 (automatic) or a FWHM from 0.5 to 20 pixels, "
                                "not %2.")
                     .arg(QLatin1String(name))
                     .arg(value));
            return fallback;
        }
        return value;
    }

    QString string(const char* name, std::optional<QString> fallback) {
        const QJsonValue value = arguments_.value(QLatin1String(name));
        if (value.isUndefined()) {
            if (!fallback) {
                fail(QStringLiteral("the argument \"%1\" is missing.").arg(QLatin1String(name)));
                return {};
            }
            return *fallback;
        }
        if (!value.isString()) {
            fail(QStringLiteral("\"%1\" must be a string, not %2.")
                     .arg(QLatin1String(name), json_text(value)));
            return {};
        }
        return value.toString();
    }

    [[nodiscard]] QJsonValue value(const char* name) const {
        return arguments_.value(QLatin1String(name));
    }

  private:
    void fail(const QString& text) {
        if (error.isEmpty()) {
            error = text;
        }
    }

    QJsonObject arguments_;
};

/// A number for JSON, null where it is not finite.
QJsonValue finite_json(double value) {
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonObject star_spread_json(const StarSpread& spread) {
    return QJsonObject{{QStringLiteral("count"), static_cast<qint64>(spread.count)},
                       {QStringLiteral("median"), finite_json(spread.median)},
                       {QStringLiteral("mean"), finite_json(spread.mean)},
                       {QStringLiteral("deviation"), finite_json(spread.deviation)},
                       {QStringLiteral("minimum"), finite_json(spread.minimum)},
                       {QStringLiteral("maximum"), finite_json(spread.maximum)}};
}

QString star_use_name(StarUse use) {
    switch (use) {
    case StarUse::used:
        return QStringLiteral("used");
    case StarUse::saturated:
        return QStringLiteral("saturated");
    case StarUse::faint:
        return QStringLiteral("faint");
    case StarUse::crowded:
        return QStringLiteral("crowded");
    case StarUse::edge:
        return QStringLiteral("edge");
    case StarUse::poor_fit:
        break;
    }
    return QStringLiteral("poor_fit");
}

QString finding_kind_name(FieldFindingKind kind) {
    switch (kind) {
    case FieldFindingKind::tilt:
        return QStringLiteral("tilt");
    case FieldFindingKind::curvature:
        return QStringLiteral("curvature");
    case FieldFindingKind::two_sides:
        return QStringLiteral("two_sides");
    case FieldFindingKind::shared_elongation:
        return QStringLiteral("shared_elongation");
    case FieldFindingKind::radial_elongation:
        return QStringLiteral("radial_elongation");
    case FieldFindingKind::tangential_elongation:
        break;
    }
    return QStringLiteral("tangential_elongation");
}

/// The figures of one part of an illumination report, with the field names of the Python
/// function inspect_illumination.
QJsonObject illumination_part_json(const IlluminationPart& part) {
    const FalloffFit& fit = part.fit;
    const auto figure = [&](double value) { return finite_json(fit.fitted ? value : NAN); };
    QJsonArray corners;
    QJsonArray corner_errors;
    for (std::size_t k = 0; k < 4; ++k) {
        corners.append(figure(fit.corners[k]));
        corner_errors.append(figure(fit.corner_errors[k]));
    }
    QJsonArray tiles;
    for (const double tile : part.tiles) {
        tiles.append(finite_json(tile));
    }
    const auto profile = [](const IlluminationProfile& line) {
        QJsonArray points;
        for (std::size_t k = 0; k < line.positions.size(); ++k) {
            points.append(QJsonArray{line.positions[k], finite_json(line.values[k])});
        }
        return points;
    };
    return QJsonObject{{QStringLiteral("name"), QString::fromStdString(part.name)},
                       {QStringLiteral("level"), finite_json(part.level)},
                       {QStringLiteral("fitted"), fit.fitted},
                       {QStringLiteral("falloff"), figure(fit.falloff)},
                       {QStringLiteral("falloff_error"), figure(fit.falloff_error)},
                       {QStringLiteral("corners"), corners},
                       {QStringLiteral("corner_errors"), corner_errors},
                       {QStringLiteral("centre_x"), figure(fit.centre_x)},
                       {QStringLiteral("centre_y"), figure(fit.centre_y)},
                       {QStringLiteral("centre_x_error"), figure(fit.centre_x_error)},
                       {QStringLiteral("centre_y_error"), figure(fit.centre_y_error)},
                       {QStringLiteral("centre_known"), fit.centre_known},
                       {QStringLiteral("centre_confounded"), fit.centre_confounded},
                       {QStringLiteral("tilt"), figure(fit.tilt)},
                       {QStringLiteral("tilt_error"), figure(fit.tilt_error)},
                       {QStringLiteral("tilt_direction"), figure(fit.tilt_direction)},
                       {QStringLiteral("scatter"), figure(fit.scatter)},
                       {QStringLiteral("cells_used"), static_cast<qint64>(fit.cells_used)},
                       {QStringLiteral("cells"), static_cast<qint64>(fit.cells)},
                       {QStringLiteral("tiles"), tiles},
                       {QStringLiteral("radial"), profile(part.radial)},
                       {QStringLiteral("diagonal_down"), profile(part.diagonal_down)},
                       {QStringLiteral("diagonal_up"), profile(part.diagonal_up)}};
}

QJsonArray dust_json(const std::vector<DustShadow>& shadows) {
    QJsonArray list;
    for (const DustShadow& shadow : shadows) {
        list.append(QJsonObject{{QStringLiteral("x"), shadow.x},
                                {QStringLiteral("y"), shadow.y},
                                {QStringLiteral("diameter"), shadow.diameter},
                                {QStringLiteral("depth"), shadow.depth}});
    }
    return list;
}

/// What the search for the master flat found, with the field names of the Python function
/// inspect_illumination; null when no search was made.
QJsonValue illumination_search_json(const std::optional<IlluminationFlatSearch>& search) {
    if (!search) {
        return QJsonValue(QJsonValue::Null);
    }
    const auto text = [](const std::filesystem::path& path) {
        return QString::fromStdU16String(path.u16string());
    };
    QJsonArray folders;
    for (const std::filesystem::path& folder : search->folders) {
        folders.append(text(folder));
    }
    QJsonArray unreadable;
    for (const std::filesystem::path& folder : search->unreadable) {
        unreadable.append(text(folder));
    }
    QJsonArray candidates;
    for (const IlluminationFlatCandidate& candidate : search->candidates) {
        candidates.append(
            QJsonObject{{QStringLiteral("path"), text(candidate.path)},
                        {QStringLiteral("place"),
                         QString::fromLatin1(illumination_flat_place_identifier(candidate.place))},
                        {QStringLiteral("named"), candidate.named}});
    }
    QJsonArray refused;
    for (const IlluminationFlatRefusal& refusal : search->refused) {
        refused.append(
            QJsonObject{{QStringLiteral("path"), text(refusal.path)},
                        {QStringLiteral("reason"), QString::fromStdString(refusal.reason)}});
    }
    return QJsonObject{
        {QStringLiteral("named"), QString::fromStdString(search->named)},
        {QStringLiteral("folders"), folders},
        {QStringLiteral("unreadable"), unreadable},
        {QStringLiteral("candidates"), candidates},
        {QStringLiteral("refused"), refused},
        {QStringLiteral("headers_read"), static_cast<qint64>(search->headers_read)},
        {QStringLiteral("bound_reached"), search->bound_reached},
        {QStringLiteral("taken"), search->taken ? QJsonValue(static_cast<qint64>(*search->taken))
                                                : QJsonValue(QJsonValue::Null)}};
}

/// The report of inspect_illumination, with the field names of the Python function
/// inspect_illumination.
QJsonObject illumination_json(const IlluminationReport& report) {
    static const std::array<const char*, 9> tile_names{"top left",    "top",    "top right",
                                                       "left",        "centre", "right",
                                                       "bottom left", "bottom", "bottom right"};
    QJsonArray parts;
    for (const IlluminationPart& part : report.parts) {
        parts.append(illumination_part_json(part));
    }
    QJsonArray patches;
    for (const LocalExcess& patch : report.excess) {
        patches.append(QJsonObject{{QStringLiteral("tile"), QLatin1String(tile_names[patch.tile])},
                                   {QStringLiteral("size"), patch.size},
                                   {QStringLiteral("error"), patch.error}});
    }
    QJsonValue correction(QJsonValue::Null);
    if (report.correction) {
        const CorrectionTest& test = *report.correction;
        correction =
            QJsonObject{{QStringLiteral("tested"), test.tested},
                        {QStringLiteral("judged"), test.judged},
                        {QStringLiteral("problem"), QString::fromStdString(test.problem)},
                        {QStringLiteral("flat_width"), static_cast<qint64>(test.flat_width)},
                        {QStringLiteral("flat_height"), static_cast<qint64>(test.flat_height)},
                        {QStringLiteral("flat_channels"), static_cast<qint64>(test.flat_channels)},
                        {QStringLiteral("flat_falloff"), finite_json(test.flat_falloff)},
                        {QStringLiteral("error"), finite_json(test.error)},
                        {QStringLiteral("error_error"), finite_json(test.error_error)},
                        {QStringLiteral("offset"), finite_json(test.offset)},
                        {QStringLiteral("offset_error"), finite_json(test.offset_error)},
                        {QStringLiteral("sky_tilt"), finite_json(test.sky_tilt)},
                        {QStringLiteral("sky_direction"), finite_json(test.sky_direction)},
                        {QStringLiteral("correlation"), finite_json(test.correlation)},
                        {QStringLiteral("outer_only"), test.outer_only},
                        {QStringLiteral("cells_used"), static_cast<qint64>(test.cells_used)},
                        {QStringLiteral("remaining_dust"), dust_json(test.remaining_dust)},
                        {QStringLiteral("bright_dust"), dust_json(test.bright_dust)}};
    }
    QJsonArray findings;
    for (const IlluminationFinding& finding : report.findings) {
        findings.append(
            QJsonObject{{QStringLiteral("kind"),
                         QString::fromLatin1(illumination_finding_identifier(finding.kind))},
                        {QStringLiteral("size"), finite_json(finding.size)},
                        {QStringLiteral("error"), finite_json(finding.error)},
                        {QStringLiteral("direction"), finite_json(finding.direction)},
                        {QStringLiteral("detail"), static_cast<qint64>(finding.detail)},
                        {QStringLiteral("sentence"), QString::fromStdString(finding.sentence)}});
    }
    return QJsonObject{
        {QStringLiteral("width"), static_cast<qint64>(report.width)},
        {QStringLiteral("height"), static_cast<qint64>(report.height)},
        {QStringLiteral("layout"), QString::fromStdString(report.layout)},
        {QStringLiteral("situation"),
         QString::fromLatin1(illumination_situation_identifier(report.situation))},
        {QStringLiteral("situation_from_header"), report.situation_from_header},
        {QStringLiteral("header_evidence"), QString::fromStdString(report.header.evidence)},
        {QStringLiteral("header_flat"), QString::fromStdString(report.header.flat_file)},
        {QStringLiteral("stack"), report.header.stack},
        {QStringLiteral("stack_evidence"), QString::fromStdString(report.header.stack_evidence)},
        {QStringLiteral("frames"), static_cast<qint64>(report.header.frames)},
        {QStringLiteral("flat_divided"), report.header.flat_divided},
        {QStringLiteral("flat_evidence"), QString::fromStdString(report.header.flat_evidence)},
        {QStringLiteral("mosaic"), report.header.mosaic},
        {QStringLiteral("offset_known"), report.offset_known},
        {QStringLiteral("flat_origin"),
         report.flat_source ? QJsonValue(QString::fromLatin1(
                                  illumination_flat_origin_identifier(report.flat_source->origin)))
                            : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("flat_place"),
         report.flat_source && report.flat_source->place
             ? QJsonValue(QString::fromLatin1(
                   illumination_flat_place_identifier(*report.flat_source->place)))
             : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("flat_search"), illumination_search_json(report.flat_search)},
        {QStringLiteral("columns"), static_cast<qint64>(report.grid.columns)},
        {QStringLiteral("rows"), static_cast<qint64>(report.grid.rows)},
        {QStringLiteral("judged"), report.judged},
        {QStringLiteral("problem"), QString::fromStdString(report.problem)},
        {QStringLiteral("centre_covered"), report.centre_covered},
        {QStringLiteral("overall"), illumination_part_json(report.overall)},
        {QStringLiteral("parts"), parts},
        {QStringLiteral("dust_searched"), report.dust_searched},
        {QStringLiteral("dust_limit"), finite_json(report.dust_limit)},
        {QStringLiteral("dust"), dust_json(report.dust)},
        {QStringLiteral("brighter_patches"), patches},
        {QStringLiteral("correction"), correction},
        {QStringLiteral("findings"), findings},
        {QStringLiteral("verdict"), QString::fromStdString(report.verdict)}};
}

/// The report of inspect_stars, with the field names of the Python function inspect_stars and
/// of the command line's aberration; the brightest stars listed up to listed.
QJsonObject star_field_json(const StarFieldReport& report,
                            const std::optional<ImagePixelScale>& scale, std::size_t listed) {
    const StarFieldSummary& summary = report.summary;
    QJsonObject figures{
        {QStringLiteral("found"), static_cast<qint64>(summary.found)},
        {QStringLiteral("fitted"), static_cast<qint64>(summary.fitted)},
        {QStringLiteral("rejected"), static_cast<qint64>(summary.rejected)},
        {QStringLiteral("used"), static_cast<qint64>(summary.used)},
        {QStringLiteral("saturated"), static_cast<qint64>(summary.saturated)},
        {QStringLiteral("faint"), static_cast<qint64>(summary.faint)},
        {QStringLiteral("crowded"), static_cast<qint64>(summary.crowded)},
        {QStringLiteral("edge"), static_cast<qint64>(summary.edge)},
        {QStringLiteral("poor_fit"), static_cast<qint64>(summary.poor_fit)},
        {QStringLiteral("fwhm"), star_spread_json(summary.fwhm)},
        {QStringLiteral("fwhm_major"), star_spread_json(summary.fwhm_major)},
        {QStringLiteral("eccentricity"), star_spread_json(summary.eccentricity)},
        {QStringLiteral("axis_ratio"), star_spread_json(summary.axis_ratio)},
        {QStringLiteral("hfd"), star_spread_json(summary.hfd)},
        {QStringLiteral("beta"), star_spread_json(summary.beta)},
        {QStringLiteral("residual"), star_spread_json(summary.residual)},
        {QStringLiteral("background"), finite_json(summary.background)},
        {QStringLiteral("noise"), finite_json(summary.noise)},
        {QStringLiteral("weight"), finite_json(frame_star_weight(report.measurement, summary))},
        {QStringLiteral("arcsec_per_pixel"),
         scale ? finite_json(scale->arcsec_per_pixel) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("scale_source"),
         scale ? QJsonValue(QString::fromStdString(scale->source)) : QJsonValue(QJsonValue::Null)}};
    QJsonArray zones;
    for (const ZoneFigures& zone : report.zones) {
        zones.append(QJsonObject{{QStringLiteral("left"), zone.zone.left},
                                 {QStringLiteral("top"), zone.zone.top},
                                 {QStringLiteral("width"), zone.zone.width},
                                 {QStringLiteral("height"), zone.zone.height},
                                 {QStringLiteral("stars"), static_cast<qint64>(zone.stars)},
                                 {QStringLiteral("fwhm"), finite_json(zone.fwhm)},
                                 {QStringLiteral("eccentricity"), finite_json(zone.eccentricity)},
                                 {QStringLiteral("hfd"), finite_json(zone.hfd)}});
    }
    const StarFieldEvaluation& evaluation = report.evaluation;
    QJsonArray corners;
    for (const double corner : evaluation.corner_fwhm) {
        corners.append(finite_json(corner));
    }
    QJsonArray findings;
    for (const FieldFinding& finding : evaluation.findings) {
        findings.append(
            QJsonObject{{QStringLiteral("kind"), finding_kind_name(finding.kind)},
                        {QStringLiteral("strength"), finding.strength == FindingStrength::strong
                                                         ? QStringLiteral("strong")
                                                         : QStringLiteral("slight")},
                        {QStringLiteral("size"), finite_json(finding.size)},
                        {QStringLiteral("share"), finite_json(finding.share)},
                        {QStringLiteral("direction"), finite_json(finding.direction)}});
    }
    const QJsonObject evaluated{
        {QStringLiteral("stars"), static_cast<qint64>(evaluation.stars)},
        {QStringLiteral("judged"), evaluation.judged},
        {QStringLiteral("problem"), QString::fromStdString(evaluation.problem)},
        {QStringLiteral("median_fwhm"), finite_json(evaluation.median_fwhm)},
        {QStringLiteral("scatter"), finite_json(evaluation.scatter)},
        {QStringLiteral("centre_fwhm"), finite_json(evaluation.centre_fwhm)},
        {QStringLiteral("corner_fwhm"), corners},
        {QStringLiteral("tilt"), finite_json(evaluation.tilt)},
        {QStringLiteral("tilt_error"), finite_json(evaluation.tilt_error)},
        {QStringLiteral("tilt_direction"), finite_json(evaluation.tilt_direction)},
        {QStringLiteral("curvature"), finite_json(evaluation.curvature)},
        {QStringLiteral("curvature_error"), finite_json(evaluation.curvature_error)},
        {QStringLiteral("two_sides"), finite_json(evaluation.two_sides)},
        {QStringLiteral("two_sides_error"), finite_json(evaluation.two_sides_error)},
        {QStringLiteral("two_sides_direction"), finite_json(evaluation.two_sides_direction)},
        {QStringLiteral("shared_elongation"), finite_json(evaluation.shared_elongation)},
        {QStringLiteral("shared_error"), finite_json(evaluation.shared_error)},
        {QStringLiteral("shared_direction"), finite_json(evaluation.shared_direction)},
        {QStringLiteral("radial_elongation"), finite_json(evaluation.radial_elongation)},
        {QStringLiteral("radial_error"), finite_json(evaluation.radial_error)},
        {QStringLiteral("findings"), findings},
        {QStringLiteral("verdict"), QString::fromStdString(evaluation.verdict)}};
    QJsonArray stars;
    const std::vector<MeasuredStar>& measured = report.measurement.stars;
    for (std::size_t i = 0; i < std::min(listed, measured.size()); ++i) {
        const MeasuredStar& star = measured[i];
        stars.append(
            QJsonObject{{QStringLiteral("x"), star.x},
                        {QStringLiteral("y"), star.y},
                        {QStringLiteral("flux"), finite_json(star.flux)},
                        {QStringLiteral("fwhm"), finite_json(star.fwhm)},
                        {QStringLiteral("fwhm_major"), finite_json(star.fwhm_major)},
                        {QStringLiteral("fwhm_minor"), finite_json(star.fwhm_minor)},
                        {QStringLiteral("eccentricity"), finite_json(star.eccentricity)},
                        {QStringLiteral("angle"), finite_json(star.angle)},
                        {QStringLiteral("hfd"), finite_json(star.hfd)},
                        {QStringLiteral("beta"), finite_json(star.beta)},
                        {QStringLiteral("signal_to_noise"), finite_json(star.signal_to_noise)},
                        {QStringLiteral("use"), star_use_name(report.summary.uses[i])}});
    }
    return QJsonObject{{QStringLiteral("width"), static_cast<qint64>(report.measurement.width)},
                       {QStringLiteral("height"), static_cast<qint64>(report.measurement.height)},
                       {QStringLiteral("summary"), figures},
                       {QStringLiteral("zones"), zones},
                       {QStringLiteral("evaluation"), evaluated},
                       {QStringLiteral("stars"), stars}};
}

QString step_kind_name(StepKind kind) {
    switch (kind) {
    case StepKind::process:
        return QStringLiteral("process");
    case StepKind::whole_image_process:
        return QStringLiteral("whole_image_process");
    case StepKind::add_layer:
        return QStringLiteral("add_layer");
    case StepKind::remove_layer:
        return QStringLiteral("remove_layer");
    case StepKind::move_layer:
        return QStringLiteral("move_layer");
    case StepKind::duplicate_layer:
        return QStringLiteral("duplicate_layer");
    case StepKind::rename_layer:
        return QStringLiteral("rename_layer");
    case StepKind::set_opacity:
        return QStringLiteral("set_opacity");
    case StepKind::set_blend_mode:
        return QStringLiteral("set_blend_mode");
    case StepKind::set_mask:
        return QStringLiteral("set_mask");
    case StepKind::remove_mask:
        return QStringLiteral("remove_mask");
    case StepKind::set_adjustment_parameters:
        return QStringLiteral("set_adjustment_parameters");
    case StepKind::set_selection:
        return QStringLiteral("set_selection");
    case StepKind::clear_selection:
        return QStringLiteral("clear_selection");
    case StepKind::invert_selection:
        return QStringLiteral("invert_selection");
    case StepKind::select_by_process:
        return QStringLiteral("select_by_process");
    case StepKind::process_on_selection:
        return QStringLiteral("process_on_selection");
    case StepKind::switch_selection:
        return QStringLiteral("switch_selection");
    case StepKind::set_metadata:
        return QStringLiteral("set_metadata");
    case StepKind::flatten_adjustment_layer:
        return QStringLiteral("flatten_adjustment_layer");
    case StepKind::merge_down:
        return QStringLiteral("merge_down");
    case StepKind::flatten_image:
        return QStringLiteral("flatten_image");
    case StepKind::paint:
        return QStringLiteral("paint");
    case StepKind::gradient:
        return QStringLiteral("gradient");
    case StepKind::fill:
        return QStringLiteral("fill");
    case StepKind::transform_layer:
        return QStringLiteral("transform_layer");
    case StepKind::add_group:
        return QStringLiteral("add_group");
    case StepKind::group_layer:
        return QStringLiteral("group_layer");
    case StepKind::ungroup:
        return QStringLiteral("ungroup");
    case StepKind::merge_group:
        return QStringLiteral("merge_group");
    case StepKind::clip_layer:
        return QStringLiteral("clip_layer");
    case StepKind::release_layer:
        return QStringLiteral("release_layer");
    }
    return QStringLiteral("other");
}

QString location_name(StateLocation location) {
    switch (location) {
    case StateLocation::memory:
        return QStringLiteral("memory");
    case StateLocation::disk:
        return QStringLiteral("disk");
    case StateLocation::recomputed:
        return QStringLiteral("recomputed");
    case StateLocation::unavailable:
        return QStringLiteral("unavailable");
    }
    return QStringLiteral("unknown");
}

struct SampleChoice {
    const char* name;
    SampleFormat format;
};

constexpr std::array<SampleChoice, 4> sample_choices{{{"float32", SampleFormat::float32},
                                                      {"uint16", SampleFormat::uint16},
                                                      {"uint8", SampleFormat::uint8},
                                                      {"uint32", SampleFormat::uint32}}};

const std::array<std::pair<const char*, SelectionCombination>, 4> combinations{{
    {"replace", SelectionCombination::replace},
    {"add", SelectionCombination::add},
    {"subtract", SelectionCombination::subtract},
    {"intersect", SelectionCombination::intersect},
}};

/// The identifiers of the blend modes, in the engine's order.
QStringList blend_modes() {
    QStringList identifiers;
    for (const BlendMode mode : all_blend_modes()) {
        identifiers << to_qstring(blend_mode_identifier(mode));
    }
    return identifiers;
}

/// The actions of change_layer.
QStringList layer_actions() {
    return {QStringLiteral("set_active"),
            QStringLiteral("show"),
            QStringLiteral("hide"),
            QStringLiteral("disable_mask"),
            QStringLiteral("enable_mask"),
            QStringLiteral("set_opacity"),
            QStringLiteral("set_blend_mode"),
            QStringLiteral("rename"),
            QStringLiteral("move"),
            QStringLiteral("remove"),
            QStringLiteral("duplicate"),
            QStringLiteral("add_mask_from_selection"),
            QStringLiteral("add_mask_showing_all"),
            QStringLiteral("invert_mask"),
            QStringLiteral("remove_mask"),
            QStringLiteral("set_parameters"),
            QStringLiteral("flatten"),
            QStringLiteral("merge_down"),
            QStringLiteral("ungroup"),
            QStringLiteral("merge_group"),
            QStringLiteral("clip"),
            QStringLiteral("release")};
}

/// The selection of a session for the tools' answers: null without one.
QJsonValue selection_info(const ImageSession& session) {
    const std::optional<Selection>& selection = session.document().selection();
    if (!selection) {
        return QJsonValue::Null;
    }
    return QJsonObject{{QStringLiteral("enabled"), selection->enabled()},
                       {QStringLiteral("inverted"), selection->inverted()}};
}

QJsonObject object_schema(const QJsonObject& properties, const QStringList& required = {}) {
    QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                       {QStringLiteral("properties"), properties},
                       {QStringLiteral("additionalProperties"), false}};
    if (!required.isEmpty()) {
        schema.insert(QStringLiteral("required"), QJsonArray::fromStringList(required));
    }
    return schema;
}

QJsonObject image_property(const QString& description = QStringLiteral(
                               "The image: its id, from list_images or open_image, or its name "
                               "(compared without regard to case), such as \"M31\" for an image "
                               "opened from M31.fits. The file's name, \"M31.fits\", finds it "
                               "too when no image has that name and no other open image has a "
                               "file of that name.")) {
    return QJsonObject{
        {QStringLiteral("type"), QJsonArray{QStringLiteral("integer"), QStringLiteral("string")}},
        {QStringLiteral("minimum"), 1},
        {QStringLiteral("minLength"), 1},
        {QStringLiteral("description"), description}};
}

/// "1 (M31), 2 (M31 copy)": the open images for messages.
QString images_text(const std::vector<McpImage>& images) {
    QStringList items;
    for (const McpImage& image : images) {
        items << QStringLiteral("%1 (%2)").arg(image.id).arg(image.session->name());
    }
    return items.join(QStringLiteral(", "));
}

/// The images a call opened in the common form of every result that opens images:
/// "opened_images": [{"id": 7, "name": "M31_stars"}], in the order they opened.
QJsonArray opened_images_json(const std::vector<McpImage>& opened) {
    QJsonArray list;
    for (const McpImage& image : opened) {
        list.append(QJsonObject{{QStringLiteral("id"), image.id},
                                {QStringLiteral("name"), image.session->name()}});
    }
    return list;
}

/// result with "opened_images" added.
QJsonObject with_opened_images(QJsonObject result, const std::vector<McpImage>& opened) {
    result.insert(QStringLiteral("opened_images"), opened_images_json(opened));
    return result;
}

/// The sentence of a result's text that names the images a call opened: "Opened image 7
/// (M31_stars)." or "Opened images 7 (Mosaic), 8 (Mosaic_coverage)."; empty for none.
QString opened_images_text(const std::vector<McpImage>& opened) {
    if (opened.empty()) {
        return {};
    }
    return (opened.size() == 1 ? QStringLiteral("Opened image %1.")
                               : QStringLiteral("Opened images %1."))
        .arg(images_text(opened));
}

/// text followed by opened_images_text.
QString with_opened_text(const QString& text, const std::vector<McpImage>& opened) {
    const QString sentence = opened_images_text(opened);
    return text.isEmpty() || sentence.isEmpty() ? text + sentence
                                                : text + QLatin1Char(' ') + sentence;
}

/// Why a name given for a new image cannot be one, as renaming an image says it; empty if it can.
QString new_image_name_problem(const QString& name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("name cannot be empty.");
    }
    if (trimmed.size() > ImageWindow::longest_name) {
        return QStringLiteral("name has at most %1 characters.").arg(ImageWindow::longest_name);
    }
    const bool control = std::any_of(trimmed.begin(), trimmed.end(), [](QChar c) {
        return c.category() == QChar::Other_Control || c.category() == QChar::Separator_Line ||
               c.category() == QChar::Separator_Paragraph;
    });
    return control ? QStringLiteral("name cannot hold line breaks or other control characters.")
                   : QString();
}

/// The open images with the ids, in the order of ids; closed ones are left out.
std::vector<McpImage> images_with_ids(const std::vector<McpImage>& images,
                                      const std::vector<int>& ids) {
    std::vector<McpImage> found;
    for (const int id : ids) {
        for (const McpImage& image : images) {
            if (image.id == id) {
                found.push_back(image);
            }
        }
    }
    return found;
}

/// The open image that a value of an argument names: its id, or its name compared without
/// regard to case (names are unique among the open images in that way). A text that is no
/// image's name may be the name of an image's file ("M31.fits" for the image M31), when only
/// one open image has a file of that name: a client may know the file it opened rather than
/// the name the image got from it. Why it names none, otherwise.
std::variant<McpImage, QString> find_image(const QJsonValue& value, const char* argument,
                                           const std::vector<McpImage>& images) {
    const QString name = QLatin1String(argument);
    if (value.isUndefined()) {
        return QStringLiteral("the argument \"%1\" is missing.").arg(name);
    }
    const auto open = [&](const QString& what) {
        return images.empty() ? QStringLiteral("There is no image %1: no image is open.").arg(what)
                              : QStringLiteral("There is no image %1; the open images are %2.")
                                    .arg(what, images_text(images));
    };
    if (value.isString()) {
        const QString wanted = value.toString().trimmed();
        if (wanted.isEmpty()) {
            return QStringLiteral("\"%1\" must be the id or the name of an image, not an empty "
                                  "text.")
                .arg(name);
        }
        const auto found = std::find_if(images.begin(), images.end(), [&](const McpImage& image) {
            return image.session->name().compare(wanted, Qt::CaseInsensitive) == 0;
        });
        if (found != images.end()) {
            return *found;
        }
        // An image without a file (a copy, a new image) has no file name to match.
        std::vector<McpImage> from_file;
        std::copy_if(images.begin(), images.end(), std::back_inserter(from_file),
                     [&](const McpImage& image) {
                         const QString file = image.session->file_name();
                         return !file.isEmpty() && file.compare(wanted, Qt::CaseInsensitive) == 0;
                     });
        if (from_file.size() == 1) {
            return from_file.front();
        }
        if (from_file.size() > 1) {
            return QStringLiteral("No image is named \"%1\", and the files of several open "
                                  "images have that name: %2. Give the id or the name.")
                .arg(wanted, images_text(from_file));
        }
        return open(QStringLiteral("named \"%1\"").arg(wanted));
    }
    const double number = value.toDouble();
    if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number) {
        return QStringLiteral("\"%1\" must be the id of an image (an integer) or its name, "
                              "not %2.")
            .arg(name, json_text(value));
    }
    const auto found = std::find_if(images.begin(), images.end(), [&](const McpImage& image) {
        return static_cast<double>(image.id) == number;
    });
    if (found == images.end()) {
        return open(json_text(value));
    }
    return *found;
}

/// open_world: the tool may ask online services or run an external program or a script, as the
/// user's settings allow.
QJsonObject annotations(const QString& title, bool read_only, bool destructive = false,
                        bool idempotent = false, bool open_world = false) {
    QJsonObject result{{QStringLiteral("title"), title},
                       {QStringLiteral("readOnlyHint"), read_only},
                       {QStringLiteral("openWorldHint"), open_world}};
    if (!read_only) {
        result.insert(QStringLiteral("destructiveHint"), destructive);
        result.insert(QStringLiteral("idempotentHint"), idempotent);
    }
    return result;
}

QJsonObject tool(const QString& name, const QString& title, const QString& description,
                 const QJsonObject& input_schema, const QJsonObject& tool_annotations) {
    return QJsonObject{{QStringLiteral("name"), name},
                       {QStringLiteral("title"), title},
                       {QStringLiteral("description"), description},
                       {QStringLiteral("inputSchema"), input_schema},
                       {QStringLiteral("annotations"), tool_annotations}};
}

// --- Star Alignment -----------------------------------------------------------------------------

/// The most frames of one call of register_frames, cosmetic_correct_frames or debayer_frames.
constexpr qint64 most_frames = 100000;

/// The arguments of register_frames that are not options of star_alignment_declaration.
constexpr std::array<const char*, 5> alignment_arguments{"frames", "folder", "reference", "suffix",
                                                         "stop_on_error"};

QJsonObject register_frames_definition() {
    const auto property = [](const char* type, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                           {QStringLiteral("description"), description}};
    };
    const auto with = [](QJsonObject object, const char* key, const QJsonValue& value) {
        object.insert(QLatin1String(key), value);
        return object;
    };
    QJsonObject properties{
        {QStringLiteral("frames"),
         with(with(with(property("array", QStringLiteral("Absolute paths of the frames (FITS, "
                                                         "XISF, TIFF or camera raw), "
                                                         "calibrated frames of "
                                                         "one target.")),
                        "items",
                        QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                    {QStringLiteral("minLength"), 1}}),
                   "minItems", 1),
              "maxItems", most_frames)},
        {QStringLiteral("folder"),
         with(property("string", QStringLiteral("Absolute path of the folder for the results; "
                                                "made if it does not exist.")),
              "minLength", 1)},
        {QStringLiteral("reference"),
         with(property("string",
                       QStringLiteral("Absolute path of the reference frame, one of the frames "
                                      "or another file. Without it the frame with the sharpest "
                                      "stars among those with at least three quarters of the "
                                      "most stars is taken.")),
              "minLength", 1)},
        {QStringLiteral("suffix"),
         with(with(property("string", QStringLiteral("Added to each frame's name for its "
                                                     "result.")),
                   "default", QStringLiteral("_registered")),
              "minLength", 1)},
        {QStringLiteral("stop_on_error"),
         with(property("boolean", QStringLiteral("Stop at the first frame that fails; a frame "
                                                 "left out by the limits never stops the "
                                                 "others.")),
              "default", false)}};
    for (const ParameterDeclaration& parameter : star_alignment_source_declaration().parameters) {
        // The reference is a path here; an open image is the window's.
        if (parameter.identifier != "reference" && parameter.identifier != "reference_image") {
            properties.insert(to_qstring(parameter.identifier), mcp_parameter_schema(parameter));
        }
    }
    const QJsonObject schema =
        object_schema(properties, {QStringLiteral("frames"), QStringLiteral("folder")});
    return tool(
        QStringLiteral("register_frames"), QStringLiteral("Align frames by their stars"),
        QStringLiteral(
            "Aligns frame files onto a reference frame by their stars, as the Star Alignment "
            "window does: the stars of each frame are matched with the reference's whatever "
            "the shift, rotation and scale (a frame turned after a meridian flip too), a "
            "transformation (model) is fitted, with distortion a thin-plate spline for what "
            "the optics distort beyond it, then the frames are mapped to the reference "
            "grid. Writes one result per frame into folder, named after the frame with the "
            "suffix, and with output images_and_record or record a registration record "
            "(registration.json, Starbench's own JSON of the transformations); the open images "
            "are not touched. Frames are left out (rejected) by the limits minimum_stars, "
            "maximum_fwhm_ratio, maximum_elongation and maximum_rms (0: none). Returns the "
            "reference, warnings about the whole run (the reference's stars undersampled, with "
            "a median FWHM below 1.6 pixels, which resampling widens and Drizzle Integration "
            "does not resample) and a report per frame: status (registered, failed, rejected, "
            "not_started), output, error, stars, median_fwhm, median_elongation, and for a "
            "registered frame model, matrix (3 x 3, reference to frame), distortion (null or "
            "its nodes and largest correction in pixels), pairs, rms_residual, max_residual, "
            "shift_x, shift_y, rotation (degrees, clockwise), scale, mirrored, warnings; with "
            "align_channels, for colour frames, channels: per red, green and blue the fit "
            "(shift_and_scale, shift, or none for a channel with too few stars that keeps the "
            "frame's transformation), shift_x, shift_y and scale against the frame's "
            "transformation, shift_error, stars and pairs. The frames are resampled on the GPU "
            "device of the Device menu where it can do it exactly, with the CPU's results: "
            "device names it (empty if none did), device_frames counts the frames, device_note "
            "says why the CPU did it instead. Takes about a second per frame."),
        schema, annotations(QStringLiteral("Align frames by their stars"), false, true));
}

/// What register_frames did, for its result.
QJsonObject alignment_report_json(const RegistrationReport& report) {
    const auto path_text = [](const std::filesystem::path& path) {
        return path.empty() ? QJsonValue(QJsonValue::Null)
                            : QJsonValue(QDir::toNativeSeparators(
                                  QString::fromStdU16String(path.u16string())));
    };
    const auto number = [](double value) {
        return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
    };
    QJsonArray frames;
    for (const RegisteredFrame& frame : report.frames) {
        const bool registered = frame.status == RegisteredFrame::Status::registered;
        QJsonObject entry{
            {QStringLiteral("input"), path_text(frame.input)},
            {QStringLiteral("output"),
             registered ? path_text(frame.output) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("status"), star_alignment_status_identifier(frame.status)},
            {QStringLiteral("reference"), frame.is_reference}};
        if (!frame.error.empty()) {
            entry.insert(QStringLiteral("error"), star_alignment_reason(frame));
        }
        if (frame.measured) {
            entry.insert(QStringLiteral("stars"), static_cast<qint64>(frame.star_count));
            entry.insert(QStringLiteral("median_fwhm"), number(frame.stars.median_fwhm));
            entry.insert(QStringLiteral("median_elongation"),
                         number(frame.stars.median_elongation));
        }
        if (registered) {
            const auto& m = frame.transform.matrix;
            QJsonArray matrix;
            for (int row = 0; row < 3; ++row) {
                matrix.append(QJsonArray{m[static_cast<std::size_t>(3 * row)],
                                         m[static_cast<std::size_t>(3 * row + 1)],
                                         m[static_cast<std::size_t>(3 * row + 2)]});
            }
            entry.insert(QStringLiteral("model"),
                         to_qstring(transform_model_identifier(frame.transform.model)));
            entry.insert(QStringLiteral("matrix"), matrix);
            if (frame.transform.distortion) {
                entry.insert(
                    QStringLiteral("distortion"),
                    QJsonObject{
                        {QStringLiteral("nodes"),
                         static_cast<qint64>(frame.transform.distortion->nodes.size())},
                        {QStringLiteral("largest"), frame.transform.distortion->largest},
                        {QStringLiteral("rms_without"), number(frame.rms_without_distortion)}});
            } else {
                entry.insert(QStringLiteral("distortion"), QJsonValue(QJsonValue::Null));
            }
            entry.insert(QStringLiteral("pairs"), static_cast<qint64>(frame.pairs));
            entry.insert(QStringLiteral("rms_residual"), number(frame.rms_residual));
            entry.insert(QStringLiteral("max_residual"), number(frame.max_residual));
            entry.insert(QStringLiteral("shift_x"), frame.summary.shift_x);
            entry.insert(QStringLiteral("shift_y"), frame.summary.shift_y);
            entry.insert(QStringLiteral("rotation"), frame.summary.rotation);
            entry.insert(QStringLiteral("scale"), frame.summary.scale);
            entry.insert(QStringLiteral("mirrored"), frame.summary.mirrored);
            if (!frame.channels.empty()) {
                QJsonArray channels;
                for (const ChannelAlignment& channel : frame.channels) {
                    channels.append(QJsonObject{
                        {QStringLiteral("fit"), to_qstring(channel_fit_identifier(channel.fit))},
                        {QStringLiteral("shift_x"), channel.shift_x},
                        {QStringLiteral("shift_y"), channel.shift_y},
                        {QStringLiteral("scale"), channel.scale},
                        {QStringLiteral("shift_error"), number(channel.shift_error)},
                        {QStringLiteral("stars"), static_cast<qint64>(channel.stars)},
                        {QStringLiteral("pairs"), static_cast<qint64>(channel.pairs)}});
                }
                entry.insert(QStringLiteral("channels"), channels);
            }
        }
        QJsonArray warnings;
        for (const std::string& warning : frame.warnings) {
            warnings.append(to_qstring(warning));
        }
        entry.insert(QStringLiteral("warnings"), warnings);
        frames.append(entry);
    }
    QJsonArray warnings;
    for (const std::string& warning : report.warnings) {
        warnings.append(to_qstring(warning));
    }
    return QJsonObject{{QStringLiteral("reference"), path_text(report.reference)},
                       {QStringLiteral("reference_reason"), to_qstring(report.reference_reason)},
                       {QStringLiteral("registered"), static_cast<qint64>(report.registered)},
                       {QStringLiteral("failed"), static_cast<qint64>(report.failed)},
                       {QStringLiteral("rejected"), static_cast<qint64>(report.rejected)},
                       {QStringLiteral("record"), path_text(report.record)},
                       {QStringLiteral("device"), to_qstring(report.device)},
                       {QStringLiteral("device_frames"),
                        static_cast<qint64>(report.device_frames)},
                       {QStringLiteral("device_note"), to_qstring(report.device_note)},
                       {QStringLiteral("warnings"), warnings},
                       {QStringLiteral("frames"), frames}};
}

// --- Drizzle Integration ------------------------------------------------------------------------

/// The arguments of drizzle_frames that are not options of drizzle_declaration, and the option
/// of the window that the tool has not (it opens nothing).
constexpr std::array<const char*, 5> drizzle_arguments{"record", "output", "weight_map_file",
                                                       "weight_keyword", "open_result"};

QJsonObject drizzle_frames_definition() {
    const auto property = [](const char* type, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                           {QStringLiteral("description"), description}};
    };
    const auto with = [](QJsonObject object, const char* key, const QJsonValue& value) {
        object.insert(QLatin1String(key), value);
        return object;
    };
    QJsonObject properties{
        {QStringLiteral("record"),
         with(property("string", QStringLiteral("Absolute path of the registration record "
                                                "(registration.json) that register_frames "
                                                "wrote with output images_and_record or "
                                                "record.")),
              "minLength", 1)},
        {QStringLiteral("output"),
         with(property("string", QStringLiteral("Absolute path of the result, a FITS (.fits, "
                                                ".fit, .fts) or XISF (.xisf) file; its folder "
                                                "must exist.")),
              "minLength", 1)},
        {QStringLiteral("weight_map_file"),
         with(property("string", QStringLiteral("Absolute path of the weight map, with "
                                                "weight_map; by default beside the output with "
                                                "_weights added to its name.")),
              "minLength", 1)},
        {QStringLiteral("weight_keyword"),
         with(property("string", QStringLiteral("The header keyword of the weights, for weights "
                                                "keyword.")),
              "maxLength", 8)}};
    for (const ParameterDeclaration& parameter : drizzle_source_declaration().parameters) {
        if (parameter.identifier != "open_result") {
            properties.insert(to_qstring(parameter.identifier), mcp_parameter_schema(parameter));
        }
    }
    const QJsonObject schema =
        object_schema(properties, {QStringLiteral("record"), QStringLiteral("output")});
    return tool(
        QStringLiteral("drizzle_frames"), QStringLiteral("Drizzle the frames of a record"),
        QStringLiteral(
            "Drizzles the frames of a registration record onto a grid finer than the "
            "reference's, as the Drizzle Integration window does: every pixel of a frame is "
            "shrunk to a drop (drop_shrink), mapped through the frame's transformation and added "
            "to the output pixels it covers by the area they share (kernel), without "
            "interpolating; raw colour frames (BAYERPAT) are drizzled colour by colour from their "
            "mosaic. The normalisation, weights and rejection are those of integrate_frames; the "
            "rejection compares every sample with a first integration mapped back into the "
            "frame and needs 3 frames. Writes the result into output and with weight_map the "
            "weight map; the open images are not touched and existing files are replaced only "
            "with overwrite. Returns the size of the result, the files and a report per frame: "
            "included, reason (why it was left out), weight, noise, rejected_low, rejected_high, "
            "dropped_samples; and per channel the share of the output pixels no drop reached "
            "(empty_share) and the median weight, the area all frames cover (common_area: found, "
            "x, y, width, height, frames, required, kept_share, cropped and the limiting frames "
            "by their index in frames, with the sides they limit), the stars' FWHM the "
            "rejection's tolerance was scaled to (rejection_fwhm, null without), the gain and read "
            "noise sensor_noise_clipping used (sensor_gain, sensor_gain_from_header: whether from "
            "EGAIN, sensor_read_noise), the GPU device "
            "that combined rows of the first integration (device, device_rows) or why the CPU did "
            "(device_note), with warnings. That integration runs on the device chosen in "
            "Starbench's Device menu, with the same result, bit for bit, as on the CPU. "
            "Takes a few seconds per frame, about three times as long with rejection.") +
            mcp_credits_text(drizzle_credits()),
        schema, annotations(QStringLiteral("Drizzle the frames of a record"), false, true));
}

/// The area all frames cover of an integration or a drizzle integration, for their results.
QJsonObject common_area_json(const CommonArea& area, bool cropped) {
    QJsonArray limiting;
    for (const LimitingFrame& frame : area.limiting) {
        QJsonArray sides;
        for (const auto& [on, name] :
             {std::pair{frame.left, "left"}, std::pair{frame.top, "top"},
              std::pair{frame.right, "right"}, std::pair{frame.bottom, "bottom"}}) {
            if (on) {
                sides.append(QLatin1String(name));
            }
        }
        limiting.append(QJsonObject{{QStringLiteral("frame"), static_cast<qint64>(frame.frame)},
                                    {QStringLiteral("pixels"), static_cast<qint64>(frame.pixels)},
                                    {QStringLiteral("sides"), sides}});
    }
    const PixelRectangle& r = area.rectangle;
    return QJsonObject{{QStringLiteral("found"), area.found()},
                       {QStringLiteral("x"), static_cast<qint64>(r.x)},
                       {QStringLiteral("y"), static_cast<qint64>(r.y)},
                       {QStringLiteral("width"), static_cast<qint64>(r.width)},
                       {QStringLiteral("height"), static_cast<qint64>(r.height)},
                       {QStringLiteral("frames"), static_cast<qint64>(area.frames)},
                       {QStringLiteral("required"), static_cast<qint64>(area.required)},
                       {QStringLiteral("share"), area.share},
                       {QStringLiteral("kept_share"), area.kept_share()},
                       {QStringLiteral("cropped"), cropped},
                       {QStringLiteral("limiting"), limiting}};
}

/// What drizzle_frames did, for its result.
QJsonObject drizzle_report_json(const DrizzleResult& made) {
    const DrizzleReport& report = made.report;
    const auto path_text = [](const std::filesystem::path& path) {
        return path.empty() ? QJsonValue(QJsonValue::Null)
                            : QJsonValue(QDir::toNativeSeparators(
                                  QString::fromStdU16String(path.u16string())));
    };
    const auto numbers = [](const std::vector<double>& values) {
        QJsonArray list;
        for (const double value : values) {
            list.append(std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null));
        }
        return list;
    };
    const auto counts = [](const std::vector<std::uint64_t>& values) {
        QJsonArray list;
        for (const std::uint64_t value : values) {
            list.append(static_cast<qint64>(value));
        }
        return list;
    };
    QJsonArray frames;
    for (const DrizzledFrame& frame : report.frames) {
        QJsonObject entry{{QStringLiteral("input"), path_text(frame.recorded)},
                          {QStringLiteral("file"), path_text(frame.path)},
                          {QStringLiteral("reference"), frame.is_reference},
                          {QStringLiteral("included"), frame.included}};
        if (!frame.included) {
            entry.insert(QStringLiteral("reason"), to_qstring(frame.reason));
        } else {
            entry.insert(QStringLiteral("weight"), numbers(frame.weight));
            entry.insert(QStringLiteral("noise"), numbers(frame.noise));
            entry.insert(QStringLiteral("rejected_low"), counts(frame.rejected_low));
            entry.insert(QStringLiteral("rejected_high"), counts(frame.rejected_high));
            entry.insert(QStringLiteral("dropped_samples"),
                         static_cast<qint64>(frame.dropped_samples));
        }
        frames.append(entry);
    }
    QJsonArray warnings;
    for (const std::string& warning : report.warnings) {
        warnings.append(to_qstring(warning));
    }
    const IntegrationOptions& options = report.options.integration;
    return QJsonObject{{QStringLiteral("output"), path_text(made.output)},
                       {QStringLiteral("weight_map"), path_text(made.weight_map)},
                       {QStringLiteral("width"), static_cast<qint64>(report.width)},
                       {QStringLiteral("height"), static_cast<qint64>(report.height)},
                       {QStringLiteral("channels"), static_cast<qint64>(report.channels)},
                       {QStringLiteral("colour_mosaic"), report.colour_mosaic},
                       {QStringLiteral("included"), static_cast<qint64>(report.included)},
                       {QStringLiteral("rejection"), to_qstring(identifier(options.rejection))},
                       {QStringLiteral("rejection_applied"), report.first_pass},
                       {QStringLiteral("sensor_gain"), options.sensor_gain},
                       {QStringLiteral("sensor_gain_from_header"), options.sensor_gain_from_header},
                       {QStringLiteral("sensor_read_noise"), options.sensor_read_noise},
                       {QStringLiteral("rejection_fwhm"), finite_json(report.rejection_fwhm)},
                       {QStringLiteral("device"), to_qstring(report.device)},
                       {QStringLiteral("device_rows"), static_cast<qint64>(report.device_rows)},
                       {QStringLiteral("device_note"), to_qstring(report.device_note)},
                       {QStringLiteral("empty_share"), numbers(report.empty_share)},
                       {QStringLiteral("median_weight"), numbers(report.median_weight)},
                       {QStringLiteral("common_area"),
                        common_area_json(report.common_area, report.cropped_to_common_area)},
                       {QStringLiteral("frames"), frames},
                       {QStringLiteral("warnings"), warnings}};
}

// --- Calibration --------------------------------------------------------------------------------

/// The most lights of one calibrate_frames call.
constexpr qint64 most_lights = 100000;

QJsonObject cosmetic_option_properties();
QJsonObject merged(QJsonObject first, const QJsonObject& second);

QJsonObject make_superbias_definition() {
    const auto property = [](const char* type, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                           {QStringLiteral("description"), description}};
    };
    const auto with = [](QJsonObject object, const char* key, const QJsonValue& value) {
        object.insert(QLatin1String(key), value);
        return object;
    };
    const auto flag = [&](bool value, const QString& description) {
        return with(property("boolean", description), "default", value);
    };
    const SuperbiasOptions defaults;
    const QJsonObject schema = object_schema(
        {{QStringLiteral("master_bias"),
          with(property("string", QStringLiteral("Absolute path of the master bias.")), "minLength",
               1)},
         {QStringLiteral("output"),
          with(property("string", QStringLiteral("Absolute path of the superbias, .fits, .fit, "
                                                 ".fts or .xisf; not the master bias.")),
               "minLength", 1)},
         {QStringLiteral("columns"),
          flag(defaults.columns, QStringLiteral("Model the pattern of the columns."))},
         {QStringLiteral("rows"),
          flag(defaults.rows, QStringLiteral("Model the pattern of the rows as well (or alone "
                                             "with columns false)."))},
         {QStringLiteral("transform"),
          with(with(property("string",
                             QStringLiteral("Multiscale transform that separates the large "
                                            "scale: median (robust to hot pixels) or "
                                            "starlet.")),
                    "enum", QJsonArray{QStringLiteral("median"), QStringLiteral("starlet")}),
               "default", QStringLiteral("median"))},
         {QStringLiteral("layers"),
          with(with(with(property("integer", QStringLiteral("Layers of scales 1, 2, 4, ... "
                                                            "pixels removed; what remains is "
                                                            "the large scale. Fewer suit small "
                                                            "sensors and masters of many "
                                                            "frames.")),
                         "default", static_cast<qint64>(defaults.layers)),
                    "minimum", 1),
               "maximum", static_cast<qint64>(max_superbias_layers))},
         {QStringLiteral("exclude_large_scale"),
          flag(defaults.exclude_large_scale,
               QStringLiteral("Take the large scale out before the means of the lines and keep "
                              "it in the model; false: the line pattern alone."))},
         {QStringLiteral("trim"),
          with(with(with(property("number", QStringLiteral("Share of each line's samples left "
                                                           "out at each end of its mean.")),
                         "default", defaults.trim),
                    "minimum", 0.0),
               "maximum", 0.4)},
         {QStringLiteral("overwrite"), flag(false, QStringLiteral("Replace an existing output."))}},
        {QStringLiteral("master_bias"), QStringLiteral("output")});
    return tool(
        QStringLiteral("make_superbias"), QStringLiteral("Make a superbias"),
        QStringLiteral("Models the fixed pattern of a master bias file without its random noise, "
                       "as the Make Master dialog does for a bias: the large scale, then the "
                       "trimmed means of the columns (and rows) of what remains. Writes the model "
                       "as 32-bit floating point with BIASMODL, BIASSRC and HISTORY; give it to "
                       "calibrate_frames as master_bias. Returns per channel the noise left out "
                       "and the spread of the column and row patterns, with warnings (columns or "
                       "rows in which the superbias has no value). Takes seconds."),
        schema, annotations(QStringLiteral("Make a superbias"), false, true));
}

QJsonObject calibrate_frames_definition() {
    const auto property = [](const char* type, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                           {QStringLiteral("description"), description}};
    };
    const auto with = [](QJsonObject object, const char* key, const QJsonValue& value) {
        object.insert(QLatin1String(key), value);
        return object;
    };
    const auto path = [&](const QString& description) {
        return with(property("string", description), "minLength", 1);
    };
    const auto flag = [&](bool value, const QString& description) {
        return with(property("boolean", description), "default", value);
    };
    const auto number = [&](double value, double minimum, double maximum,
                            const QString& description) {
        return with(
            with(with(property("number", description), "default", value), "minimum", minimum),
            "maximum", maximum);
    };
    const auto choice = [&](const QStringList& options, const QString& value,
                            const QString& description) {
        return with(
            with(property("string", description), "enum", QJsonArray::fromStringList(options)),
            "default", value);
    };
    const auto identifier = [](std::string_view text) { return to_qstring(text); };
    const QStringList normalisations{
        identifier(flat_normalisation_identifier(FlatNormalisation::automatic)),
        identifier(flat_normalisation_identifier(FlatNormalisation::per_channel)),
        identifier(flat_normalisation_identifier(FlatNormalisation::per_cfa_colour)),
        identifier(flat_normalisation_identifier(FlatNormalisation::per_cfa_site))};
    const QStringList inputs{identifier(input_pedestal_identifier(InputPedestal::none)),
                             identifier(input_pedestal_identifier(InputPedestal::keyword)),
                             identifier(input_pedestal_identifier(InputPedestal::literal))};
    const QStringList outputs{identifier(output_pedestal_identifier(OutputPedestal::literal)),
                              identifier(output_pedestal_identifier(OutputPedestal::automatic))};
    const QJsonObject schema = object_schema(
        {{QStringLiteral("lights"),
          with(with(with(property("array", QStringLiteral("Absolute paths of the light frames "
                                                          "(FITS, XISF, TIFF or "
                                                          "camera raw).")),
                         "items",
                         QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                     {QStringLiteral("minLength"), 1}}),
                    "minItems", 1),
               "maxItems", most_lights)},
         {QStringLiteral("folder"),
          path(QStringLiteral("Absolute path of the folder for the results; made if it does not "
                              "exist."))},
         {QStringLiteral("master_bias"), path(QStringLiteral("Absolute path of a master bias."))},
         {QStringLiteral("master_dark"), path(QStringLiteral("Absolute path of a master dark."))},
         {QStringLiteral("master_flat"),
          path(QStringLiteral("Absolute path of a master flat. Without master_flat_dark it must "
                              "be free of bias and dark signal."))},
         {QStringLiteral("master_flat_dark"),
          path(QStringLiteral("Absolute path of a dark of the flats' exposure, subtracted from "
                              "the master flat before it is scaled. Needs master_flat."))},
         {QStringLiteral("defect_map"),
          path(QStringLiteral("Absolute path of a defect map whose marked pixels are replaced by "
                              "the median of their neighbours in every result."))},
         {QStringLiteral("dark_includes_bias"),
          flag(true, QStringLiteral("Whether the master dark still contains the bias; false: "
                                    "the master bias is subtracted as well."))},
         {QStringLiteral("detect_dark_bias"),
          flag(false, QStringLiteral("Decide dark_includes_bias from the masters: false where "
                                     "the dark's HISTORY says a master was subtracted when it "
                                     "was made, else, with master_bias, whether the dark's "
                                     "median lies above half the bias's; else as given. The "
                                     "report says what was decided and by what."))},
         {QStringLiteral("dark_scaling"),
          choice({QStringLiteral("automatic"), QStringLiteral("optimise"),
                  QStringLiteral("exposure_time"), QStringLiteral("none")},
                 QStringLiteral("automatic"),
                 QStringLiteral(
                     "How the dark current is scaled to each light: automatic subtracts a dark "
                     "that fits the light as it is (exposures within 1 %, temperatures within 1 "
                     "degree, the same gain, where both headers record them) and optimises one "
                     "that does not; for a dark that fits it measures the factor all the same "
                     "(measured_dark_scale), if there is a master bias or the dark is free of "
                     "the bias, and warns where it lies more than three standard "
                     "errors and more than 0.1 from 1; optimise finds "
                     "for each light the factor that leaves the least noise, on the "
                     "pixels of strong dark current, each less the median of its "
                     "neighbours, so that stars, nebulae and gradients do not move it "
                     "(one uncertain by more than 5 % of it and 0.025 is not used: the dark is "
                     "subtracted as it is, with a warning; a dark that contains the bias "
                     "needs master_bias for this, without it the dark is subtracted "
                     "as it is); exposure_time scales by the ratio of the dark times "
                     "(DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME "
                     "is given; a dark that contains the bias needs master_bias); none "
                     "subtracts it as it is."))},
         {QStringLiteral("scale_dark"),
          flag(false, QStringLiteral("Read only without dark_scaling: true stands for "
                                     "exposure_time, false for none."))},
         {QStringLiteral("dark_optimisation_threshold"),
          number(3.0, 0.0, 10.0,
                 QStringLiteral("dark_scaling automatic and optimise measure the pixels whose "
                                "dark current "
                                "lies more than this many standard deviations above its "
                                "median."))},
         {QStringLiteral("dark_optimisation_window"),
          with(with(with(property("integer",
                                  QStringLiteral("dark_scaling automatic and optimise measure "
                                                 "the central "
                                                 "square of this side in pixels; 0 for the "
                                                 "whole frame.")),
                         "default", 0),
                    "minimum", 0),
               "maximum", 65536)},
         {QStringLiteral("overscan"),
          property("string",
                   QStringLiteral("Overscan correction: the image area as x,y,width,height, then "
                                  "for each of up to four regions source > target, separated by "
                                  "semicolons, such as \"8,0,4000,3000; 0,0,8,3000 > "
                                  "8,0,4000,3000\". The median of each source is subtracted from "
                                  "its target, then the frames are cut to the image area; masters "
                                  "of the image area's size count as corrected. Empty or absent "
                                  "for none."))},
         {QStringLiteral("flat_normalisation"),
          choice(normalisations, normalisations.front(),
                 QStringLiteral("How the flat is scaled to a mean of 1: per channel, per CFA "
                                "colour (red, green, blue of a Bayer pattern) or per CFA site "
                                "(the four places of the 2 x 2 cell); automatic chooses by the "
                                "flat's header."))},
         {QStringLiteral("flat_trim"),
          with(number(0.05, 0.0, 0.5,
                      QStringLiteral("Share of the flat's samples left out at each end before "
                                     "its mean is taken; below 0.5.")),
               "exclusiveMaximum", 0.5)},
         {QStringLiteral("minimum_flat"),
          with(number(0.005, 0.0, 1.0,
                      QStringLiteral("Samples where the scaled flat is below this become NaN; "
                                     "above 0.")),
               "exclusiveMinimum", 0.0)},
         {QStringLiteral("input_pedestal"),
          choice(inputs, inputs[1],
                 QStringLiteral("Where the pedestal subtracted from every light and master "
                                "comes from: none, the header keyword input_pedestal_keyword, "
                                "or input_pedestal_value."))},
         {QStringLiteral("input_pedestal_keyword"),
          with(path(QStringLiteral("The keyword of input_pedestal keyword.")), "default",
               QStringLiteral("PEDESTAL"))},
         {QStringLiteral("input_pedestal_value"),
          number(0.0, 0.0, pedestal_data_numbers,
                 QStringLiteral("Input pedestal in data numbers of 16 bits, with "
                                "input_pedestal literal."))},
         {QStringLiteral("output_pedestal_mode"),
          choice(outputs, outputs.front(),
                 QStringLiteral("literal adds output_pedestal to every result; automatic the "
                                "least whole number of data numbers (at most 1000) that leaves "
                                "at most automatic_pedestal_limit of a frame below 0."))},
         {QStringLiteral("output_pedestal"),
          number(0.0, 0.0, pedestal_data_numbers,
                 QStringLiteral("Output pedestal in data numbers of 16 bits, recorded as "
                                "PEDESTAL."))},
         {QStringLiteral("automatic_pedestal_limit"),
          number(1e-4, 0.0, 0.05,
                 QStringLiteral("Share of the samples the automatic output pedestal may leave "
                                "below 0."))},
         {QStringLiteral("clip"),
          flag(true, QStringLiteral("Limit the results to 0..1 also in float32; false keeps "
                                    "values below 0 and above 1."))},
         {QStringLiteral("detect_data_numbers"),
          flag(true, QStringLiteral("Take inputs whose samples are in data numbers (0..65535) "
                                    "back to 0..1, and a master dark on the scale of another "
                                    "bit depth to that of the lights."))},
         {QStringLiteral("skip_empty_frames"),
          flag(true, QStringLiteral("Skip lights whose samples all have one value; no result "
                                    "is written for them."))},
         {QStringLiteral("measure_noise"),
          flag(true, QStringLiteral("Measure the noise of each channel of every result "
                                    "(NOISE00, NOISE01, ...)."))},
         {QStringLiteral("detect_defects"),
          flag(false, QStringLiteral("Find and replace hot and cold pixels in each result."))},
         {QStringLiteral("series_defects"),
          flag(false, QStringLiteral("Find the defects that recur in the lights (at least 8): "
                                     "each light is calibrated once more before, and the "
                                     "pixels that stand out at the same place in nine of ten "
                                     "of the lights with a value there are replaced in every "
                                     "light. In raw colour data a hot pixel brighter than "
                                     "hot_sigma in a light is kept."))},
         {QStringLiteral("cosmetic_correction"),
          with(object_schema(merged(
                   QJsonObject{{QStringLiteral("from_master_dark"),
                                flag(false, QStringLiteral("Take the hot and cold pixels and "
                                                           "defective columns of master_dark, "
                                                           "as the calibration loaded it."))}},
                   cosmetic_option_properties())),
               "description",
               QStringLiteral("The work of cosmetic_correct_frames within the calibration, with "
                              "its options and defaults (from_master_dark in place of "
                              "master_dark): after the bias, dark, flat and a literal output "
                              "pedestal, before an automatic pedestal, the noise and clip. Takes "
                              "the place of defect_map, detect_defects and series_defects."))},
         {QStringLiteral("suffix"),
          with(path(QStringLiteral("Added to each light's name for its result.")), "default",
               QStringLiteral("_calibrated"))},
         {QStringLiteral("format"),
          choice({QStringLiteral("input"), QStringLiteral("fits"), QStringLiteral("xisf")},
                 QStringLiteral("input"),
                 QStringLiteral("File format of the results; input: FITS or XISF as the "
                                "light is."))},
         {QStringLiteral("sample_format"),
          choice({QStringLiteral("float32"), QStringLiteral("uint16"), QStringLiteral("uint32")},
                 QStringLiteral("float32"),
                 QStringLiteral("float32 keeps values below 0 and above 1; the integer formats "
                                "cut them, so use an output pedestal with them. A frame whose "
                                "result had samples cut holds sample_range (kind stored), as "
                                "save_image returns it."))},
         {QStringLiteral("existing"),
          choice({QStringLiteral("fail"), QStringLiteral("replace"), QStringLiteral("skip")},
                 QStringLiteral("fail"),
                 QStringLiteral("What becomes of a light whose result exists: fail, replace "
                                "the result, or skip the light and keep the result (status "
                                "kept). A light is never replaced."))},
         {QStringLiteral("overwrite"),
          flag(false, QStringLiteral("Read only without existing: true stands for replace, "
                                     "false for fail."))},
         {QStringLiteral("stop_on_error"),
          flag(false, QStringLiteral("Stop at the first light that fails."))}},
        {QStringLiteral("lights"), QStringLiteral("folder")});
    return tool(
        QStringLiteral("calibrate_frames"), QStringLiteral("Calibrate light frames"),
        QStringLiteral(
            "Calibrates light frame files with master bias, dark, flat and flat-dark files, as "
            "the Calibration window does: each light has its pedestal, the bias and the dark "
            "current subtracted and is divided by the flat scaled to a mean of 1; an output "
            "pedestal can be added. Writes one result per light into folder, named after the light "
            "with the suffix; the open images are not touched. Returns a report per frame: "
            "status "
            "(calibrated, failed, skipped, kept, not_started), output, error, dark_scale (null "
            "without "
            "a dark), dark_scale_error (the standard error of an optimised factor, also of one "
            "too uncertain to use; null otherwise), dark_fits (with dark_scaling automatic: "
            "whether the dark was taken as fitting the light; null otherwise), "
            "measured_dark_scale and measured_dark_scale_error (with automatic and a dark that "
            "fits: the factor measured but not applied; null otherwise), input_pedestal and "
            "output_pedestal in data "
            "numbers, noise per channel, "
            "warnings (such as a bias subtracted twice, an empty frame, a missing keyword, "
            "another size, binning or CFA pattern than the masters, samples in data numbers), "
            "the counts of the defects replaced with star_width as for cosmetic_correct_frames, "
            "and the warnings about the masters; with "
            "cosmetic_correction also the counts of its sources; with a series what it found "
            "(series: frames, judged, hot, cold, star_width, text). Takes seconds per frame.") +
            mcp_credits_text(cosmetic_correction_credits()),
        schema, annotations(QStringLiteral("Calibrate light frames"), false, true));
}

/// The sharpest stars kept in a frame and how they were chosen (StarWidth).
QJsonValue star_width_json(const StarWidth& width) {
    if (width.source == StarWidthSource::none) {
        return QJsonValue(QJsonValue::Null);
    }
    return QJsonObject{
        {QStringLiteral("fwhm"), width.fwhm},
        {QStringLiteral("source"), to_qstring(star_width_source_identifier(width.source))},
        {QStringLiteral("measured"),
         std::isfinite(width.measured) ? QJsonValue(width.measured) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("stars"), static_cast<qint64>(width.stars)},
        {QStringLiteral("text"), to_qstring(star_width_text(width))}};
}

/// What a series found (SeriesDefectReport); null without a series.
QJsonValue series_json(const std::optional<SeriesDefectReport>& series) {
    if (!series) {
        return QJsonValue(QJsonValue::Null);
    }
    return QJsonObject{{QStringLiteral("frames"), static_cast<qint64>(series->frames)},
                       {QStringLiteral("judged"), series->judged},
                       {QStringLiteral("hot"), static_cast<qint64>(series->hot)},
                       {QStringLiteral("cold"), static_cast<qint64>(series->cold)},
                       {QStringLiteral("star_width"), series->judged
                                                          ? star_width_json(series->star_width)
                                                          : QJsonValue(QJsonValue::Null)},
                       {QStringLiteral("text"), to_qstring(series_defects_text(*series))}};
}

/// What calibrate_frames did, for its result.
QJsonObject calibration_report_json(const CalibrationReport& report, SampleFormat sample_format) {
    const auto strings = [](const std::vector<std::string>& texts) {
        QJsonArray array;
        for (const std::string& text : texts) {
            array.append(to_qstring(text));
        }
        return array;
    };
    const auto numbers = [](const std::vector<double>& values) {
        QJsonArray array;
        for (const double value : values) {
            array.append(std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null));
        }
        return array;
    };
    const auto path_text = [](const std::filesystem::path& path) {
        return path.empty() ? QJsonValue(QJsonValue::Null)
                            : QJsonValue(QDir::toNativeSeparators(
                                  QString::fromStdU16String(path.u16string())));
    };
    QJsonArray frames;
    for (const CalibratedFrame& frame : report.frames) {
        const FrameCalibration& done = frame.calibration;
        QJsonObject entry{
            {QStringLiteral("input"), path_text(frame.input)},
            {QStringLiteral("output"), frame.status == CalibratedFrame::Status::calibrated
                                           ? path_text(frame.output)
                                           : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("status"), calibration::status_identifier(frame.status)},
            {QStringLiteral("warnings"), strings(done.warnings)}};
        if (!frame.error.empty()) {
            entry.insert(QStringLiteral("error"), to_qstring(frame.error));
        }
        if (frame.status == CalibratedFrame::Status::calibrated) {
            entry.insert(QStringLiteral("dark_scale"), std::isfinite(done.dark_scale)
                                                           ? QJsonValue(done.dark_scale)
                                                           : QJsonValue(QJsonValue::Null));
            entry.insert(QStringLiteral("dark_scale_error"), std::isfinite(done.dark_scale_error)
                                                                 ? QJsonValue(done.dark_scale_error)
                                                                 : QJsonValue(QJsonValue::Null));
            entry.insert(QStringLiteral("dark_fits"), done.dark_fits
                                                          ? QJsonValue(*done.dark_fits)
                                                          : QJsonValue(QJsonValue::Null));
            entry.insert(QStringLiteral("measured_dark_scale"),
                         std::isfinite(done.measured_dark_scale)
                             ? QJsonValue(done.measured_dark_scale)
                             : QJsonValue(QJsonValue::Null));
            entry.insert(QStringLiteral("measured_dark_scale_error"),
                         std::isfinite(done.measured_dark_scale_error)
                             ? QJsonValue(done.measured_dark_scale_error)
                             : QJsonValue(QJsonValue::Null));
            entry.insert(QStringLiteral("input_pedestal"), done.input_pedestal);
            entry.insert(QStringLiteral("output_pedestal"), done.output_pedestal);
            entry.insert(QStringLiteral("data_number_scale"), done.data_number_scale);
            entry.insert(QStringLiteral("noise"), numbers(done.noise));
            entry.insert(QStringLiteral("samples_without_flat"),
                         static_cast<qint64>(done.samples_without_flat));
            entry.insert(QStringLiteral("samples_below_zero"),
                         static_cast<qint64>(done.samples_below_zero));
            entry.insert(QStringLiteral("cfa_pattern"),
                         done.cfa_pattern ? QJsonValue(to_qstring(done.cfa_pattern->text()))
                                          : QJsonValue(QJsonValue::Null));
            const DefectCorrection& defects = done.defects;
            entry.insert(
                QStringLiteral("defects"),
                QJsonObject{
                    {QStringLiteral("hot"), static_cast<qint64>(defects.hot)},
                    {QStringLiteral("cold"), static_cast<qint64>(defects.cold)},
                    {QStringLiteral("from_sources"), static_cast<qint64>(defects.from_map)},
                    {QStringLiteral("found"), static_cast<qint64>(defects.found)},
                    {QStringLiteral("replaced"), static_cast<qint64>(defects.replaced)},
                    {QStringLiteral("kept_in_stars"), static_cast<qint64>(defects.kept_in_stars)},
                    {QStringLiteral("without_neighbours"),
                     static_cast<qint64>(defects.without_neighbours)},
                    {QStringLiteral("star_width"), star_width_json(defects.star_width)}});
            if (const QJsonObject range =
                    stored_range_json({frame.output}, sample_format, frame.limited);
                !range.isEmpty()) {
                entry.insert(QStringLiteral("sample_range"), range);
            }
        }
        frames.append(entry);
    }
    return QJsonObject{
        {QStringLiteral("calibrated"), static_cast<qint64>(report.calibrated)},
        {QStringLiteral("failed"), static_cast<qint64>(report.failed)},
        {QStringLiteral("skipped"), static_cast<qint64>(report.skipped)},
        {QStringLiteral("kept"), static_cast<qint64>(report.kept)},
        {QStringLiteral("dark_includes_bias"), report.dark_includes_bias},
        {QStringLiteral("dark_bias_evidence"),
         to_qstring(dark_bias_evidence_identifier(report.dark_bias_evidence))},
        {QStringLiteral("flat_normalisation"),
         to_qstring(flat_normalisation_identifier(report.flat_normalisation))},
        {QStringLiteral("flat_means"), numbers(report.flat_means)},
        {QStringLiteral("cosmetic_sources"),
         report.cosmetic_sources
             ? QJsonValue(QJsonObject{{QStringLiteral("dark_hot"),
                                       static_cast<qint64>(report.cosmetic_sources->dark_hot)},
                                      {QStringLiteral("dark_cold"),
                                       static_cast<qint64>(report.cosmetic_sources->dark_cold)},
                                      {QStringLiteral("dark_columns"),
                                       static_cast<qint64>(report.cosmetic_sources->dark_columns)},
                                      {QStringLiteral("from_map"),
                                       static_cast<qint64>(report.cosmetic_sources->from_map)},
                                      {QStringLiteral("listed"),
                                       static_cast<qint64>(report.cosmetic_sources->listed)}})
             : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("series"), series_json(report.series)},
        {QStringLiteral("warnings"), strings(report.warnings)},
        {QStringLiteral("frames"), frames}};
}

// --- Local normalisation ------------------------------------------------------------------------

/// The most frames of one normalise_frames call.
constexpr qint64 most_normalised_frames = 100000;

QJsonObject normalise_frames_definition() {
    const LocalNormalisationOptions defaults;
    const auto described = [](QJsonObject object, const QString& description) {
        object.insert(QStringLiteral("description"), description);
        return object;
    };
    const auto real = [&](double minimum, double maximum, double fallback,
                          const QString& description) {
        return described(QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                                     {QStringLiteral("minimum"), minimum},
                                     {QStringLiteral("maximum"), maximum},
                                     {QStringLiteral("default"), fallback}},
                         description);
    };
    const auto whole = [&](qint64 minimum, qint64 maximum, std::size_t fallback,
                           const QString& description) {
        return described(QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                     {QStringLiteral("minimum"), minimum},
                                     {QStringLiteral("maximum"), maximum},
                                     {QStringLiteral("default"), static_cast<qint64>(fallback)}},
                         description);
    };
    const auto flag = [&](bool fallback, const QString& description) {
        return described(QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                                     {QStringLiteral("default"), fallback}},
                         description);
    };
    const auto text = [&](const QString& description) {
        return described(QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                     {QStringLiteral("minLength"), 1}},
                         description);
    };
    QJsonArray criteria;
    for (const std::string_view identifier : reference_criterion_identifiers()) {
        criteria.append(to_qstring(identifier));
    }
    QJsonArray unmeasured;
    for (const std::string_view identifier : unmeasured_scale_identifiers()) {
        unmeasured.append(to_qstring(identifier));
    }
    const QJsonObject schema = object_schema(
        {{QStringLiteral("frames"),
          described(QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                {QStringLiteral("items"),
                                 QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}},
                                {QStringLiteral("minItems"), 1},
                                {QStringLiteral("maxItems"), most_normalised_frames}},
                    QStringLiteral("Absolute paths of the registered frames, all of one size."))},
         {QStringLiteral("folder"),
          text(QStringLiteral("Absolute path of the folder the data files (and normalised "
                              "frames) go to; made if missing."))},
         {QStringLiteral("scale"),
          real(32.0, 8192.0, defaults.scale,
               QStringLiteral("Pixels: structures larger than this follow the reference, "
                              "smaller ones stay for the rejection. Taken to the nearest of "
                              "32, 48, 64, 96, ..., 6144, 8192."))},
         {QStringLiteral("samples_per_scale"),
          whole(1, 32, defaults.samples_per_scale,
                QStringLiteral("Nodes of the background model per scale length."))},
         {QStringLiteral("match_brightness"),
          flag(true, QStringLiteral("Measure the brightness scale k from the stars; false "
                                    "keeps k at 1."))},
         {QStringLiteral("outlier_rejection"),
          flag(true, QStringLiteral("Leave structures out of the frame's background that the "
                                    "reference does not show (satellite trails, planes)."))},
         {QStringLiteral("frame_threshold"),
          real(0.5, 50.0, defaults.frame_threshold,
               QStringLiteral("Noise widths above the frame's background for an outlier."))},
         {QStringLiteral("reference_threshold"),
          real(0.5, 50.0, defaults.reference_threshold,
               QStringLiteral("Below this many noise widths above its own background the "
                              "reference shows nothing there."))},
         {QStringLiteral("lowest_usable"),
          real(0.0, 1.0, defaults.lowest_usable,
               QStringLiteral("Samples at or below this take no part."))},
         {QStringLiteral("highest_usable"),
          real(0.0, 1.0, defaults.highest_usable,
               QStringLiteral("Samples at or above this take no part."))},
         {QStringLiteral("hot_pixel_radius"),
          whole(0, 4, defaults.hot_pixel_radius,
                QStringLiteral(
                    "Median radius for suppressing hot pixels before outlier detection."))},
         {QStringLiteral("fill_spacing"),
          whole(8, 64, defaults.fill_spacing,
                QStringLiteral("Pixels between the samples of the background."))},
         {QStringLiteral("faintest_star_snr"),
          real(1.0, 1000.0, defaults.faintest_star_snr,
               QStringLiteral("Signal to noise ratio a star needs in both images to count "
                              "for k."))},
         {QStringLiteral("rejection_limit"),
          real(0.01, 1.0, defaults.rejection_limit,
               QStringLiteral("Limit of the robust Chauvenet rejection of the flux "
                              "ratios."))},
         {QStringLiteral("growth"),
          real(0.55, 2.7, defaults.stars.growth,
               QStringLiteral("Aperture of the photometry in half widths at a tenth of the "
                              "maximum; k is corrected for the light outside it, measured on "
                              "single stars in 2.5 FWHM."))},
         {QStringLiteral("most_stars"),
          whole(1, 1000000, defaults.stars.most_stars,
                QStringLiteral("At most this many of the brightest stars."))},
         {QStringLiteral("saturation_level"),
          real(0.01, 1.0, defaults.stars.saturation_level,
               QStringLiteral("Stars with a pixel above this share of the brightest sample "
                              "do not count."))},
         {QStringLiteral("least_stars"),
          whole(3, 1000, defaults.least_stars, QStringLiteral("Star ratios a frame needs for k."))},
         {QStringLiteral("unmeasured_scale"),
          described(QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                {QStringLiteral("enum"), unmeasured},
                                {QStringLiteral("default"), QStringLiteral("skip")}},
                    QStringLiteral("A frame without k: skip writes no data, mark_invalid "
                                   "writes data that integration leaves out, offsets_only "
                                   "uses k = 1."))},
         {QStringLiteral("reference"),
          text(QStringLiteral("best_frames (default): an integration of the best frames by "
                              "reference_criterion; best_frame: the best frame; or the "
                              "absolute path of an image of the frames' size."))},
         {QStringLiteral("reference_frames"),
          whole(3, 1000, defaults.reference_frames,
                QStringLiteral("At most this many frames in the reference of best_frames."))},
         {QStringLiteral("reference_criterion"),
          described(QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                {QStringLiteral("enum"), criteria},
                                {QStringLiteral("default"), QStringLiteral("star_signal")}},
                    QStringLiteral("How the frames are ranked for best_frames and best_frame: "
                                   "star_signal (the light of the stars and how concentrated "
                                   "it is, against the noise and the background), "
                                   "psf_signal_weight (the PSF signal weight of "
                                   "integrate_frames' weights; slower) or stars (the number "
                                   "of stars)."))},
         {QStringLiteral("reference_output"),
          text(QStringLiteral("Absolute path (.fits or .xisf) to save the reference used."))},
         {QStringLiteral("normalised_frames"),
          flag(false, QStringLiteral("Also write each frame normalised."))},
         {QStringLiteral("normalised_suffix"),
          described(QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                {QStringLiteral("minLength"), 1},
                                {QStringLiteral("default"), QStringLiteral("_n")}},
                    QStringLiteral("Suffix of the normalised frames' names."))},
         {QStringLiteral("truncate"),
          flag(true, QStringLiteral("Limit normalised frames to 0 to 1."))},
         {QStringLiteral("overwrite"),
          flag(false, QStringLiteral("Replace existing data files; without it a frame whose "
                                     "file exists fails. A frame is never replaced."))}},
        {QStringLiteral("frames"), QStringLiteral("folder")});
    return tool(
        QStringLiteral("normalise_frames"), QStringLiteral("Normalise frames locally"),
        QStringLiteral(
            "Normalises registered frame files locally, as the Local Normalisation window does: "
            "for each frame and channel a map v' = k(x, y) (v - C) + B(x, y) that brings it to "
            "a reference pixel by pixel. k comes from the fluxes of the stars both show, as a "
            "plane over the frame where they change across it (a gradient of transparency); B, "
            "a smooth surface, matches the frame's structures larger than scale pixels "
            "(gradients of the sky) to the reference's. Writes one data file <name>.sbnorm per "
            "frame into folder, for integrate_frames with local_normalisation; the open images "
            "are not touched. Returns the reference and per frame: status (normalised, invalid, "
            "failed), message, weight (the measure of reference_criterion, 1 for the best), "
            "brightness (k at the middle of the frame per channel), brightness_change (how much k "
            "changes across the frame, "
            "corner to corner, as a share of k; 0 where it is the same everywhere), stars, "
            "aperture_correction (the factor for the stars' light outside the aperture, null "
            "where it was not measured) and aperture_corrected (whether k holds it), the "
            "offsets' range, the share of outliers, data_file and warnings. The reference of "
            "best_frames is combined on the device chosen in Starbench's Device menu (device, "
            "device_rows, device_note), with the same data, bit for bit, as on the CPU. Takes "
            "seconds per "
            "frame."),
        schema, annotations(QStringLiteral("Normalise frames locally"), false, true));
}

/// What normalise_frames did, for its result.
QJsonObject normalisation_report_json(const LocalNormalisationReport& report) {
    const auto numbers = [](const auto& values) {
        QJsonArray array;
        for (const auto value : values) {
            const double number = static_cast<double>(value);
            array.append(std::isfinite(number) ? QJsonValue(number) : QJsonValue(QJsonValue::Null));
        }
        return array;
    };
    const auto strings = [](const std::vector<std::string>& texts) {
        QJsonArray array;
        for (const std::string& line : texts) {
            array.append(to_qstring(line));
        }
        return array;
    };
    const auto path_value = [](const std::filesystem::path& path) {
        return path.empty() ? QJsonValue(QJsonValue::Null)
                            : QJsonValue(QDir::toNativeSeparators(
                                  QString::fromStdU16String(path.u16string())));
    };
    QJsonArray frames;
    for (const NormalisedFrame& frame : report.frames) {
        QJsonObject entry{
            {QStringLiteral("path"), path_value(frame.path)},
            {QStringLiteral("status"),
             QLatin1String(frame.status == NormalisationStatus::normalised ? "normalised"
                           : frame.status == NormalisationStatus::invalid  ? "invalid"
                                                                           : "failed")},
            {QStringLiteral("weight"),
             std::isfinite(frame.weight) ? QJsonValue(frame.weight) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("brightness"), numbers(frame.brightness)},
            {QStringLiteral("brightness_change"), numbers(frame.brightness_change)},
            {QStringLiteral("stars"), numbers(frame.stars)},
            {QStringLiteral("aperture_correction"), numbers(frame.aperture_correction)},
            {QStringLiteral("aperture_corrected"),
             [&frame] {
                 QJsonArray array;
                 for (const bool corrected : frame.aperture_corrected) {
                     array.append(corrected);
                 }
                 return array;
             }()},
            {QStringLiteral("offset_low"), numbers(frame.offset_low)},
            {QStringLiteral("offset_high"), numbers(frame.offset_high)},
            {QStringLiteral("outliers"), numbers(frame.outliers)},
            {QStringLiteral("data_file"), path_value(frame.data_file)},
            {QStringLiteral("normalised_file"), path_value(frame.normalised_file)},
            {QStringLiteral("warnings"), strings(frame.warnings)}};
        if (!frame.message.empty()) {
            entry.insert(QStringLiteral("message"), to_qstring(frame.message));
        }
        frames.append(entry);
    }
    return QJsonObject{
        {QStringLiteral("reference"), to_qstring(report.reference)},
        {QStringLiteral("reference_file"), path_value(report.reference_file)},
        {QStringLiteral("device"), to_qstring(report.device)},
        {QStringLiteral("device_rows"), static_cast<qint64>(report.device_rows)},
        {QStringLiteral("device_note"), to_qstring(report.device_note)},
        {QStringLiteral("reference_frames"), numbers(report.reference_frames)},
        {QStringLiteral("reference_stars"), static_cast<qint64>(report.reference_stars)},
        {QStringLiteral("scale"), static_cast<qint64>(report.scale)},
        {QStringLiteral("grid"),
         QJsonArray{static_cast<qint64>(report.columns), static_cast<qint64>(report.rows)}},
        {QStringLiteral("normalised"), static_cast<qint64>(report.normalised)},
        {QStringLiteral("invalid"), static_cast<qint64>(report.invalid)},
        {QStringLiteral("failed"), static_cast<qint64>(report.failed)},
        {QStringLiteral("warnings"), strings(report.warnings)},
        {QStringLiteral("frames"), frames}};
}

// --- Cosmetic correction and debayering ---------------------------------------------------------

QJsonObject schema_property(const char* type, const QString& description) {
    return QJsonObject{{QStringLiteral("type"), QLatin1String(type)},
                       {QStringLiteral("description"), description}};
}

QJsonObject schema_with(QJsonObject object, const char* key, const QJsonValue& value) {
    object.insert(QLatin1String(key), value);
    return object;
}

QJsonObject schema_path(const QString& description) {
    return schema_with(schema_property("string", description), "minLength", 1);
}

QJsonObject schema_flag(bool value, const QString& description) {
    return schema_with(schema_property("boolean", description), "default", value);
}

QJsonObject schema_number(double value, double minimum, double maximum,
                          const QString& description) {
    return schema_with(
        schema_with(schema_with(schema_property("number", description), "default", value),
                    "minimum", minimum),
        "maximum", maximum);
}

QJsonObject schema_choice(const QStringList& options, const QString& value,
                          const QString& description) {
    return schema_with(schema_with(schema_property("string", description), "enum",
                                   QJsonArray::fromStringList(options)),
                       "default", value);
}

/// The properties both frame tools share: the frames, the folder and how the results are written.
QJsonObject frame_batch_properties(const QString& suffix) {
    return QJsonObject{
        {QStringLiteral("frames"),
         schema_with(
             schema_with(schema_with(schema_property("array", QStringLiteral("Absolute paths of "
                                                                             "the frames (FITS, "
                                                                             "XISF, TIFF or "
                                                                             "camera raw).")),
                                     "items",
                                     QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                                 {QStringLiteral("minLength"), 1}}),
                         "minItems", 1),
             "maxItems", most_frames)},
        {QStringLiteral("folder"),
         schema_path(QStringLiteral("Absolute path of the folder for the results; made if it "
                                    "does not exist."))},
        {QStringLiteral("suffix"),
         schema_with(schema_path(QStringLiteral("Added to each frame's name for its result.")),
                     "default", suffix)},
        {QStringLiteral("format"),
         schema_choice({QStringLiteral("input"), QStringLiteral("fits"), QStringLiteral("xisf")},
                       QStringLiteral("input"),
                       QStringLiteral("File format of the results; input: FITS or XISF as the "
                                      "frame is."))},
        {QStringLiteral("sample_format"),
         schema_choice(
             {QStringLiteral("float32"), QStringLiteral("uint16"), QStringLiteral("uint32")},
             QStringLiteral("float32"),
             QStringLiteral("float32 keeps values below 0 and above 1; the integer "
                            "formats cut them, and a frame whose files had samples cut holds "
                            "sample_range (kind stored), as save_image returns it."))},
        {QStringLiteral("overwrite"),
         schema_flag(false, QStringLiteral("Replace existing results; without it a frame whose "
                                           "result exists fails. A frame is never replaced."))},
        {QStringLiteral("stop_on_error"),
         schema_flag(false, QStringLiteral("Stop at the first frame that fails."))}};
}

QJsonObject merged(QJsonObject first, const QJsonObject& second) {
    for (auto entry = second.begin(); entry != second.end(); ++entry) {
        first.insert(entry.key(), entry.value());
    }
    return first;
}

/// The settings of the line pattern of cosmetic_correct_frames.
QJsonObject line_pattern_property() {
    const QStringList lines{to_qstring(pattern_lines_identifier(PatternLines::both)),
                            to_qstring(pattern_lines_identifier(PatternLines::rows)),
                            to_qstring(pattern_lines_identifier(PatternLines::columns))};
    const LinePatternOptions defaults;
    const QJsonObject pieces = schema_with(
        schema_with(schema_with(schema_property("integer",
                                                QStringLiteral("Pieces each line is measured in, "
                                                               "for an offset that changes "
                                                               "gradually along it.")),
                                "default", static_cast<qint64>(defaults.pieces)),
                    "minimum", 1),
        "maximum", 16);
    const QJsonObject properties{
        {QStringLiteral("lines"),
         schema_choice(lines, lines.front(),
                       QStringLiteral("Which lines carry the pattern; a direction without one is "
                                      "left as it is."))},
        {QStringLiteral("partial"),
         schema_flag(defaults.partial, QStringLiteral("Also find lines whose offset changes part "
                                                      "way and correct each part."))},
        {QStringLiteral("partial_limit"),
         schema_number(defaults.partial_limit, 4.0, 50.0,
                       QStringLiteral("How certain such a change must be, in units of its "
                                      "uncertainty."))},
        {QStringLiteral("pieces"), pieces},
        {QStringLiteral("protection"),
         schema_number(defaults.protection, 1.5, 10.0,
                       QStringLiteral("Areas this many noise units above the smoothed "
                                      "background (twice that below) are left out of the "
                                      "measurement of their lines."))},
        {QStringLiteral("background_scale"),
         schema_number(defaults.background_scale, 16.0, 1024.0,
                       QStringLiteral("Cells of the background surface, in pixels; a pattern "
                                      "narrower than about half of it is removed."))},
        {QStringLiteral("per_colour"),
         schema_flag(defaults.per_cfa_place,
                     QStringLiteral("Measure each colour of a frame with BAYERPAT on its "
                                    "own."))}};
    return schema_with(
        schema_with(
            schema_property("object", QStringLiteral("Remove the line pattern after the defects: "
                                                     "an offset of each row and column (banding) "
                                                     "and lines that are offset part way, measured "
                                                     "on the sky background; {} for the defaults. "
                                                     "The noise keywords are measured again.")),
            "properties", properties),
        "additionalProperties", false);
}

QJsonObject cosmetic_correct_frames_definition() {
    const QJsonObject own = merged(
        QJsonObject{{QStringLiteral("master_dark"),
                     schema_path(QStringLiteral("Absolute path of a master dark whose hot and "
                                                "cold pixels and defective columns are "
                                                "replaced."))},
                    {QStringLiteral("line_pattern"), line_pattern_property()}},
        cosmetic_option_properties());
    return tool(
        QStringLiteral("cosmetic_correct_frames"), QStringLiteral("Correct defective pixels"),
        QStringLiteral(
            "Replaces the defective pixels of frame files (hot, cold and dead pixels, defective "
            "columns and rows) by the median of their neighbours, as the Cosmetic Correction "
            "window does: the defects come from a master dark, a defect map, a defect list and "
            "detection in each frame; with line_pattern it also removes the banding of each "
            "frame. Use it on calibrated frames, before debayer_frames. Writes one result per "
            "frame into folder, named after the frame with the suffix; the open images are not "
            "touched. Returns the counts of the sources (dark_hot, dark_cold, dark_columns, "
            "from_map, listed), what the series found (series: frames, judged, hot, cold, "
            "star_width, text; null with series false) and per frame: status (corrected, failed, "
            "not_started), output, error, the counts of the samples replaced with star_width "
            "(the sharpest stars kept: fwhm, source given, measured, too_few_stars or "
            "raw_colour, the stars' measured width, their number and a text), warnings and, with "
            "line_pattern, what was found of it. Refuses a call with detect false and none of "
            "master_dark, defect_map, defect_list and line_pattern: there is nothing to correct "
            "then. Takes about a second per frame, twice that with the series.") +
            mcp_credits_text(cosmetic_correction_credits()),
        object_schema(merged(frame_batch_properties(QStringLiteral("_cc")), own),
                      {QStringLiteral("frames"), QStringLiteral("folder")}),
        annotations(QStringLiteral("Correct defective pixels"), false, true));
}

/// The options of a cosmetic correction but its master dark, for cosmetic_correct_frames and
/// for calibrate_frames' cosmetic_correction.
QJsonObject cosmetic_option_properties() {
    const QStringList neighbours{
        to_qstring(defect_neighbours_identifier(DefectNeighbours::automatic)),
        to_qstring(defect_neighbours_identifier(DefectNeighbours::adjacent)),
        to_qstring(defect_neighbours_identifier(DefectNeighbours::cfa))};
    return QJsonObject{
        {QStringLiteral("dark_hot_sigma"),
         schema_number(20.0, 0.0, 1000.0,
                       QStringLiteral("Pixels of the dark this many noise units above the median "
                                      "of their neighbours are hot; 0 leaves the test out."))},
        {QStringLiteral("dark_cold_sigma"),
         schema_number(20.0, 0.0, 1000.0,
                       QStringLiteral("Pixels of the dark this many noise units below it are "
                                      "cold; 0 leaves the test out."))},
        {QStringLiteral("dark_hot_level"),
         schema_with(
             schema_property("number", QStringLiteral("Every sample of the dark above this level "
                                                      "(0 to 1) is hot as well.")),
             "exclusiveMinimum", 0.0)},
        {QStringLiteral("dark_column_sigma"),
         schema_number(5.0, 0.0, 1000.0,
                       QStringLiteral("Columns of the dark this many robust deviations from the "
                                      "others are defective in their whole height; 0: none."))},
        {QStringLiteral("defect_map"),
         schema_path(QStringLiteral("Absolute path of a defect map of the frames' size."))},
        {QStringLiteral("defect_list"),
         schema_path(QStringLiteral("Absolute path of a text file with one defect per line: "
                                    "'pixel X Y', 'column X', 'column X FIRST LAST', 'row Y' or "
                                    "'row Y FIRST LAST', counted from 0 at the top left."))},
        {QStringLiteral("detect"),
         schema_flag(true, QStringLiteral("Find hot and cold pixels in each frame itself."))},
        {QStringLiteral("series"),
         schema_flag(true, QStringLiteral("Find the defects that recur in the frames: the "
                                          "frames are read once more before, averaged each "
                                          "against its noise, and the pixels that stand out at "
                                          "the same place in nine of ten of the frames with "
                                          "a value there, judged with hot_sigma, cold_sigma, "
                                          "star_fwhm and cfa_star_test, are replaced in every "
                                          "frame. Faint hot pixels that one frame cannot tell "
                                          "from a star; in raw colour data one brighter than "
                                          "hot_sigma in a frame, or one the other colours may "
                                          "carry, is kept. Needs at least 8 frames; with fewer it "
                                          "finds nothing."))},
        {QStringLiteral("hot_sigma"),
         schema_with(schema_number(5.0, 0.0, 1000.0,
                                   QStringLiteral("Found pixels are this many noise units "
                                                  "above the median of their neighbours.")),
                     "exclusiveMinimum", 0.0)},
        {QStringLiteral("cold_sigma"),
         schema_with(schema_number(5.0, 0.0, 1000.0,
                                   QStringLiteral("Found cold pixels are this many noise units "
                                                  "below it.")),
                     "exclusiveMinimum", 0.0)},
        {QStringLiteral("star_fwhm"),
         schema_number(automatic_star_fwhm, 0.0, 20.0,
                       QStringLiteral("FWHM in pixels of the sharpest stars to keep: a hot pixel "
                                      "must be sharper than such a star. 0 (the default) "
                                      "chooses it for each frame: 0.8 x the median FWHM of its "
                                      "stars along their shortest axis, at most 2; 1 with fewer "
                                      "than 10 stars; for raw colour frames, which are not "
                                      "measured, 2 with cfa_star_test and detection, else 1. "
                                      "Otherwise "
                                      "from 0.5; a value above the width the stars measure gets "
                                      "a warning."))},
        {QStringLiteral("cfa_star_test"),
         schema_flag(true, QStringLiteral("In raw colour frames, keep a pixel as part of a "
                                          "star when the pixels of the other colours next to it "
                                          "carry the star's light."))},
        {QStringLiteral("neighbours"),
         schema_choice(neighbours, neighbours.front(),
                       QStringLiteral("adjacent: the eight adjacent pixels; cfa: the eight of the "
                                      "same colour, two pixels away; automatic: cfa for a "
                                      "one-channel frame whose BAYERPAT names a Bayer "
                                      "pattern."))}};
}

QJsonObject debayer_frames_definition() {
    const auto identifier = [](std::string_view text) { return to_qstring(text); };
    const QStringList methods{identifier(debayer_method_identifier(DebayerMethod::rcd)),
                              identifier(debayer_method_identifier(DebayerMethod::vng)),
                              identifier(debayer_method_identifier(DebayerMethod::bilinear)),
                              identifier(debayer_method_identifier(DebayerMethod::superpixel))};
    const QStringList outputs{identifier(debayer_output_identifier(DebayerOutputKind::colour)),
                              identifier(debayer_output_identifier(DebayerOutputKind::channels)),
                              identifier(debayer_output_identifier(DebayerOutputKind::both))};
    const QJsonObject own{
        {QStringLiteral("method"),
         schema_choice(methods, methods.front(),
                       QStringLiteral("rcd: sharp, round stars, the fewest colour fringes; vng: "
                                      "variable number of gradients; bilinear: soft, fringes at "
                                      "stars; superpixel: each 2 x 2 cell becomes one pixel, "
                                      "half the size."))},
        {QStringLiteral("pattern"),
         schema_choice({QStringLiteral("auto"), QStringLiteral("RGGB"), QStringLiteral("BGGR"),
                        QStringLiteral("GRBG"), QStringLiteral("GBRG")},
                       QStringLiteral("auto"),
                       QStringLiteral("The Bayer pattern of the top left pixel; auto reads it "
                                      "from each frame (BAYERPAT, XBAYROFF, YBAYROFF, the row "
                                      "order, or the colour filter array of an XISF file)."))},
        {QStringLiteral("output"),
         schema_choice(outputs, outputs.front(),
                       QStringLiteral("colour: one colour image; channels: the red, green and "
                                      "blue channels as three files (_R, _G, _B); both."))},
        {QStringLiteral("measure_noise"),
         schema_flag(true, QStringLiteral("Measure the noise of each colour on its own samples "
                                          "(NOISE00 to NOISE02), and the PSF signal of the "
                                          "colour image."))}};
    return tool(
        QStringLiteral("debayer_frames"), QStringLiteral("Debayer raw colour frames"),
        QStringLiteral(
            "Makes the raw frames of a one-shot colour camera (one channel in which each pixel "
            "saw one colour of a Bayer pattern) into colour images, as the Debayer window does. "
            "Use it on calibrated and cosmetically corrected frames, before registration. Writes "
            "the results into folder, named after the frame with the suffix; the open images "
            "are not touched. Returns per frame: status (debayered, failed, not_started), "
            "outputs, error, method, pattern and where it came from (given, bayerpat, xisf), "
            "noise per colour and warnings. A frame without a pattern or with several channels "
            "fails with a message. Takes about a second per frame.") +
            mcp_credits_text(debayer_credits()),
        object_schema(merged(frame_batch_properties(QStringLiteral("_debayered")), own),
                      {QStringLiteral("frames"), QStringLiteral("folder")}),
        annotations(QStringLiteral("Debayer raw colour frames"), false, true));
}

/// Why a path is no input file that can be read, or nothing.
std::optional<QString> input_file_problem(const QString& path) {
    if (!QDir::isAbsolutePath(path)) {
        return QStringLiteral("The path must be absolute; \"%1\" is not.").arg(path);
    }
    const QFileInfo info(QDir::cleanPath(path));
    if (!info.exists()) {
        return QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(path));
    }
    if (!info.isFile() || !info.isReadable()) {
        return QStringLiteral("%1 is not a file that can be read.")
            .arg(QDir::toNativeSeparators(path));
    }
    return std::nullopt;
}

/// What both frame tools read from their arguments.
struct FrameBatch {
    std::vector<std::filesystem::path> frames;
    std::filesystem::path directory;
    QString shown_folder;
    std::string suffix;
    std::optional<FileFormat> format;
    SampleFormat sample_format = SampleFormat::float32;
    bool overwrite = false;
    bool stop_on_error = false;
};

std::optional<QString> read_frame_paths(Arguments& arguments,
                                        std::vector<std::filesystem::path>& paths) {
    const QJsonValue frames = arguments.value("frames");
    if (!frames.isArray() || frames.toArray().isEmpty() || frames.toArray().size() > most_frames) {
        return QStringLiteral("frames must be an array of 1 to %1 absolute paths.")
            .arg(most_frames);
    }
    for (const QJsonValue& value : frames.toArray()) {
        if (!value.isString()) {
            return QStringLiteral("frames must hold paths (strings), not %1.")
                .arg(json_text(value));
        }
        if (auto why = input_file_problem(value.toString())) {
            return why;
        }
        paths.push_back(to_path(QDir::cleanPath(value.toString())));
    }
    return std::nullopt;
}

/// Reads the arguments of frame_batch_properties into batch; the reason to refuse, or nothing.
std::optional<QString> read_frame_batch(Arguments& arguments, const QString& suffix,
                                        FrameBatch& batch) {
    const QString folder = arguments.string("folder", std::nullopt);
    batch.suffix = arguments.string("suffix", suffix).toStdString();
    const QString format = arguments.string("format", QStringLiteral("input"));
    const QString samples = arguments.string("sample_format", QStringLiteral("float32"));
    batch.overwrite = arguments.boolean("overwrite", false);
    batch.stop_on_error = arguments.boolean("stop_on_error", false);
    if (!arguments.ok()) {
        return arguments.error;
    }
    if (format == QStringLiteral("fits")) {
        batch.format = FileFormat::fits;
    } else if (format == QStringLiteral("xisf")) {
        batch.format = FileFormat::xisf;
    } else if (format != QStringLiteral("input")) {
        return QStringLiteral("format must be input, fits or xisf, not \"%1\".").arg(format);
    }
    if (samples == QStringLiteral("uint16")) {
        batch.sample_format = SampleFormat::uint16;
    } else if (samples == QStringLiteral("uint32")) {
        batch.sample_format = SampleFormat::uint32;
    } else if (samples != QStringLiteral("float32")) {
        return QStringLiteral("sample_format must be float32, uint16 or uint32, not \"%1\".")
            .arg(samples);
    }
    if (auto why = read_frame_paths(arguments, batch.frames))
        return why;
    if (!QDir::isAbsolutePath(folder)) {
        return QStringLiteral("The folder must be an absolute path; \"%1\" is not.").arg(folder);
    }
    const QFileInfo folder_info(QDir::cleanPath(folder));
    if (folder_info.exists() && !folder_info.isDir()) {
        return QStringLiteral("%1 exists and is not a folder.")
            .arg(QDir::toNativeSeparators(folder));
    }
    batch.directory = to_path(QDir::cleanPath(folder));
    batch.shown_folder = QDir::toNativeSeparators(QDir::cleanPath(folder));
    return std::nullopt;
}

QJsonValue report_path(const std::filesystem::path& path) {
    return path.empty()
               ? QJsonValue(QJsonValue::Null)
               : QJsonValue(QDir::toNativeSeparators(QString::fromStdU16String(path.u16string())));
}

QJsonArray report_strings(const std::vector<std::string>& texts) {
    QJsonArray array;
    for (const std::string& text : texts) {
        array.append(to_qstring(text));
    }
    return array;
}

/// What was found of the line pattern of a frame.
QJsonObject line_pattern_json(const LinePatternReport& report) {
    QJsonArray planes;
    for (const LinePatternPlane& plane : report.planes) {
        QJsonObject entry{
            {QStringLiteral("channel"), static_cast<qint64>(plane.channel)},
            {QStringLiteral("noise_before"), plane.noise_before},
            {QStringLiteral("noise_after"), plane.noise_after},
            {QStringLiteral("rows_found"), plane.rows_found},
            {QStringLiteral("columns_found"), plane.columns_found},
            {QStringLiteral("row_rms"), plane.row_rms},
            {QStringLiteral("column_rms"), plane.column_rms},
            {QStringLiteral("partial_lines"), static_cast<qint64>(plane.partial_lines)},
            {QStringLiteral("object_share"), plane.object_share}};
        if (plane.place) {
            entry.insert(QStringLiteral("place"), static_cast<qint64>(*plane.place));
        }
        planes.append(entry);
    }
    return QJsonObject{{QStringLiteral("summary"), to_qstring(line_pattern_summary(report))},
                       {QStringLiteral("changed"), report.changed()},
                       {QStringLiteral("planes"), planes},
                       {QStringLiteral("warnings"), report_strings(report.warnings)}};
}

/// What cosmetic_correct_frames did, for its result.
QJsonObject cosmetic_report_json(const CosmeticReport& report, SampleFormat sample_format) {
    QJsonArray frames;
    for (const CosmeticFrame& frame : report.frames) {
        const bool done = frame.status == CosmeticFrame::Status::corrected;
        QJsonObject entry{
            {QStringLiteral("input"), report_path(frame.input)},
            {QStringLiteral("output"),
             done ? report_path(frame.output) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("status"), done ? QStringLiteral("corrected")
                                            : (frame.status == CosmeticFrame::Status::failed
                                                   ? QStringLiteral("failed")
                                                   : QStringLiteral("not_started"))}};
        if (!frame.error.empty()) {
            entry.insert(QStringLiteral("error"), to_qstring(frame.error));
        }
        if (done) {
            const DefectCorrection& defects = frame.correction.defects;
            entry.insert(
                QStringLiteral("defects"),
                QJsonObject{
                    {QStringLiteral("hot"), static_cast<qint64>(defects.hot)},
                    {QStringLiteral("cold"), static_cast<qint64>(defects.cold)},
                    {QStringLiteral("from_sources"), static_cast<qint64>(defects.from_map)},
                    {QStringLiteral("found"), static_cast<qint64>(defects.found)},
                    {QStringLiteral("replaced"), static_cast<qint64>(defects.replaced)},
                    {QStringLiteral("kept_in_stars"), static_cast<qint64>(defects.kept_in_stars)},
                    {QStringLiteral("without_neighbours"),
                     static_cast<qint64>(defects.without_neighbours)},
                    {QStringLiteral("star_width"), star_width_json(defects.star_width)}});
            if (!defects.star_width.warning.empty()) {
                entry.insert(QStringLiteral("warnings"),
                             QJsonArray{to_qstring(defects.star_width.warning)});
            }
            if (const auto& lines = frame.correction.line_pattern) {
                entry.insert(QStringLiteral("line_pattern"), line_pattern_json(*lines));
            }
            if (const QJsonObject range =
                    stored_range_json({frame.output}, sample_format, frame.limited);
                !range.isEmpty()) {
                entry.insert(QStringLiteral("sample_range"), range);
            }
        }
        frames.append(entry);
    }
    const CosmeticDefects& sources = report.sources;
    return QJsonObject{
        {QStringLiteral("corrected"), static_cast<qint64>(report.corrected)},
        {QStringLiteral("failed"), static_cast<qint64>(report.failed)},
        {QStringLiteral("sources"),
         QJsonObject{{QStringLiteral("dark_hot"), static_cast<qint64>(sources.dark_hot)},
                     {QStringLiteral("dark_cold"), static_cast<qint64>(sources.dark_cold)},
                     {QStringLiteral("dark_columns"), static_cast<qint64>(sources.dark_columns)},
                     {QStringLiteral("from_map"), static_cast<qint64>(sources.from_map)},
                     {QStringLiteral("listed"), static_cast<qint64>(sources.listed)}}},
        {QStringLiteral("series"), series_json(report.series)},
        {QStringLiteral("warnings"), report_strings(sources.warnings)},
        {QStringLiteral("frames"), frames}};
}

/// What debayer_frames did, for its result.
QJsonObject debayer_report_json(const DebayerReport& report, SampleFormat sample_format) {
    QJsonArray frames;
    for (const DebayeredFrame& frame : report.frames) {
        const bool done = frame.status == DebayeredFrame::Status::debayered;
        // The files written, also those of a frame whose later file failed.
        QJsonArray outputs;
        for (const std::filesystem::path& output : frame.outputs) {
            outputs.append(report_path(output));
        }
        QJsonObject entry{
            {QStringLiteral("input"), report_path(frame.input)},
            {QStringLiteral("outputs"), outputs},
            {QStringLiteral("status"), done ? QStringLiteral("debayered")
                                            : (frame.status == DebayeredFrame::Status::failed
                                                   ? QStringLiteral("failed")
                                                   : QStringLiteral("not_started"))},
            {QStringLiteral("warnings"), report_strings(frame.debayering.warnings)}};
        if (!frame.error.empty()) {
            entry.insert(QStringLiteral("error"), to_qstring(frame.error));
        }
        if (done) {
            const Debayering& debayering = frame.debayering;
            entry.insert(QStringLiteral("method"),
                         to_qstring(debayer_method_identifier(debayering.method)));
            entry.insert(QStringLiteral("pattern"), to_qstring(debayering.pattern.text()));
            const auto source = debayering.pattern_source;
            entry.insert(QStringLiteral("pattern_source"),
                         source == Debayering::PatternSource::given
                             ? QStringLiteral("given")
                             : (source == Debayering::PatternSource::xisf
                                    ? QStringLiteral("xisf")
                                    : QStringLiteral("bayerpat")));
            QJsonArray noise;
            for (const double value : debayering.noise) {
                noise.append(std::isfinite(value) ? QJsonValue(value)
                                                  : QJsonValue(QJsonValue::Null));
            }
            entry.insert(QStringLiteral("noise"), noise);
            entry.insert(QStringLiteral("non_finite_samples"),
                         static_cast<qint64>(debayering.non_finite));
        }
        if (const QJsonObject range =
                stored_range_json(frame.outputs, sample_format, frame.limited);
            !range.isEmpty()) {
            entry.insert(QStringLiteral("sample_range"), range);
        }
        frames.append(entry);
    }
    return QJsonObject{{QStringLiteral("debayered"), static_cast<qint64>(report.debayered)},
                       {QStringLiteral("failed"), static_cast<qint64>(report.failed)},
                       {QStringLiteral("frames"), frames}};
}

/// The argument background of the tools that run a long step on an image; what names the step,
/// and stop says how it can be stopped.
QJsonObject background_property(const QString& what, const QString& stop) {
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("boolean")},
        {QStringLiteral("default"), false},
        {QStringLiteral("description"),
         QStringLiteral(
             "Answer as soon as %1 has started (or waits for its turn on the graphics card) "
             "instead of when it has ended, for a step that may take longer than your client "
             "waits for an answer (an external tool on a large image, a long process, a large "
             "file). The answer names the image and what runs (step_state \"running\", step); "
             "list_images shows the step and its progress meanwhile, %2, and step_result gives "
             "the answer this call would have given once it has ended. Refusals come at once, "
             "as without it.")
             .arg(what, stop)}};
}

// --- Preprocessing ------------------------------------------------------------------------------

namespace pre = starbench::preprocessing;

/// What the three tools of preprocessing say about the arrangement they take.
QJsonObject arrangement_property(const QString& purpose) {
    return QJsonObject{
        {QStringLiteral("type"), QJsonArray{QStringLiteral("string"), QStringLiteral("object")}},
        {QStringLiteral("description"),
         purpose + QStringLiteral(" Either the absolute path of an arrangement file (JSON of "
                                  "version 2, as preprocessing_arrangement and 'starbench-cli "
                                  "preprocess --write' write it and each run keeps it) or the "
                                  "arrangement itself as the object such a file holds.")}};
}

/// The output folder of a run to resume, for preprocessing_check and preprocessing_run.
QJsonObject resume_property() {
    return schema_path(QStringLiteral(
        "Instead of arrangement: the absolute path of the output folder of an earlier run, whose "
        "arrangement (logs/arrangement.json) is taken with existing skip, so that a run that was "
        "cancelled or failed goes on: the steps whose frames and settings are unchanged are taken "
        "from it, the others are made again."));
}

/// The lights left out by hand and those taken back, for the three tools of preprocessing.
QJsonObject left_out_property() {
    return schema_with(
        schema_property("array",
                        QStringLiteral("Lights of the arrangement (absolute paths) to leave out of "
                                       "their stacks by hand, as the review before integrating "
                                       "of the Preprocessing window does (frame_review's "
                                       "review), besides what the rules of Frame Review leave "
                                       "out; the arrangement keeps them. Only the local "
                                       "normalisation and integration of their stacks and what "
                                       "comes after them are made again. With resume, a run "
                                       "that waits for that review goes on without them; "
                                       "preprocessing_run itself never stops for a review.")),
        "items", schema_path(QStringLiteral("The absolute path of a light.")));
}

QJsonObject taken_back_property() {
    return schema_with(
        schema_property("array", QStringLiteral("Lights left out by hand (absolute paths) to take "
                                                "back into their stacks.")),
        "items", schema_path(QStringLiteral("The absolute path of a light.")));
}

/// The scope of an own setting, for the schemas of settings and switches.
QJsonObject scope_property() {
    return schema_property(
        "string",
        QStringLiteral("For an own setting of one scope rather than for all: \"kind:bias\", "
                       "\"kind:dark\" or \"kind:flat\" (masters), \"group:<key>\" (masters, "
                       "calibration, cosmetic_correction, debayer), \"target:<key>\" "
                       "(star_alignment, combine_channels, plate_solve) or \"stack:<key>\" (the "
                       "others); the steps of the plan give the keys."));
}

QJsonObject preprocessing_arrangement_definition() {
    QStringList processes;
    for (const pre::ProcessId process : pre::all_process_ids()) {
        processes << to_qstring(pre::process_identifier(process));
    }
    const QJsonObject process_property =
        schema_with(schema_property("string", QStringLiteral("The process.")), "enum",
                    QJsonArray::fromStringList(processes));
    const QJsonObject frame_item{
        {QStringLiteral("anyOf"),
         QJsonArray{
             schema_path(QStringLiteral("An absolute path of a frame file or of a folder.")),
             object_schema(
                 {{QStringLiteral("path"),
                   schema_path(QStringLiteral("An absolute path of a frame file or a folder."))},
                  {QStringLiteral("kind"),
                   schema_with(
                       schema_property("string", QStringLiteral("The kind of the frames, rather "
                                                                "than the recognised one.")),
                       "enum",
                       QJsonArray{QStringLiteral("bias"), QStringLiteral("dark"),
                                  QStringLiteral("flat"), QStringLiteral("light")})},
                  {QStringLiteral("master"),
                   schema_property("boolean",
                                   QStringLiteral("Whether they are finished masters, rather "
                                                  "than as their headers say."))}},
                 {QStringLiteral("path")})}}};
    const QJsonObject properties{
        {QStringLiteral("arrangement"),
         arrangement_property(QStringLiteral("The arrangement to start from; without it a new "
                                             "one with the preset Balanced."))},
        {QStringLiteral("frames"),
         schema_with(
             schema_with(schema_property("array", QStringLiteral("Frames to add: files, and "
                                                                 "folders whose FITS, XISF, "
                                                                 "TIFF and camera raw files "
                                                                 "(also in "
                                                                 "subfolders) are added in the "
                                                                 "order of their names. Their "
                                                                 "kind is recognised from "
                                                                 "IMAGETYP, the folder names and "
                                                                 "the file name unless given.")),
                         "items", frame_item),
             "maxItems", static_cast<qint64>(most_frames))},
        {QStringLiteral("output_folder"),
         schema_path(QStringLiteral("The absolute path of the folder the results go into."))},
        {QStringLiteral("preset"),
         schema_with(
             schema_property("string",
                             QStringLiteral("Sets the values for all of every process and which "
                                            "processes are on, before settings and switches; own "
                                            "settings stay.")),
             "enum",
             QJsonArray{QStringLiteral("quick"), QStringLiteral("balanced"),
                        QStringLiteral("thorough")})},
        {QStringLiteral("settings"),
         schema_with(
             schema_property("array",
                             QStringLiteral("Values of the processes' parameters, which are those "
                                            "of the program's windows of the same names "
                                            "(describe_process does not list them; a wrong "
                                            "parameter or value is refused with the "
                                            "reason).")),
             "items",
             object_schema(
                 {{QStringLiteral("process"), process_property},
                  {QStringLiteral("parameter"),
                   schema_property("string", QStringLiteral("The parameter's identifier."))},
                  {QStringLiteral("value"),
                   QJsonObject{{QStringLiteral("type"),
                                QJsonArray{QStringLiteral("boolean"), QStringLiteral("number"),
                                           QStringLiteral("string")}},
                               {QStringLiteral("description"),
                                QStringLiteral("A boolean, a number, or the identifier of a "
                                               "choice.")}}},
                  {QStringLiteral("scope"), scope_property()}},
                 {QStringLiteral("process"), QStringLiteral("parameter"),
                  QStringLiteral("value")}))},
        {QStringLiteral("switches"),
         schema_with(
             schema_property(
                 "array",
                 QStringLiteral("Processes switched on or off, for all or for one scope the "
                                "process takes. Off, a process does nothing there; where one "
                                "that is on needs it (integration needs star_alignment, the "
                                "processes after it need integration, cosmetic_correction needs "
                                "calibration), the check gives a problem.")),
             "items",
             object_schema(
                 {{QStringLiteral("process"), process_property},
                  {QStringLiteral("on"), schema_property("boolean", QStringLiteral("On or off."))},
                  {QStringLiteral("scope"), scope_property()}},
                 {QStringLiteral("process"), QStringLiteral("on")}))},
        {QStringLiteral("existing"),
         schema_with(
             schema_property("string",
                             QStringLiteral("What becomes of a result that exists: the run fails "
                                            "(fail, the default), makes it again (replace), or "
                                            "takes it (skip): with the record of an earlier run "
                                            "in the output folder (logs/journal.json) every step "
                                            "whose frames and settings are unchanged is taken "
                                            "and the others, and every step that reads what they "
                                            "make, are made again; without a trusted record the "
                                            "run is refused where results exist (choose replace "
                                            "or another output folder).")),
             "enum",
             QJsonArray{QStringLiteral("fail"), QStringLiteral("replace"),
                        QStringLiteral("skip")})},
        {QStringLiteral("intermediate"),
         schema_with(
             schema_property("string", QStringLiteral("What becomes of the calibrated, debayered "
                                                      "and registered lights (remove, the "
                                                      "default).")),
             "enum",
             QJsonArray{QStringLiteral("remove"), QStringLiteral("keep_calibrated"),
                        QStringLiteral("keep_all")})},
        {QStringLiteral("memory"),
         schema_with(schema_with(schema_property("integer",
                                                 QStringLiteral("The memory budget of each step "
                                                                "in MiB, 64 to 1048576 (by "
                                                                "default a quarter of the "
                                                                "installed memory, at least 2 GiB "
                                                                "and at most 32 GiB).")),
                                 "minimum", static_cast<qint64>(pre::smallest_memory_mib)),
                     "maximum", static_cast<qint64>(pre::largest_memory_mib))},
        {QStringLiteral("format"),
         schema_choice({QStringLiteral("input"), QStringLiteral("fits"), QStringLiteral("xisf")},
                       QStringLiteral("input"),
                       QStringLiteral("The file format of the results: that of the frames "
                                      "(input), FITS or XISF."))},
        {QStringLiteral("compare_content"),
         schema_flag(false, QStringLiteral("Compare frames by content: the record of the run "
                                           "knows each raw frame and given master by its path, "
                                           "size and time of change, and with this by the "
                                           "digest of its content as well, which reads each of "
                                           "them once per change."))},
        {QStringLiteral("file"),
         schema_path(QStringLiteral("An absolute path (.json) to write the arrangement to."))},
        {QStringLiteral("replace_file"),
         schema_flag(false, QStringLiteral("Replace file if it exists."))},
        {QStringLiteral("left_out"), left_out_property()},
        {QStringLiteral("taken_back"), taken_back_property()}};
    return tool(
        QStringLiteral("preprocessing_arrangement"),
        QStringLiteral("Make or change an arrangement of preprocessing"),
        QStringLiteral(
            "Makes an arrangement of preprocessing, or changes one, as the Preprocessing window "
            "puts one together: the frames (raw bias, darks, flats and lights of one or more "
            "nights, and finished masters), the output folder, a preset, values of the "
            "processes' parameters and their switches, for all or as own settings of one "
            "group, target or stack, and the settings of the run. The processes are masters, "
            "calibration, cosmetic_correction, debayer, star_alignment, frame_review, "
            "local_normalisation, integration, drizzle_integration, combine_channels and "
            "plate_solve. Writes it to file if given (never over an existing file unless "
            "replace_file). Returns the arrangement (the object to pass to preprocessing_check "
            "and preprocessing_run, or to change again), its plan as preprocessing_check gives "
            "it, and remarks: a sentence for each value of the given arrangement that did not fit "
            "and was left at its default. Reads the headers of the frames, and writes "
            "a small file into the output folder and removes it again, as preprocessing_check "
            "does; runs nothing."),
        object_schema(properties),
        annotations(QStringLiteral("Make or change an arrangement of preprocessing"), false, false,
                    true));
}

QJsonObject preprocessing_check_definition() {
    return tool(
        QStringLiteral("preprocessing_check"), QStringLiteral("Check an arrangement"),
        QStringLiteral(
            "Plans an arrangement of preprocessing and checks it, as the Check page of the "
            "Preprocessing window does, without running anything: returns the room on disk at "
            "the peak and at the end (peak_bytes, final_bytes), the findings (severity "
            "problem, warning or note, with its place, the process and scope it concerns, and "
            "its text), the steps of the run in order (kind, process, the group, target or "
            "stack it works on with its key, title, inputs and outputs) and runnable, which is "
            "false while a problem keeps the run from starting. Problems are such as no output "
            "folder, a group of lights without any master, a setting that does not fit, too "
            "little room or results that exist; warnings are doubts the run carries out anyway. "
            "With existing skip the findings say how many steps are taken from the earlier run "
            "into the output folder. To see whether the output folder can be written, a small "
            "file is written there and removed again. remarks has a sentence for each value of the "
            "arrangement that did not fit and was left at its default. Takes arrangement or "
            "resume."),
        object_schema({{QStringLiteral("arrangement"),
                        arrangement_property(QStringLiteral("The arrangement to check."))},
                       {QStringLiteral("resume"), resume_property()},
                       {QStringLiteral("left_out"), left_out_property()},
                       {QStringLiteral("taken_back"), taken_back_property()}}),
        annotations(QStringLiteral("Check an arrangement"), false, false, true));
}

QJsonObject preprocessing_run_definition() {
    return tool(
        QStringLiteral("preprocessing_run"), QStringLiteral("Run preprocessing"),
        QStringLiteral(
            "Runs an arrangement of preprocessing as the Preprocessing window does, without "
            "opening any image: masters of the raw bias, darks and flats, calibration of the "
            "lights with cosmetic correction, debayering of a colour camera's lights, "
            "registration of each target's lights onto a reference, the rules of Frame Review, "
            "local normalisation, the integration of each stack, drizzle integration, colour "
            "images and plate solving (against the star catalogue as Plate Solve uses it: the "
            "local catalogue, the cache and online queries as Starbench's settings allow), as "
            "far as they are on, on the device of Starbench's Device menu (the same results as "
            "on the CPU). Writes into the arrangement's output folder: masters/, stacks/, "
            "registered/<target>/registration.json and logs/ (report.txt, report.json, run.log, "
            "the arrangement as run and journal.json, the record of the run that existing skip "
            "and resume go by). Refuses an arrangement whose check finds a problem, with the "
            "findings. Returns the report: every step of preprocessing_check with its state "
            "(done, done_with_failures, failed, not_run, cancelled), summary, reason, warnings, "
            "failures, details per frame, results (the files that can be opened), the lights "
            "Frame Review left out, earlier (the time of the earlier run a step was taken from) "
            "and seconds; and runnable, cancelled, seconds (the time of this run alone), log, "
            "device_note (why the run took the CPU) and catalogue_note (why the star catalogue "
            "could not be used). Takes from seconds for a few frames to hours for the frames of "
            "whole nights; cancelling keeps the results of the steps done and removes those of "
            "the step it stopped in and the intermediate files: resume goes on from there. "
            "Never stops for the review before integrating (frame_review's review), which only "
            "the Preprocessing window does: it integrates what the rules keep, and with resume "
            "it goes on with a run of the window that waits for that review, without the lights "
            "of left_out. Takes arrangement or resume."),
        object_schema({{QStringLiteral("arrangement"),
                        arrangement_property(QStringLiteral("The arrangement to run."))},
                       {QStringLiteral("resume"), resume_property()},
                       {QStringLiteral("left_out"), left_out_property()},
                       {QStringLiteral("taken_back"), taken_back_property()}}),
        annotations(QStringLiteral("Run preprocessing"), false, false, false, true));
}

/// A path of an arrangement: absolute, UTF-8, with '/' as separator.
std::string arrangement_path(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toStdString();
}

/// The arrangement of the argument "arrangement" (the path of its file or its object); the
/// remarks of reading it go into remarks. The reason to refuse, or nothing.
std::optional<QString> read_arrangement_argument(const QJsonValue& value,
                                                 pre::Arrangement& arrangement,
                                                 std::vector<std::string>& remarks) {
    try {
        if (value.isString()) {
            if (const auto why = input_file_problem(value.toString())) {
                return QStringLiteral("arrangement: %1").arg(*why);
            }
            arrangement =
                pre::read_arrangement(to_path(QDir::cleanPath(value.toString())), &remarks);
        } else if (value.isObject()) {
            arrangement = pre::parse_arrangement(
                QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact).toStdString(),
                &remarks);
        } else {
            return QStringLiteral("arrangement must be the path of an arrangement file or its "
                                  "object, not %1.")
                .arg(json_text(value));
        }
    } catch (const pre::ArrangementError& error) {
        return QStringLiteral("arrangement: %1").arg(to_qstring(error.what()));
    }
    return std::nullopt;
}

/// The arguments left_out and taken_back into the arrangement; the reason to refuse, or nothing.
std::optional<QString> left_out_arguments(const QJsonObject& arguments,
                                          pre::Arrangement& arrangement) {
    for (const char* name : {"left_out", "taken_back"}) {
        const QJsonValue value = arguments.value(QLatin1String(name));
        if (value.isUndefined()) {
            continue;
        }
        if (!value.isArray()) {
            return QStringLiteral("%1 must be a list of absolute paths of lights, not %2.")
                .arg(QLatin1String(name), json_text(value));
        }
        for (const QJsonValue item : value.toArray()) {
            if (!item.isString() || !QDir::isAbsolutePath(item.toString())) {
                return QStringLiteral("%1 must hold absolute paths of lights, not %2.")
                    .arg(QLatin1String(name), json_text(item));
            }
            const std::string light = arrangement_path(item.toString());
            if (std::string_view(name) == "taken_back") {
                arrangement.left_out.erase(light);
                continue;
            }
            const bool known =
                std::any_of(arrangement.frames.begin(), arrangement.frames.end(),
                            [&](const pre::ArrangedFrame& frame) { return frame.path == light; });
            if (!known) {
                return QStringLiteral("left_out: %1 is no frame of the arrangement.")
                    .arg(QDir::toNativeSeparators(item.toString()));
            }
            arrangement.left_out.insert(light);
        }
    }
    return std::nullopt;
}

/// The arrangement of preprocessing_check and preprocessing_run: that of the argument
/// arrangement, or the one resumed from the output folder of the argument resume, with the
/// lights left out by hand and taken back; the reason to refuse, or nothing.
std::optional<QString> checked_arrangement_argument(const QJsonObject& arguments,
                                                    pre::Arrangement& arrangement,
                                                    std::vector<std::string>& remarks) {
    const bool given = arguments.contains(QStringLiteral("arrangement"));
    if (given == arguments.contains(QStringLiteral("resume"))) {
        return QStringLiteral("give arrangement or resume (one of them).");
    }
    if (given) {
        if (const auto why = read_arrangement_argument(
                arguments.value(QStringLiteral("arrangement")), arrangement, remarks)) {
            return why;
        }
        return left_out_arguments(arguments, arrangement);
    }
    const QJsonValue folder = arguments.value(QStringLiteral("resume"));
    if (!folder.isString() || !QDir::isAbsolutePath(folder.toString())) {
        return QStringLiteral("resume must be the absolute path of an output folder, not %1.")
            .arg(json_text(folder));
    }
    try {
        arrangement =
            pre::resumed_arrangement(to_path(QDir::cleanPath(folder.toString())), &remarks);
    } catch (const pre::ArrangementError& error) {
        return QStringLiteral("resume: %1").arg(to_qstring(error.what()));
    }
    return left_out_arguments(arguments, arrangement);
}

/// The process of a member "process" of an object; the reason to refuse, or nothing.
std::optional<QString> process_member(const QJsonObject& object, const char* list,
                                      pre::ProcessId& process) {
    const QJsonValue value = object.value(QStringLiteral("process"));
    const auto found = value.isString()
                           ? pre::process_from_identifier(value.toString().toStdString())
                           : std::nullopt;
    if (!found) {
        QStringList names;
        for (const pre::ProcessId each : pre::all_process_ids()) {
            names << to_qstring(pre::process_identifier(each));
        }
        return QStringLiteral("%1: process must be one of %2, not %3.")
            .arg(QLatin1String(list), names.join(QStringLiteral(", ")), json_text(value));
    }
    process = *found;
    return std::nullopt;
}

/// The scope of a member "scope" of an object (none without it); the reason to refuse, or
/// nothing.
std::optional<QString> scope_member(const QJsonObject& object, const char* list,
                                    pre::ProcessId process, std::optional<pre::Scope>& scope) {
    const QJsonValue value = object.value(QStringLiteral("scope"));
    if (value.isUndefined()) {
        scope.reset();
        return std::nullopt;
    }
    const std::vector<pre::ScopeKind> kinds = pre::scope_kinds_of(process);
    QStringList allowed;
    for (const pre::ScopeKind kind : kinds) {
        allowed << QStringLiteral("\"%1:<key>\"").arg(to_qstring(pre::scope_kind_identifier(kind)));
    }
    const std::string text = value.toString().toStdString();
    const std::size_t colon = text.find(':');
    const auto kind = !value.isString() || colon == std::string::npos
                          ? std::nullopt
                          : pre::scope_kind_from_identifier(text.substr(0, colon));
    if (!kind || *kind == pre::ScopeKind::all ||
        std::find(kinds.begin(), kinds.end(), *kind) == kinds.end() || colon + 1 == text.size()) {
        return QStringLiteral("%1: the scope %2 is none of %3; use %4.")
            .arg(QLatin1String(list), json_text(value),
                 to_qstring(pre::process_identifier(process)),
                 allowed.join(QStringLiteral(" or ")));
    }
    scope = pre::Scope{*kind, text.substr(colon + 1)};
    return std::nullopt;
}

/// A value of a setting as ParameterSet::set_from_text reads it; nothing for another JSON type.
std::optional<std::string> setting_text(const QJsonValue& value) {
    if (value.isBool()) {
        return value.toBool() ? "true" : "false";
    }
    if (value.isDouble()) {
        // The fewest digits that give back the same double, in the C locale.
        return QString::number(value.toDouble(), 'g', QLocale::FloatingPointShortest).toStdString();
    }
    if (value.isString()) {
        return value.toString().toStdString();
    }
    return std::nullopt;
}

/// Changes the arrangement by the arguments of preprocessing_arrangement; the reason to refuse,
/// or nothing (the arrangement is then changed in part).
std::optional<QString> change_arrangement(const QJsonObject& arguments,
                                          pre::Arrangement& arrangement) {
    const auto text = [&](const char* name) { return arguments.value(QLatin1String(name)); };
    if (const QJsonValue preset = text("preset"); !preset.isUndefined()) {
        const auto found = pre::preset_from_identifier(preset.toString().toStdString());
        if (!preset.isString() || !found) {
            return QStringLiteral("preset must be quick, balanced or thorough, not %1.")
                .arg(json_text(preset));
        }
        pre::apply_preset(arrangement.settings, *found);
    }
    if (const QJsonValue frames = text("frames"); !frames.isUndefined()) {
        if (!frames.isArray() || frames.toArray().size() > most_frames) {
            return QStringLiteral("frames must be an array of at most %1 paths.").arg(most_frames);
        }
        std::set<std::string> known;
        for (const pre::ArrangedFrame& frame : arrangement.frames) {
            known.insert(frame.path);
        }
        for (const QJsonValue& item : frames.toArray()) {
            const QJsonObject object =
                item.isObject() ? item.toObject() : QJsonObject{{QStringLiteral("path"), item}};
            const QJsonValue path = object.value(QStringLiteral("path"));
            if (!path.isString() || !QDir::isAbsolutePath(path.toString())) {
                return QStringLiteral("frames must hold absolute paths, not %1.")
                    .arg(json_text(item));
            }
            std::optional<pre::FrameKind> kind;
            if (const QJsonValue given = object.value(QStringLiteral("kind"));
                !given.isUndefined()) {
                kind = pre::frame_kind_from_identifier(given.toString().toStdString());
                if (!given.isString() || !kind) {
                    return QStringLiteral("frames: kind must be bias, dark, flat or light, not "
                                          "%1.")
                        .arg(json_text(given));
                }
            }
            std::optional<bool> master;
            if (const QJsonValue given = object.value(QStringLiteral("master"));
                !given.isUndefined()) {
                if (!given.isBool()) {
                    return QStringLiteral("frames: master must be true or false, not %1.")
                        .arg(json_text(given));
                }
                master = given.toBool();
            }
            const QFileInfo info(QDir::cleanPath(path.toString()));
            QStringList files;
            if (info.isDir()) {
                try {
                    for (const std::string& file : pre::frame_files(to_path(path.toString()))) {
                        files << QString::fromStdString(file);
                    }
                } catch (const std::runtime_error& error) {
                    return QStringLiteral("frames: %1").arg(to_qstring(error.what()));
                }
            } else if (const auto why = input_file_problem(path.toString())) {
                return QStringLiteral("frames: %1").arg(*why);
            } else {
                files << QDir::cleanPath(path.toString());
            }
            for (const QString& file : files) {
                std::string added = arrangement_path(file);
                if (known.insert(added).second) {
                    arrangement.frames.push_back(
                        pre::ArrangedFrame{std::move(added), kind, master});
                    continue;
                }
                for (pre::ArrangedFrame& frame : arrangement.frames) {
                    if (frame.path == added) {
                        frame.kind = kind ? kind : frame.kind;
                        frame.master = master ? master : frame.master;
                    }
                }
            }
        }
    }
    if (const QJsonValue folder = text("output_folder"); !folder.isUndefined()) {
        if (!folder.isString() || !QDir::isAbsolutePath(folder.toString())) {
            return QStringLiteral("output_folder must be an absolute path, not %1.")
                .arg(json_text(folder));
        }
        arrangement.output_folder = pre::output_folder_text(arrangement_path(folder.toString()));
    }
    if (const QJsonValue compare = text("compare_content"); !compare.isUndefined()) {
        if (!compare.isBool()) {
            return QStringLiteral("compare_content must be true or false, not %1.")
                .arg(json_text(compare));
        }
        arrangement.run.compare_content = compare.toBool();
    }
    if (const QJsonValue existing = text("existing"); !existing.isUndefined()) {
        const auto found = existing_results_from_identifier(existing.toString().toStdString());
        if (!existing.isString() || !found) {
            return QStringLiteral("existing must be fail, replace or skip, not %1.")
                .arg(json_text(existing));
        }
        arrangement.run.existing = *found;
    }
    if (const QJsonValue intermediate = text("intermediate"); !intermediate.isUndefined()) {
        const auto found =
            pre::intermediates_from_identifier(intermediate.toString().toStdString());
        if (!intermediate.isString() || !found) {
            return QStringLiteral("intermediate must be remove, keep_calibrated or keep_all, not "
                                  "%1.")
                .arg(json_text(intermediate));
        }
        arrangement.run.intermediates = *found;
    }
    if (const QJsonValue memory = text("memory"); !memory.isUndefined()) {
        const double mebibytes = memory.toDouble();
        if (!memory.isDouble() || std::floor(mebibytes) != mebibytes ||
            mebibytes < static_cast<double>(pre::smallest_memory_mib) ||
            mebibytes > static_cast<double>(pre::largest_memory_mib)) {
            return QStringLiteral("memory must be a whole number of MiB from %1 to %2, not %3.")
                .arg(pre::smallest_memory_mib)
                .arg(pre::largest_memory_mib)
                .arg(json_text(memory));
        }
        arrangement.run.memory_budget = static_cast<std::size_t>(mebibytes) << 20U;
    }
    if (const QJsonValue format = text("format"); !format.isUndefined()) {
        if (format == QStringLiteral("input")) {
            arrangement.run.format.reset();
        } else if (format == QStringLiteral("fits")) {
            arrangement.run.format = FileFormat::fits;
        } else if (format == QStringLiteral("xisf")) {
            arrangement.run.format = FileFormat::xisf;
        } else {
            return QStringLiteral("format must be input, fits or xisf, not %1.")
                .arg(json_text(format));
        }
    }
    if (const QJsonValue switches = text("switches"); !switches.isUndefined()) {
        if (!switches.isArray()) {
            return QStringLiteral("switches must be an array.");
        }
        for (const QJsonValue& item : switches.toArray()) {
            const QJsonObject object = item.toObject();
            pre::ProcessId process = pre::ProcessId::masters;
            std::optional<pre::Scope> scope;
            if (const auto why = process_member(object, "switches", process)) {
                return why;
            }
            if (const auto why = scope_member(object, "switches", process, scope)) {
                return why;
            }
            const QJsonValue on = object.value(QStringLiteral("on"));
            if (!on.isBool()) {
                return QStringLiteral("switches: on must be true or false, not %1.")
                    .arg(json_text(on));
            }
            if (scope) {
                arrangement.settings.of(process).own_settings(*scope).on = on.toBool();
            } else {
                arrangement.settings.of(process).on = on.toBool();
            }
        }
    }
    if (const QJsonValue settings = text("settings"); !settings.isUndefined()) {
        if (!settings.isArray()) {
            return QStringLiteral("settings must be an array.");
        }
        for (const QJsonValue& item : settings.toArray()) {
            const QJsonObject object = item.toObject();
            pre::ProcessId process = pre::ProcessId::masters;
            std::optional<pre::Scope> scope;
            if (const auto why = process_member(object, "settings", process)) {
                return why;
            }
            if (const auto why = scope_member(object, "settings", process, scope)) {
                return why;
            }
            const std::string parameter =
                object.value(QStringLiteral("parameter")).toString().toStdString();
            const auto value = setting_text(object.value(QStringLiteral("value")));
            if (!value) {
                return QStringLiteral("settings: value must be a boolean, a number or a string, "
                                      "not %1.")
                    .arg(json_text(object.value(QStringLiteral("value"))));
            }
            pre::ProcessSettings& process_settings = arrangement.settings.of(process);
            // Checked on a copy of the values for all with the engine's own messages.
            ParameterSet checked = process_settings.all;
            try {
                checked.set_from_text(parameter, *value);
            } catch (const ParameterError& error) {
                return QStringLiteral("settings: %1: %2")
                    .arg(to_qstring(pre::process_identifier(process)), to_qstring(error.what()));
            }
            if (scope) {
                process_settings.own_settings(*scope).values[parameter] =
                    checked.to_text(parameter);
            } else {
                process_settings.all = std::move(checked);
            }
        }
    }
    return std::nullopt;
}

/// The plan of the arrangement with the findings that need the file system (on a worker).
pre::Plan checked_plan(const pre::Arrangement& arrangement) {
    pre::Plan plan = pre::make_plan(arrangement, pre::read_frames(arrangement));
    for (pre::Finding& finding : pre::system_findings(plan)) {
        plan.findings.push_back(std::move(finding));
    }
    return plan;
}

/// The engine's JSON of a plan (report_json, with runnable) as an object.
QJsonObject plan_object(const pre::Plan& plan) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(pre::report_json(plan, {}))).object();
}

/// "3 steps; 1 problem, 2 warnings, 0 notes. The first problem: ..."
QString findings_summary(const pre::Plan& plan) {
    std::array<int, 3> counts{};
    const pre::Finding* first_problem = nullptr;
    for (const pre::Finding& finding : plan.findings) {
        ++counts[static_cast<std::size_t>(finding.severity)];
        if (finding.severity == pre::Severity::problem && first_problem == nullptr) {
            first_problem = &finding;
        }
    }
    QString text = QStringLiteral("%1 step(s); %2 problem(s), %3 warning(s), %4 note(s).")
                       .arg(plan.steps.size())
                       .arg(counts[0])
                       .arg(counts[1])
                       .arg(counts[2]);
    if (first_problem != nullptr) {
        text += QStringLiteral(" The first problem: %1").arg(to_qstring(first_problem->text()));
    }
    return text;
}

/// What a run of preprocessing_run ended with: the plan, and the report where it ran.
struct PreprocessingOutcome {
    pre::Plan plan;
    std::optional<pre::RunReport> report;
    /// Why the run took the CPU where the Device menu names a GPU device.
    QString device_note;
};

/// The star catalogue of a run, opened on the GUI thread (McpWorkspace::star_catalogue), or why
/// it could not be opened.
struct PreprocessingCatalogue {
    std::shared_ptr<StarCatalogue> catalogue;
    QString problem;
};

/// The share of a whole run done, for run_in_background.
class PreprocessingProgress final : public pre::RunObserver {
  public:
    PreprocessingProgress(std::size_t steps, const std::function<void(double)>& progress)
        : steps_(std::max<std::size_t>(steps, 1)), progress_(progress) {}

    void progress(std::size_t step, double fraction) override {
        progress_((static_cast<double>(step) + std::clamp(fraction, 0.0, 1.0)) /
                  static_cast<double>(steps_));
    }

  private:
    std::size_t steps_;
    const std::function<void(double)>& progress_;
};

QJsonObject combine_frames_definition() {
    QJsonObject properties{
        {QStringLiteral("frames"), frame_batch_properties({}).value(QStringLiteral("frames"))},
        {QStringLiteral("output"),
         schema_path(QStringLiteral("Absolute FITS or XISF path for the master."))},
        {QStringLiteral("subtract"),
         schema_path(QStringLiteral("Absolute path of a master to subtract first."))},
        {QStringLiteral("overscan"),
         schema_property("string", QStringLiteral("Overscan regions as for calibrate_frames."))},
        {QStringLiteral("normalisation"),
         schema_choice(
             {QStringLiteral("none"), QStringLiteral("multiplicative"), QStringLiteral("additive"),
              QStringLiteral("additive_with_scaling")},
             QStringLiteral("none"),
             QStringLiteral("Use multiplicative for flats and none for bias or dark frames."))},
        {QStringLiteral("overwrite"),
         schema_flag(false, QStringLiteral("Allow replacing an existing master."))}};
    for (const auto& parameter : masters_declaration().parameters)
        properties.insert(to_qstring(parameter.identifier), mcp_parameter_schema(parameter));
    return tool(
        QStringLiteral("combine_frames"), QStringLiteral("Make a master frame"),
        QStringLiteral("Combine raw bias, dark or flat frames into a floating-point master file. "
                       "Reports the rejection method, counts per channel and warnings."),
        object_schema(properties, {QStringLiteral("frames"), QStringLiteral("output")}),
        annotations(QStringLiteral("Make a master frame"), false, true));
}

// Only tools with an independent, cancellable worker and one final answer.
bool supports_file_run(const QString& name) {
    return name == QStringLiteral("combine_frames") || name == QStringLiteral("integrate_frames") ||
           name == QStringLiteral("drizzle_frames") || name == QStringLiteral("register_frames") ||
           name == QStringLiteral("make_superbias") || name == QStringLiteral("calibrate_frames") ||
           name == QStringLiteral("normalise_frames") ||
           name == QStringLiteral("cosmetic_correct_frames") ||
           name == QStringLiteral("debayer_frames") || name == QStringLiteral("preprocessing_run");
}

QJsonArray make_definitions() {
    // A feather of a selection: 0 (sharp edges) or 0.3 to 5000 pixels.
    const QJsonArray feather_values{
        QJsonObject{{QStringLiteral("const"), 0}},
        QJsonObject{{QStringLiteral("minimum"), 0.3}, {QStringLiteral("maximum"), 5000}}};
    QJsonArray processes;
    for (const Process* process : all_processes()) {
        processes.append(to_qstring(process->declaration().identifier));
    }
    QJsonArray samples;
    for (const SampleChoice& choice : sample_choices) {
        samples.append(QString::fromLatin1(choice.name));
    }
    QJsonArray definitions;

    definitions.append(tool(
        QStringLiteral("list_images"), QStringLiteral("List open images"),
        QStringLiteral(
            "Lists the images open in Starbench: id, name (at first the file's name without its "
            "extension, \"M31\" for M31.fits; \"M31 [2]\" if that is taken), the file's path, "
            "width, height, number of channels (1 mono, 3 RGB), whether it has unsaved changes "
            "(modified), whether a step runs on it now (busy, with what runs in running and, in "
            "step, its text in English (null for a step the program started whose English is not "
            "known), since when, on which device (null where Starbench does not choose it; for "
            "an external tool, tool_device says where the tool runs its model: cpu, gpu or "
            "tool_chooses), who started it, whether it can be stopped with cancel_step, the "
            "share of its work done (progress, 0 to 1, where the step reports it) and the "
            "run it waits for, with the seconds behind that run, in all and the number of runs "
            "waited for), whether it is the active image the user works "
            "on, and its history position; file_display_function is true for an XISF file saved "
            "with a screen stretch, whose window opened with the display stretch on, and for a "
            "copy that keeps that function for its first state (a copy of the state the file "
            "holds, or a copy with the history, history_copied). Use the id with the other "
            "tools."),
        object_schema({}), annotations(QStringLiteral("List open images"), true)));

    definitions.append(
        tool(QStringLiteral("open_image"), QStringLiteral("Open an image file"),
             QStringLiteral(
                 "Opens an image file (FITS, XISF, TIFF or the raw file of a camera) in "
                 "Starbench, as File > Open does: it appears in the user's workspace. A camera "
                 "raw file opens as the undebayered mosaic of the sensor, with its pattern in "
                 "BAYERPAT. Samples become 32-bit floating point; integer "
                 "files are scaled to 0..1, and floating-point files whose samples are data "
                 "numbers (more than half of them above 1) are divided by 65535 unless the user's "
                 "settings keep them as stored. Returns the new image's id and its description "
                 "once it is open, which takes a few seconds for a large image. An XISF file, "
                 "or a camera raw file with a series of exposures, can hold several images: the "
                 "answer says how many (file_images, each with its "
                 "index and id), and \"image\" chooses the one to open, the first by default. "
                 "A Starbench project (XISF with layers) opens with its layers; \"file\" says "
                 "what the image's file holds, and file_not_read what of a project was not read, "
                 "such as damaged layers, which saving over the file loses. colour_profile is "
                 "there when the image has an ICC colour profile other than sRGB, which "
                 "Starbench shows with wrong colours. It says whether the image looks "
                 "stretched, and so whether convert_to_srgb fits it; the user is not asked."),
             object_schema(
                 {{QStringLiteral("path"),
                   QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                               {QStringLiteral("description"),
                                QStringLiteral("Absolute path of the file.")}}},
                  {QStringLiteral("image"),
                   QJsonObject{{QStringLiteral("type"),
                                QJsonArray{QStringLiteral("integer"), QStringLiteral("string")}},
                               {QStringLiteral("description"),
                                QStringLiteral("The image of a file of several: its index from 0 "
                                               "or its id. The first by default.")}}}},
                 {QStringLiteral("path")}),
             annotations(QStringLiteral("Open an image file"), false)));

    definitions.append(tool(
        QStringLiteral("save_image"), QStringLiteral("Save an image"),
        QStringLiteral(
            "Saves the image with its header keywords. The image takes the file's path and, "
            "unless renamed, its name without the extension. Float32 .xisf saves a Starbench "
            "project by default for layers, a selection, edits or an existing project. It keeps "
            "layers, masks, selection, view, applied steps, snapshots and workflow. Undo starts "
            "at the saved state. Compatible XISF readers can open the composite. "
            "Compressed composites require Zstandard with byte shuffling (zstd+sh). "
            "FITS (.fits/.fit/.fts), TIFF (.tif/.tiff), integer XISF and project false write "
            "only the composite. When layers are flattened, flattened_layers gives their count. An "
            "image with layers, a selection, applied steps, snapshots or a workflow then stays "
            "modified until saved as a project. XISF records the display "
            "stretch. An existing file is replaced only with overwrite true, and never one that "
            "holds several images, or tables beside its image. notes says "
            "what the format does not hold of the image, with the formats that do, and what the "
            "replaced file held beside its image; for an export only that the colours of the file "
            "are wrong because the image has a colour profile other than sRGB, and what helps "
            "(convert_to_srgb, once the image is stretched). "
            "Integer sample formats map 0..1 to the full range of the type and clip values outside "
            "it; "
            "float32 keeps every value. Where the integers clipped samples, the result holds "
            "sample_range with kind stored, the file, the counts of the samples above 1 (above, "
            "with the highest), below 0 (below, with the lowest), infinite and without a value "
            "(without_value) that were clipped, and a warning; the file is written all the same. "
            "A path ending in .png, .jpg or .jpeg exports the image for "
            "sharing, as File > Export does, and changes nothing of the image (its file, name and "
            "saved state stay): uint8 samples (the default) or uint16 for PNG, sRGB, no header "
            "keywords; quality, longest_side and as_shown apply to these only."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("path"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("Absolute path of the file to write; its folder must "
                                          "exist.")}}},
             {QStringLiteral("project"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("description"),
                           QStringLiteral("Save editable layers (requires float32 .xisf). False "
                                          "writes a flat picture.")}}},
             {QStringLiteral("sample_format"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"), samples},
                          {QStringLiteral("description"),
                           QStringLiteral("How samples are stored: float32 (the default) for "
                                          "further processing, uint16 for a finished picture; "
                                          "uint8 (the default) or uint16 for PNG, uint8 for "
                                          "JPEG.")}}},
             {QStringLiteral("overwrite"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Replace a file that exists at the path.")}}},
             {QStringLiteral("checksums"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("XISF only: add SHA-256 checksums to the data blocks, "
                                          "so that damage to the file is noticed when it is "
                                          "read.")}}},
             {QStringLiteral("quality"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("maximum"), 100},
                          {QStringLiteral("default"), default_jpeg_quality},
                          {QStringLiteral("description"),
                           QStringLiteral("JPEG only: 1 to 100; chroma at full resolution from "
                                          "90 up.")}}},
             {QStringLiteral("longest_side"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("maximum"), static_cast<qint64>(largest_export_side)},
                          {QStringLiteral("description"),
                           QStringLiteral("PNG and JPEG only: resample so that the longer side "
                                          "has this many pixels. Omitted: the image's size.")}}},
             {QStringLiteral("as_shown"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("PNG and JPEG only: apply the display stretch of the "
                                          "image's window, so that the file looks as the "
                                          "window shows the image. Without it a linear image "
                                          "is written as it is, dark.")}}},
             {QStringLiteral("background"),
              background_property(QStringLiteral("the save or the export"),
                                  QStringLiteral("it cannot be stopped once it writes"))}},
            {QStringLiteral("image"), QStringLiteral("path")}),
        annotations(QStringLiteral("Save an image"), false, true)));

    definitions.append(tool(
        QStringLiteral("close_image"), QStringLiteral("Close an image"),
        QStringLiteral("Closes an image in Starbench. An image with unsaved changes is closed "
                       "only with discard_changes true; its changes are then lost. A busy image "
                       "is closed only with cancel_step true, which stops its step first (as "
                       "cancel_step does) and closes it once the step has ended; a save or an "
                       "export cannot be stopped and is waited for."),
        object_schema({{QStringLiteral("image"), image_property()},
                       {QStringLiteral("discard_changes"),
                        QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                                    {QStringLiteral("default"), false},
                                    {QStringLiteral("description"),
                                     QStringLiteral("Close also if the image has unsaved "
                                                    "changes, losing them.")}}},
                       {QStringLiteral("cancel_step"),
                        QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                                    {QStringLiteral("default"), false},
                                    {QStringLiteral("description"),
                                     QStringLiteral("Stop the step that runs on the image, "
                                                    "whoever started it, and close the image "
                                                    "when it has ended (at most %1 s are "
                                                    "waited for; cancelling the call meanwhile "
                                                    "leaves the image open).")
                                         .arg(McpTools::default_stop_wait)}}}},
                      {QStringLiteral("image")}),
        annotations(QStringLiteral("Close an image"), false, true)));

    // Named as the instructions name what runs on an image: one step at a time.
    definitions.append(
        tool(QStringLiteral("cancel_step"), QStringLiteral("Stop the step on an image"),
             QStringLiteral(
                 "Stops the step that runs on an image, whoever started it (a call of yours that "
                 "ended or timed out, another assistant, the user in a window), as Cancel in its "
                 "window does; nothing of the step is kept. Answers once the step has ended, or "
                 "after wait_seconds (never sooner) with what is still true: state "
                 "\"cancelled\" (stopped), \"finished\" (it ended by itself before it could "
                 "stop; outcome, and message where it is known in English, say how), "
                 "\"stopping\" (asked to stop, still running: it stops at its next check; "
                 "look again with list_images or call cancel_step again), or \"idle\" (nothing "
                 "ran). A save or an export cannot be stopped once it writes: the call says so and "
                 "the write ends by itself. Steps only check for the stop between parts of their "
                 "work (an external program is ended at once; work on a GPU device stops between "
                 "its tiles), so a step can take a moment to stop. Cancelling this call stops "
                 "the wait, not the stop that was asked for."),
             object_schema({{QStringLiteral("image"), image_property()},
                            {QStringLiteral("wait_seconds"),
                             QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                                         {QStringLiteral("minimum"), 0},
                                         {QStringLiteral("maximum"), McpTools::longest_stop_wait},
                                         {QStringLiteral("default"), McpTools::default_stop_wait},
                                         {QStringLiteral("description"),
                                          QStringLiteral("How long to wait for the step to end "
                                                         "before answering, in seconds.")}}}},
                           {QStringLiteral("image")}),
             annotations(QStringLiteral("Stop the step on an image"), false, true, true)));

    definitions.append(tool(
        QStringLiteral("step_result"), QStringLiteral("Get the result of a step"),
        QStringLiteral(
            "The answer of the call that ran the last step on an image: a call made with "
            "background true, or one whose answer your client stopped waiting for (a time-out). "
            "While a step runs, it answers once the step has ended or after wait_seconds (never "
            "sooner) with step_state \"running\" and the step as list_images describes it "
            "(text, since when, progress from 0 to 1 where the step reports it, the run it "
            "waits for). Once the step has ended: step_state \"ended\" with the answer of that "
            "call, its text and structured content as the call gave them (a failure or a "
            "cancellation as an error), and result_of (image, tool, client, background, "
            "started, ended, fetched_before). The answer is kept until the next step on the "
            "image starts or the image closes, so it can be fetched again. A step that the "
            "program started gives only its outcome and message; step_state \"none\": nothing "
            "runs and no answer is kept (history lists the steps). Cancelling this call stops "
            "the wait, not the step."),
        object_schema({{QStringLiteral("image"), image_property()},
                       {QStringLiteral("wait_seconds"),
                        QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                                    {QStringLiteral("minimum"), 0},
                                    {QStringLiteral("maximum"), McpTools::longest_result_wait},
                                    {QStringLiteral("default"), McpTools::default_result_wait},
                                    {QStringLiteral("description"),
                                     QStringLiteral("How long to wait for a running step to end "
                                                    "before answering, in seconds; keep it "
                                                    "below the time your client waits for an "
                                                    "answer.")}}}},
                      {QStringLiteral("image")}),
        annotations(QStringLiteral("Get the result of a step"), true)));

    definitions.append(tool(
        QStringLiteral("rename_image"), QStringLiteral("Rename an image"),
        QStringLiteral(
            "Gives an open image a name of its own, as renaming its window's name tab does: "
            "titles, buttons, panels, the console and these tools use it from then on, and the "
            "image argument of every tool accepts it. The name is trimmed; it must not be empty, "
            "must have at most 200 characters and no line breaks, and must differ from the "
            "names of the other open images without regard to case. The file keeps its name; "
            "renaming is not a step of the history and does not mark the image as modified."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("name"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("minLength"), 1},
                          {QStringLiteral("maxLength"), 200},
                          {QStringLiteral("description"), QStringLiteral("The new name.")}}}},
            {QStringLiteral("image"), QStringLiteral("name")}),
        annotations(QStringLiteral("Rename an image"), false, false, true)));

    definitions.append(tool(
        QStringLiteral("duplicate_image"), QStringLiteral("Duplicate an image"),
        QStringLiteral(
            "Opens a copy of an image in a new window, as File > Duplicate does: all its layers "
            "with their masks, groups and adjustment layers, and its selection, as they are now "
            "(the pixels are shared, so a copy costs almost no memory). The copy has no file "
            "(save it with save_image), counts as modified, is named \"<name> copy\" (with a "
            "number in brackets if that name is taken), and its history starts with one state "
            "that says what it was copied from. With history true it takes the whole history "
            "along instead, as File > Duplicate with History does: the same steps at the same "
            "position, undo and redo included, independent of the original from then on; its "
            "first state says whose history it is. It becomes the active image. Returns the "
            "copy's id and description. Use it to try something without touching the "
            "original."),
        object_schema({{QStringLiteral("image"), image_property()},
                       {QStringLiteral("history"),
                        QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                                    {QStringLiteral("default"), false},
                                    {QStringLiteral("description"),
                                     QStringLiteral("Take the image's history along.")}}}},
                      {QStringLiteral("image")}),
        annotations(QStringLiteral("Duplicate an image"), false)));

    const auto statistics_integer = [](const QString& text, int minimum) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                           {QStringLiteral("minimum"), minimum},
                           {QStringLiteral("description"), text}};
    };
    const auto number_property = [] {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")}};
    };
    definitions.append(tool(
        QStringLiteral("image_statistics"), QStringLiteral("Image statistics"),
        QStringLiteral(
            "Statistics of each channel of the image as it is now (its layers flattened): "
            "minimum, maximum, mean, standard deviation, median, MAD (median absolute "
            "deviation, unscaled) and noise_sigma = 1.4826 x MAD, over the finite samples, with "
            "the counts of finite and non-finite samples, count (the samples measured), "
            "minimum_count and maximum_count (how many of them equal the minimum and the maximum: "
            "thousands at the maximum are a clipped image) and variance. Exact: computed from "
            "every sample, not from a subsample or a histogram. "
            "Samples are nominally 0..1; a linear image (before stretching) typically has a "
            "median of a few thousandths. Options, as the Statistics window has them: "
            "\"statistics\" adds average_deviation (mean absolute deviation from the median, "
            "unscaled; x 1.2533 estimates the standard deviation), biweight_midvariance (a "
            "variance; its square root / 1.009179 estimates the standard deviation), noise (the "
            "multiscale noise estimate from the multiresolution support, a standard deviation) and "
            "extreme_positions (minimum_position and maximum_position: [x, y] of the first such "
            "pixel, row by row); \"region\" measures a rectangle; \"range\" leaves out the "
            "samples at or below low and at or above high (counted in out_of_range_count); "
            "\"selection\" measures the pixels the image's selection chooses (weight above 0, "
            "below 1 when inverted); \"luminance\" adds the statistics of the luminance "
            "0.2126 R + 0.7152 G + 0.0722 B of a colour image."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("statistics"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                          {QStringLiteral("items"),
                           QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                       {QStringLiteral("enum"),
                                        QJsonArray{QStringLiteral("average_deviation"),
                                                   QStringLiteral("biweight_midvariance"),
                                                   QStringLiteral("noise"),
                                                   QStringLiteral("extreme_positions")}}}},
                          {QStringLiteral("description"),
                           QStringLiteral("Statistics to compute besides the others.")}}},
             {QStringLiteral("region"),
              object_schema(
                  {{QStringLiteral("x"), statistics_integer(QStringLiteral("Left column."), 0)},
                   {QStringLiteral("y"), statistics_integer(QStringLiteral("Top row."), 0)},
                   {QStringLiteral("width"), statistics_integer(QStringLiteral("Width."), 1)},
                   {QStringLiteral("height"), statistics_integer(QStringLiteral("Height."), 1)}},
                  {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("width"),
                   QStringLiteral("height")})},
             {QStringLiteral("range"),
              object_schema({{QStringLiteral("low"), number_property()},
                             {QStringLiteral("high"), number_property()}},
                            {QStringLiteral("low"), QStringLiteral("high")})},
             {QStringLiteral("selection"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Measure only the pixels the image's selection "
                                          "chooses; the selection must be switched on.")}}},
             {QStringLiteral("luminance"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Add \"luminance\", the statistics of the luminance "
                                          "of a colour image.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Image statistics"), true)));

    definitions.append(tool(
        QStringLiteral("image_header"), QStringLiteral("Image header"),
        QStringLiteral(
            "The header of an image as it is now: its FITS keyword records in their order (name, "
            "value typed as JSON with value_text as a FITS record writes it, comment; COMMENT, "
            "HISTORY and records with a blank name have text instead), which part of Starbench "
            "reads each keyword and what for, and whether it belongs to the astrometric "
            "solution; the records the FITS writer writes itself from the image (SIMPLE, BITPIX, "
            "NAXIS..., ROWORDER, DATE), which cannot be edited, with the reason; and the typed "
            "properties Starbench holds about the image (geometry, solution, ICC profile, "
            "display function); and what the header suggests for the camera of "
            "spectrophotometric_colour_calibration (camera_suggestions: per finding its topic, "
            "status suggested, ambiguous, unknown or unusable, whether it is certain, the "
            "keywords read, the text, and the parameters that take it, to give to "
            "apply_process; camera_table_problems names a camera table that was left out, with "
            "the line and the reason). Change the header with edit_image_header."),
        object_schema({{QStringLiteral("image"), image_property()}}, {QStringLiteral("image")}),
        annotations(QStringLiteral("Image header"), true)));

    definitions.append(tool(
        QStringLiteral("edit_image_header"), QStringLiteral("Edit an image header"),
        QStringLiteral(
            "Applies edits to the header keywords of an image as one new step of the history "
            "that the user can undo, as the process Image Header does (apply_process with "
            "image_header takes the same text). The pixels do not change. One edit per line: "
            "set NAME[#n] = VALUE [/ COMMENT] (adds the keyword at the end when it is missing); "
            "set COMMENT[#n] 'TEXT'; add NAME [at start | at end | before NAME[#n] | after "
            "NAME[#n]] = VALUE [/ COMMENT]; add HISTORY 'TEXT'; remove NAME[#n] (all records of "
            "the name without #n); rename NAME[#n] to NEWNAME; move NAME[#n] PLACE. VALUE as a "
            "FITS record writes it: 'text' (a quote inside doubled), T or F, an integer, a real, "
            "or nothing for undefined. #n counts the records of a name from 1; without it "
            "every edit but remove changes the first, so set HISTORY 'TEXT' replaces the first "
            "HISTORY record and add HISTORY 'TEXT' appends one. Edits run in "
            "order; when one cannot run (a missing record, a name twice, a value or comment that "
            "does not fit a FITS record, a keyword the file writer writes itself, a change of "
            "part of the astrometric solution) none is applied and the reason is returned. "
            "Returns the header after the step."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("edits"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("minLength"), 1},
                          {QStringLiteral("maxLength"), 32000},
                          {QStringLiteral("description"),
                           QStringLiteral("The edits, one per line, such as \"set FILTER = 'Ha' "
                                          "/ filter used\\nremove AIRMASS\".")}}}},
            {QStringLiteral("image"), QStringLiteral("edits")}),
        annotations(QStringLiteral("Edit an image header"), false)));

    definitions.append(tool(
        QStringLiteral("inspect_stars"), QStringLiteral("Inspect stars"),
        QStringLiteral(
            "Measures the stars of the image as it is now and tells what they say about the "
            "image and the optics, as the Star Measurement and Aberration Inspector windows do; "
            "changes nothing. Stars are fitted with an elliptical profile, Gaussian or Moffat "
            "(beta fitted per star, or fixed). Returns \"summary\": the counts found, fitted, "
            "rejected (hot pixels, cosmic ray hits), used, and the stars left out as saturated, "
            "faint (signal to noise below 10), crowded, edge or poor_fit; the spreads (count, "
            "median, mean, deviation = 1.4826 MAD, minimum, maximum) of fwhm (pixels, geometric "
            "mean of the axes), fwhm_major, eccentricity (sqrt(1 - (b/a)^2); below 0.4 hardly "
            "visible), axis_ratio, hfd, beta and residual; background, noise, weight (for "
            "comparing frames of one target), arcsec_per_pixel and scale_source (null without a "
            "scale). \"zones\": per zone of a grid x grid grid, row by row from the top left, "
            "its rectangle, stars, fwhm, eccentricity, hfd. \"evaluation\": a robust fit of FWHM "
            "over the field and of the elongations: centre_fwhm, corner_fwhm (top left, top "
            "right, bottom left, bottom right), tilt (best to worst corner, pixels) with "
            "tilt_error and tilt_direction (degrees from the x axis towards y, where the stars "
            "grow), curvature (how much wider the stars are at the corners than at the centre, "
            "without the tilt and the difference of two sides), two_sides, shared_elongation "
            "(tracking) with "
            "shared_direction, radial_elongation (negative: tangential), \"findings\" (kind, "
            "strength, size, share, direction; a finding needs 10 % of the median FWHM or an "
            "eccentricity of 0.4, and 3 standard errors) and \"verdict\" in plain English. "
            "\"stars\" lists the brightest stars, as many as asked. One frame in focus cannot "
            "tell on which side of the focus a part of the field lies.") +
            mcp_credits_text(star_field_credits()),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("profile"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("gaussian"), QStringLiteral("moffat")}},
                          {QStringLiteral("default"), QStringLiteral("gaussian")},
                          {QStringLiteral("description"),
                           QStringLiteral("The profile fitted to each star.")}}},
             {QStringLiteral("beta"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 1.5},
                          {QStringLiteral("maximum"), 10},
                          {QStringLiteral("description"),
                           QStringLiteral("A fixed Moffat exponent; without it beta is fitted "
                                          "per star. Needs the profile moffat.")}}},
             {QStringLiteral("grid"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("integer")},
                  {QStringLiteral("minimum"), 2},
                  {QStringLiteral("maximum"), 9},
                  {QStringLiteral("default"), 3},
                  {QStringLiteral("description"), QStringLiteral("The zones: grid x grid.")}}},
             {QStringLiteral("stars"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), 1000},
                          {QStringLiteral("default"), 0},
                          {QStringLiteral("description"),
                           QStringLiteral("How many of the brightest stars to list, each with "
                                          "position, flux, fwhm, eccentricity, angle, hfd, "
                                          "beta, signal_to_noise and use.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Inspect stars"), true)));

    definitions.append(tool(
        QStringLiteral("inspect_illumination"), QStringLiteral("Inspect illumination"),
        QStringLiteral(
            "Measures how evenly the image as it is now is illuminated, as the Field "
            "Illumination window does; changes nothing. The sky background is measured on a "
            "grid of cells (each the clipped median of its samples) and a radial falloff about "
            "a free centre times a plane is fitted to it. situation is light (an uncalibrated "
            "light), flat (a master flat), corrected (a flat-corrected light) or stack (a stack "
            "of frames, described as it is: its zero point is not known, its errors are lower "
            "limits, dust in it is blurred, a mosaic has no single falloff, and whether its "
            "frames were divided by a flat is said only where its header says so); without it, "
            "the header tells (IMAGETYP, the calibration HISTORY, NCOMBINE, STACKCNT, NSTACK, "
            "SNAPSHOT, STACKED). offset is an open master bias or dark subtracted from a light "
            "first (not for a stack); without one, and unless the header says one was "
            "subtracted, the falloff is a lower bound. flat is the open master flat of a "
            "corrected image or a stack; without it, the flat is looked for: the file the "
            "calibration HISTORY names, else the only master flat that fits (size, channels, "
            "and where both headers say them binning, camera, filter), in the image file's "
            "folder, the folder above and their subfolders for masters and calibration files; of "
            "several that fit none is taken, and flat_search lists them: give one as flat_file "
            "to choose it. The background is then fitted against the flat's shape plus a plane, "
            "which tells whether the flat corrected too much or too little; a flat of another "
            "size is not compared. Returns the situation and what the header says (stack, "
            "frames, flat_divided, mosaic), where the flat came from (flat_origin chosen, named "
            "or found; flat_place beside, beside_folder, above or above_folder; flat_search), "
            "\"overall\" and per channel or place of "
            "the colour filter array \"parts\" (falloff: the mean of the corners as a share, 0.1 "
            "being 10 % darker than the image centre, with falloff_error; corners top left, top "
            "right, bottom left, bottom right; centre_x, centre_y in pixels with errors, "
            "centre_known, centre_confounded; tilt and tilt_direction in degrees from the x "
            "axis towards y; tiles, 3 x 3 medians over the centre tile; radial, diagonal_down "
            "and diagonal_up profiles as [position in half diagonals, share]), dust (x, y, "
            "diameter, depth), brighter_patches, \"correction\" (null without a flat; error at "
            "the dimmest part of the flat, positive over-corrected, with error_error; offset in "
            "data units that would explain it; problem when it cannot be judged), \"findings\" "
            "(kind, size, error, direction, detail, sentence) and \"verdict\" in plain English. "
            "A falloff is named from 2 % (slight; marked from 10 %, strong from 25 %), a "
            "correction error from 0.5 % and 3 standard errors."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("situation"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("light"), QStringLiteral("flat"),
                                      QStringLiteral("corrected"), QStringLiteral("stack")}},
                          {QStringLiteral("description"),
                           QStringLiteral("What the image is; without it, the header tells.")}}},
             {QStringLiteral("flat"),
              image_property(QStringLiteral("An open master flat for the correction test: its "
                                            "id or name, as for image."))},
             {QStringLiteral("flat_file"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("One of the flat files the search lists in "
                                          "flat_search.candidates, by its path or file name, "
                                          "to choose it; no other file is read.")}}},
             {QStringLiteral("offset"),
              image_property(QStringLiteral("An open master bias or dark of the image's size, "
                                            "subtracted from a light first: its id or name."))},
             {QStringLiteral("cells"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("integer")},
                  {QStringLiteral("minimum"), 16},
                  {QStringLiteral("maximum"), 128},
                  {QStringLiteral("default"), 48},
                  {QStringLiteral("description"), QStringLiteral("Cells along the longer side.")}}},
             {QStringLiteral("dust"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), true},
                          {QStringLiteral("description"),
                           QStringLiteral("Whether to look for dust shadows.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Inspect illumination"), true)));

    definitions.append(
        tool(QStringLiteral("list_processes"), QStringLiteral("List processes"),
             QStringLiteral("Lists every process Starbench can apply, with its identifier, label, "
                            "one-sentence summary, its parameters and whether it has a GPU "
                            "implementation. describe_process describes one, compactly unless "
                            "asked for everything."),
             object_schema({}), annotations(QStringLiteral("List processes"), true)));

    definitions.append(tool(
        QStringLiteral("describe_process"), QStringLiteral("Describe a process"),
        QStringLiteral(
            "Describes a process. By default compactly, so that the first call about a process "
            "stays small: identifier, label, summary, whether it keeps the size and has a GPU "
            "implementation, and per parameter its identifier, label, type, default, minimum and "
            "maximum, unit, the identifiers of its options (above %1 options only "
            "options_count), the most bytes of a text with the count of its reference "
            "(reference_count), and when it is used (used_when: the choice and its options, or "
            "the boolean on or off, that its use depends on, with all and any where several "
            "do). detail \"full\" gives everything: what it does and when to use it, the free "
            "programs whose method or code it takes up (credits), the help texts, steps, "
            "scales and groups, the options with their help, the examples and reference of "
            "texts, and the JSON Schema of the parameters as apply_process takes them. "
            "choices_of lists the choices of one parameter instead: the options of a choice, "
            "or the reference of a text (the functions and names of pixel_math's expression), "
            "narrowed by filter. Both forms give takes_out, the part the process takes out with "
            "its defaults (for keep_removed of apply_process), and fits_model, the model it "
            "fits (for keep_model); null for none.")
            .arg(mcp_listed_options),
        object_schema(
            {{QStringLiteral("process"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("string")},
                  {QStringLiteral("enum"), processes},
                  {QStringLiteral("description"), QStringLiteral("Identifier of the process.")}}},
             {QStringLiteral("detail"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("compact"), QStringLiteral("full")}},
                          {QStringLiteral("default"), QStringLiteral("compact")},
                          {QStringLiteral("description"),
                           QStringLiteral("compact: what a call needs to set the parameters; full: "
                                          "everything.")}}},
             {QStringLiteral("choices_of"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("minLength"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The identifier of a choice or text parameter whose "
                                          "options or reference to list, with their help, in "
                                          "place of the description.")}}},
             {QStringLiteral("filter"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("With choices_of: only the choices whose identifier, "
                                          "label, usage, help or group holds this text, without "
                                          "regard to case.")}}}},
            {QStringLiteral("process")}),
        annotations(QStringLiteral("Describe a process"), true)));

    QJsonObject apply_schema = object_schema(
        {{QStringLiteral("image"), image_property()},
         {QStringLiteral("process"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                      {QStringLiteral("enum"), processes},
                      {QStringLiteral("description"),
                       QStringLiteral("Identifier of the process (list_processes).")}}},
         {QStringLiteral("parameters"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                      {QStringLiteral("description"),
                       QStringLiteral("Values by parameter identifier; parameters left out keep "
                                      "their defaults. Values outside the allowed range are "
                                      "refused, never clamped. describe_process lists them.")}}},
         {QStringLiteral("device"),
          QJsonObject{
              {QStringLiteral("type"), QStringLiteral("string")},
              {QStringLiteral("enum"), QJsonArray{QStringLiteral("cpu"), QStringLiteral("gpu")}},
              {QStringLiteral("description"),
               QStringLiteral("Where to run it: the CPU (the reference) or the GPU "
                              "device; by default the device chosen in Starbench's "
                              "Device menu.")}}},
         {QStringLiteral("background"),
          background_property(QStringLiteral("the step"), QStringLiteral("cancel_step stops it"))},
         {QStringLiteral("accuracy"),
          QJsonObject{
              {QStringLiteral("type"), QStringLiteral("string")},
              {QStringLiteral("enum"),
               QJsonArray{QStringLiteral("reference"), QStringLiteral("fast")}},
              {QStringLiteral("default"), QStringLiteral("reference")},
              {QStringLiteral("description"),
               QStringLiteral("On a GPU device: reference gives the CPU's result to the last "
                              "bit or within the tolerance of the GPU implementation "
                              "(describe_process); fast computes a process whose fast variant "
                              "may be kept (masked_stretch) as the Apply button does, in "
                              "32-bit floating point within that variant's declared tolerance. "
                              "Other processes are computed with the reference either "
                              "way.")}}}},
        {QStringLiteral("image"), QStringLiteral("process")});
    // The parameters of each process, generated from its declaration.
    QJsonArray per_process;
    for (const Process* process : all_processes()) {
        const QString identifier = to_qstring(process->declaration().identifier);
        per_process.append(QJsonObject{
            {QStringLiteral("if"),
             QJsonObject{{QStringLiteral("properties"),
                          QJsonObject{{QStringLiteral("process"),
                                       QJsonObject{{QStringLiteral("const"), identifier}}}}},
                         {QStringLiteral("required"), QJsonArray{QStringLiteral("process")}}}},
            {QStringLiteral("then"),
             QJsonObject{{QStringLiteral("properties"),
                          QJsonObject{{QStringLiteral("parameters"),
                                       mcp_parameters_schema(process->source_declaration())}}}}}});
    }
    apply_schema.insert(QStringLiteral("allOf"), per_process);
    // What becomes of a fitted model belongs to apply_process alone.
    QJsonObject apply_tool_schema = apply_schema;
    QJsonObject apply_properties = apply_tool_schema.value(QStringLiteral("properties")).toObject();
    apply_properties.insert(
        QStringLiteral("keep_model"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("enum"),
             QJsonArray{QStringLiteral("none"), QStringLiteral("separate_image"),
                        QStringLiteral("layer")}},
            {QStringLiteral("default"), QStringLiteral("none")},
            {QStringLiteral("description"),
             QStringLiteral("For a process that fits a model to the image (the background of "
                            "gradient_removal with result corrected): none corrects the image; "
                            "separate_image corrects it and opens the model as a new image; layer "
                            "leaves the active layer as it is and lays the correction above it as "
                            "a new layer with the blend mode subtract or divide, one step of the "
                            "history, which merging down turns into the corrected image.")}});
    apply_properties.insert(
        QStringLiteral("common_area"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("boolean")},
            {QStringLiteral("default"), false},
            {QStringLiteral("description"),
             QStringLiteral("For crop only, as its To the Area All Frames Cover button does: "
                            "crops to the area all frames of a stack cover, the rectangle that "
                            "integrate_frames and drizzle_frames record in the header (CAREAX "
                            "and the others), or for an image that records none the largest "
                            "rectangle whose pixels all hold values (NaN at the edge, as "
                            "join_fields leaves it, or a border of exact zeros where the "
                            "picture has none). The step is a rectangle crop in pixels, which "
                            "undo takes back; the parameters returned give the rectangle. An "
                            "image whose border cannot be told from the picture is refused.")}});
    QStringList taking_out;
    for (const Process* process : all_processes()) {
        if (process->takes_out(process->default_parameters())) {
            taking_out << to_qstring(process->declaration().identifier);
        }
    }
    apply_properties.insert(
        QStringLiteral("keep_removed"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("enum"),
             QJsonArray{QStringLiteral("discarded"), QStringLiteral("layer_added"),
                        QStringLiteral("layer_screened"), QStringLiteral("image_added"),
                        QStringLiteral("image_screened")}},
            {QStringLiteral("default"), QStringLiteral("discarded")},
            {QStringLiteral("description"),
             QStringLiteral(
                 "For a process that takes a part out of the image with these parameters (%1; "
                 "describe_process names the part in takes_out), as the window's setting for "
                 "that part does: what becomes of the part. discarded: not kept. layer_added, "
                 "layer_screened: as a layer above the layer the process acts on, from the same "
                 "run, so that both together show the image as it was; two more steps of the "
                 "history, the acted-on layer stays active, and kept_part names the layer. "
                 "image_added, image_screened: as a separate image, opened unsaved and named in "
                 "opened_images. Added: the image minus the result, to put back with the blend "
                 "mode Add; fits a linear image. Screened: the part that the blend mode Screen "
                 "puts back; fits a stretched image. Refused for a process that takes nothing "
                 "out with these parameters, together with keep_model or new_image, and while "
                 "the image's target is not the pixels of a layer (a mask, or an adjustment "
                 "layer), as keep_model is.")
                 .arg(taking_out.join(QStringLiteral(", ")))}});
    apply_properties.insert(
        QStringLiteral("all_layers"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("boolean")},
            {QStringLiteral("default"), false},
            {QStringLiteral("description"),
             QStringLiteral(
                 "As the window's choice All layers in its target line: applies the process to "
                 "the pixels of every pixel layer of the image as one step of the history, which "
                 "one undo takes back, instead of to the active layer. Adjustment layers are "
                 "skipped, hidden layers and layers in groups included, masks stay untouched, "
                 "the selection limits every layer alike, and a process that measures the image "
                 "measures each layer for itself. Refused for a process that makes a selection, "
                 "changes only the header or changes the size (which acts on every layer "
                 "already), while the active layer's mask is chosen, and together with "
                 "keep_model, keep_removed, common_area or new_image. convert_to_srgb always "
                 "acts so, whatever is given here, and the selection does not limit it.")}});
    apply_properties.insert(
        QStringLiteral("new_image"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("boolean")},
            {QStringLiteral("default"), false},
            {QStringLiteral("description"),
             QStringLiteral(
                 "For pixel_math, lrgb_combination, dual_band_separation and field_join: makes "
                 "new images instead of changing the image, as the window's Result that makes a "
                 "new image does. pixel_math computes the expression on the image into a new "
                 "image of its size (named <image>_pixel_math): grey where by_channel gives one "
                 "value, colour where it gives three, so three grey images make a colour image; "
                 "lrgb_combination makes a colour image (LRGB) from the images its parameters "
                 "name, without an image to start from; dual_band_separation opens H-alpha and "
                 "O III of the colour image as two grey images (<image>_Ha, <image>_OIII); "
                 "field_join joins the open images its parameters name into a mosaic (Mosaic), "
                 "as join_fields does. The image, where one is given, stays as it is, and no "
                 "history changes. Returns the new images (images, with the information of "
                 "list_images) and opened_images. device, accuracy, keep_model, keep_removed and "
                 "common_area do not apply. combine_channels mixes channels with weights, colours "
                 "or a palette.")}});
    apply_properties.insert(
        QStringLiteral("name"),
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("minLength"), 1},
            {QStringLiteral("description"),
             QStringLiteral("With new_image: the name of the new image in place of the one it "
                            "would get, made unique as every new image's name is (\"M42 2\"); "
                            "for dual_band_separation it stands for the image's name in "
                            "<name>_Ha and <name>_OIII.")}});
    apply_tool_schema.insert(QStringLiteral("properties"), apply_properties);
    // The image may be left out with new_image for lrgb_combination and field_join.
    apply_tool_schema.insert(QStringLiteral("required"), QJsonArray{QStringLiteral("process")});
    definitions.append(tool(
        QStringLiteral("apply_process"), QStringLiteral("Apply a process"),
        QStringLiteral(
            "Applies a process to the image as a new step of its history, exactly as the "
            "Apply button of a process window does; the user sees it and can undo it (so can "
            "the undo tool). Acts on the image's active layer, or with all_layers on every "
            "pixel layer as one step, as convert_to_srgb always does. Returns when the step has "
            "finished: its duration, the device, and the new statistics of the image; or why it "
            "failed, in which case the image is unchanged. With background true it returns as "
            "soon as the step has started, and step_result gives this answer afterwards. image is "
            "required except with "
            "new_image for lrgb_combination and field_join. The images the step opened (the "
            "model of keep_model separate_image, the part of keep_removed image_added or "
            "image_screened, the new images of new_image) are named in opened_images, as in "
            "every result that opens images. Refused while another step runs on "
            "the image (try again when list_images shows it is no longer busy). A process that "
            "reads other images (the reference of linear_fit; the luminance, red, green and blue "
            "of lrgb_combination, each optional; the source of add_narrowband, a one-channel "
            "image put in a colour by hue and strength into the colour image; the images that "
            "the expression of pixel_math "
            "names as image(\"name\"), with a quotation mark in the name doubled) reads open "
            "images by the names its parameters give. linear_fit returns what it fitted (found): "
            "the line offset + scale x of each "
            "channel, with the mean absolute deviation and the number of pairs of samples. "
            "dual_band_separation returns what it measured and solved (dual_band): the matrix, "
            "the backgrounds, noise and weights of red, green and blue, the factors of the "
            "solution, the noise of H-alpha and O III and how much the separation multiplied "
            "it, and warnings. statistical_stretch returns what its black points clipped "
            "(black_points): per black point its subject (image, red, green, blue, channel N, "
            "linked or luminance), the black point, the samples above 0 at or below it, which "
            "became black (clipped; pixels for the luminance), the samples above 0 it was "
            "measured on (counted) and clipped / counted (share). "
            "detail_preserving_stretch returns what it measured (measured_stretch): the offsets "
            "of the channels for a neutral sky, the sky and noise of the brightness, the black "
            "point, the sky after it (background), the midtone that brings it to the target, the "
            "knee of the adaptation and whether the image was left as it was (unchanged). "
            "gradient_removal with the polynomial model, unless the result is the background "
            "model, returns the check of its background model (background_model): the degree, per "
            "channel the noise width, the range of "
            "the model, how far the darkest cells lie below it (depth) and whether it warned, "
            "and the warnings: a model that may hold light of an object, such as a nebula "
            "that fills the frame, with what to try. "
            "halo_removal returns what it measured (halo), of the first star with the warnings "
            "of the whole run: its index in the list (Star x and Star y, then the positions of "
            "more_stars) and place in the order of measurement, the index of an earlier position "
            "that found the same star (same_as, else null), with star_shape shared whether it "
            "follows the shared shape, on how many rings its amplitude was measured and how much "
            "worse that shape fits its rings (shape_misfit), whether it measured, whether a star "
            "stood at the position and was clipped, the star's and the halo's centre, the core "
            "radius, the reach and whether it was found, the radius of the blend from the rings "
            "to the fit, whether the power law was fitted and its exponent alpha and radius r0 "
            "(null without a fit; of the shared shape, or of the first channel with independent "
            "channels), whether the channels share one shape, per channel (null for "
            "what was not measured) its own fit (fitted, alpha, r0, blend_radius), the "
            "amplitude, background, noise, the shares "
            "of rings capped, of pixels clamped and of pixels below the background within and "
            "beyond the reach, per ring its radii, pixels and per channel the median, mode, fit, "
            "cap (null where too few pixels), noise and model, with shared channels the median "
            "of the summed channels the shape was measured from and the shape's fit "
            "(shared_median, shared_fit; null otherwise), with Reflection disc per ring the "
            "disc's part per channel (disc; empty without the option), the disc (null without "
            "the option): where it was sought (start_x, start_y, bound), whether its edge stood "
            "out and whether it was found and subtracted, its centre, outer and inner radius and "
            "softness, the edge's significance, per channel the amplitude subtracted, the "
            "amplitude fitted, its significance and the share capped, and whether it ended at "
            "its bound or at the largest radius, and the warnings; then stars (the same for "
            "every star of the list, each with its own warnings), passes, settled and change "
            "(how the stars were separated: each measured with the models of the others taken "
            "out until no model changed by more than half a noise width), and shape (null "
            "without star_shape shared: whether it was used, the stars sharing it, per channel "
            "alpha and r0). "
            "continuum_subtraction returns what it measured from the stars "
            "(continuum): per candidate (a grey continuum image, or a channel of a colour one) "
            "the weight with its error and its share of the stars' continuum, the counts of the "
            "stars used and left out with the reasons, the scatter, the alignment and star size "
            "of each continuum image, the blur that matched the star sizes, the share of the "
            "line and the cautions; the parameters returned hold the weights as given. "
            "flux_calibration returns what it measured (flux_calibration): the system (AB), the "
            "pixel scale, per channel the zero point and its error in magnitudes, the janskys "
            "of a star whose samples sum to 1, the pivot wavelength, the passband, the slope, "
            "the scatter, the aperture correction and the sky's brightness in mag/arcsec^2 "
            "(null where the background was taken off), the counts of stars and the warnings; "
            "the image's header holds the zero points (PHOTZP, or PHOTZP_R, PHOTZP_G and "
            "PHOTZP_B). "
            "A bridge whose tool takes samples from 0 to 1 only (rc_astro_*, "
            "starnet_star_removal, deepsnr_noise_reduction) limits the image to that range before "
            "the tool sees it; where that changed samples, it returns sample_range: kind "
            "limited, the tool, the counts of the samples above 1 (above, with the highest), "
            "below 0 (below, with the lowest), infinite and without a value (without_value) "
            "that it changed, and the warnings: what lay beyond 0 to 1 is lost to the tool's "
            "result, with what to do. pixel_math, whose result is not clipped, returns "
            "sample_range with kind computed where the expression gave samples outside 0 to 1 "
            "(with the same counts, over the whole image before any selection), or infinite "
            "samples or samples without a value where the samples it names had values; the "
            "warnings say how to keep the result within 0 to 1. With new_image the result of "
            "pixel_math holds sample_range too."),
        apply_tool_schema,
        annotations(QStringLiteral("Apply a process"), false, false, false, true)));

    QJsonArray selecting;
    for (const Process* process : all_processes()) {
        if (process->declaration().makes_selection) {
            selecting.append(to_qstring(process->declaration().identifier));
        }
    }
    QJsonArray combination_names;
    for (const auto& entry : combinations) {
        combination_names.append(QString::fromLatin1(entry.first));
    }
    QJsonObject select_schema = apply_schema;
    QJsonObject select_properties = select_schema.value(QStringLiteral("properties")).toObject();
    QJsonObject select_process = select_properties.value(QStringLiteral("process")).toObject();
    select_process.insert(QStringLiteral("enum"), selecting);
    select_properties.insert(QStringLiteral("process"), select_process);
    select_properties.insert(
        QStringLiteral("combination"),
        QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                    {QStringLiteral("enum"), combination_names},
                    {QStringLiteral("default"), QStringLiteral("replace")},
                    {QStringLiteral("description"),
                     QStringLiteral("How the new weights r combine with the selection's weights "
                                    "s: replace (r), add (s + (1 - s) r), subtract (s (1 - r)), "
                                    "intersect (s r). Without a selection r is taken.")}});
    select_properties.insert(
        QStringLiteral("result"),
        QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                    {QStringLiteral("enum"),
                     QJsonArray{QStringLiteral("selection"), QStringLiteral("mask_image")}},
                    {QStringLiteral("default"), QStringLiteral("selection")},
                    {QStringLiteral("description"),
                     QStringLiteral("selection makes the image's selection; mask_image opens "
                                    "the selection as a new grey image instead and leaves the "
                                    "image as it is (combination must then be replace).")}});
    select_schema.insert(QStringLiteral("properties"), select_properties);
    definitions.append(tool(
        QStringLiteral("make_selection"), QStringLiteral("Make a selection"),
        QStringLiteral(
            "Makes the image's selection (its mask: a weight from 0 to 1 per pixel that limits "
            "where later processes act; 1 acts fully, 0 protects) with a process that makes a "
            "selection, such as star_selection or brightness_selection, as a new step of its "
            "history, exactly as the Selection menu does. The image's pixels do not change. The "
            "new selection is switched on. Look at it with render_view and selection \"tint\" "
            "or \"only\". Refused while another step runs on the image. With result "
            "\"mask_image\" the image stays as it is and the selection the process would make "
            "(as replace makes it) opens as a new grey image of the image's size, white where it "
            "selects: a mask image to work on with any process and attach again with "
            "set_mask_from_image or change_selection from_image; then the new image's id and "
            "description are returned."),
        select_schema, annotations(QStringLiteral("Make a selection"), false)));
    definitions.append(tool(
        QStringLiteral("selection_as_image"), QStringLiteral("Selection as image"),
        QStringLiteral(
            "Opens the image's selection, as it acts (inverted, feathered, combined), as a new "
            "grey image of the image's size, white where it selects, as Selection > Selection as "
            "Image does: a mask image to work on with any process and attach again. The image "
            "keeps its selection and gets no step. The new image has the image's header "
            "keywords, no file, is named \"<image>_selection\" (with a number in brackets if "
            "taken) and becomes the active image. Refused without a selection. Returns the new "
            "image's id and description."),
        object_schema({{QStringLiteral("image"), image_property()}}, {QStringLiteral("image")}),
        annotations(QStringLiteral("Selection as image"), false)));
    definitions.append(tool(
        QStringLiteral("change_selection"), QStringLiteral("Change the selection"),
        QStringLiteral(
            "Changes the image's selection as a new step of its history, as the Selection menu "
            "does: invert it, clear (remove) it, enable or disable it (a disabled selection is "
            "kept but processes act everywhere), feather its edges (a Gaussian blur of radius "
            "0.3 to 5000 px), grow or shrink it (by 0.5 to 100 px), or from_image: set it from "
            "the grey of another open image of the same size (source), stored, not linked."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("action"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("invert"), QStringLiteral("clear"),
                                      QStringLiteral("enable"), QStringLiteral("disable"),
                                      QStringLiteral("feather"), QStringLiteral("grow"),
                                      QStringLiteral("shrink"), QStringLiteral("from_image")}},
                          {QStringLiteral("description"), QStringLiteral("What to do.")}}},
             {QStringLiteral("radius"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("description"),
                           QStringLiteral("Pixels; for feather, grow and shrink.")}}},
             {QStringLiteral("source"),
              image_property(QStringLiteral("For from_image: the image whose grey becomes the "
                                            "selection, by its id or name (list_images)."))}},
            {QStringLiteral("image"), QStringLiteral("action")}),
        annotations(QStringLiteral("Change the selection"), false)));

    const auto coordinate = [](const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                           {QStringLiteral("minimum"), -starbench::largest_shape_coordinate},
                           {QStringLiteral("maximum"), starbench::largest_shape_coordinate},
                           {QStringLiteral("description"), description}};
    };
    const auto extent = [] {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("number")},
            {QStringLiteral("minimum"), 0},
            {QStringLiteral("maximum"), starbench::largest_shape_coordinate},
            {QStringLiteral("description"), QStringLiteral("Pixels; rectangle, ellipse.")}};
    };
    definitions.append(tool(
        QStringLiteral("select_shape"), QStringLiteral("Select a shape"),
        QStringLiteral(
            "Makes the image's selection from a shape, as the selection tools of the image "
            "window do (rectangle, ellipse, polygon lasso), as a new step of its history that "
            "the user can undo. Coordinates are image pixels: x to the right, y downwards, "
            "(0, 0) is the top left corner of the image and pixel (i, j) is the square from "
            "(i, j) to (i + 1, j + 1), so a rectangle at left 0, top 0 of the image's width and "
            "height selects everything. Each pixel gets the fraction of its square inside the "
            "shape (soft, anti-aliased edges); parts outside the image are left out. A polygon "
            "is closed from its last corner to its first and may cross itself (inside by the "
            "non-zero winding rule). feather softens the edges with a Gaussian blur of that "
            "radius. The image's pixels do not change; the new selection is switched on. Look "
            "at it with render_view and selection \"tint\". Refused while another step runs "
            "on the image."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("shape"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("rectangle"), QStringLiteral("ellipse"),
                                      QStringLiteral("polygon")}},
                          {QStringLiteral("description"),
                           QStringLiteral("rectangle and ellipse take left, top, width and "
                                          "height (the ellipse fills that rectangle, its axes "
                                          "along x and y); polygon takes points.")}}},
             {QStringLiteral("left"), coordinate(QStringLiteral("Pixels; rectangle, ellipse."))},
             {QStringLiteral("top"), coordinate(QStringLiteral("Pixels; rectangle, ellipse."))},
             {QStringLiteral("width"), extent()},
             {QStringLiteral("height"), extent()},
             {QStringLiteral("points"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                          {QStringLiteral("minItems"), 3},
                          {QStringLiteral("maxItems"), McpTools::most_shape_points},
                          {QStringLiteral("items"),
                           QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                       {QStringLiteral("prefixItems"),
                                        QJsonArray{coordinate(QStringLiteral("x")),
                                                   coordinate(QStringLiteral("y"))}},
                                       {QStringLiteral("minItems"), 2},
                                       {QStringLiteral("maxItems"), 2},
                                       {QStringLiteral("items"), false}}},
                          {QStringLiteral("description"),
                           QStringLiteral("For polygon: the corners in order as [x, y] pairs of "
                                          "pixels.")}}},
             {QStringLiteral("feather"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("anyOf"), feather_values},
                          {QStringLiteral("default"), 0},
                          {QStringLiteral("description"),
                           QStringLiteral("Radius (standard deviation) of the Gaussian blur "
                                          "that softens the edges, 0.3 to 5000 pixels; 0 for "
                                          "sharp edges.")}}},
             {QStringLiteral("combination"),
              select_properties.value(QStringLiteral("combination"))}},
            {QStringLiteral("image"), QStringLiteral("shape")}),
        annotations(QStringLiteral("Select a shape"), false)));

    definitions.append(tool(
        QStringLiteral("history"), QStringLiteral("Image history"),
        QStringLiteral(
            "The steps of the image's history, oldest first, each with its description, kind, "
            "process and parameters (for process steps), whether it is applied (steps after "
            "the position were undone and can be redone) and where its state is kept (memory, "
            "disk, recomputed or unavailable); the current position; and what the first state "
            "is (start: \"Opened\", or \"Copy of <name>\" for a copy made with "
            "duplicate_image, followed by \" (history of <name>)\" for a copy that took the "
            "history along)."),
        object_schema({{QStringLiteral("image"), image_property()}}, {QStringLiteral("image")}),
        annotations(QStringLiteral("Image history"), true)));

    const QJsonObject count{{QStringLiteral("type"), QStringLiteral("integer")},
                            {QStringLiteral("minimum"), 1},
                            {QStringLiteral("maximum"), McpTools::most_moves},
                            {QStringLiteral("default"), 1},
                            {QStringLiteral("description"), QStringLiteral("Number of steps.")}};
    definitions.append(
        tool(QStringLiteral("undo"), QStringLiteral("Undo"),
             QStringLiteral("Undoes the last applied steps of the image's history, as Edit > Undo "
                            "does; several steps in one move, as a click in the history panel "
                            "does. The image becomes exactly as it was. If the state count steps "
                            "back cannot be restored any more, or the history has fewer steps, "
                            "goes as far back as it can and says why it stopped."),
             object_schema(
                 {{QStringLiteral("image"), image_property()}, {QStringLiteral("count"), count}},
                 {QStringLiteral("image")}),
             annotations(QStringLiteral("Undo"), false)));
    definitions.append(tool(
        QStringLiteral("redo"), QStringLiteral("Redo"),
        QStringLiteral("Redoes steps that were undone, as Edit > Redo does; several steps in one "
                       "move. A new step after an undo drops the undone steps, so there is "
                       "nothing to redo then. Stops early, and says why, as undo does."),
        object_schema(
            {{QStringLiteral("image"), image_property()}, {QStringLiteral("count"), count}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Redo"), false)));

    const auto integer = [](const QString& text, int minimum) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                           {QStringLiteral("minimum"), minimum},
                           {QStringLiteral("description"), text}};
    };
    definitions.append(tool(
        QStringLiteral("render_view"), QStringLiteral("Look at an image"),
        QStringLiteral(
            "A PNG picture of the image (or a region of it) as Starbench shows it: 8 bits per "
            "channel, grey for mono, the first three channels as RGB; with display_stretch "
            "(the default) a linear image is brightened for the screen by the rule of "
            "auto_stretch, without changing its data, as View > Display Stretch does, with the "
            "colour channels stretched together or each by itself as the image's window has "
            "them (View > Stretch Channels Together; linked_channels in the result); with "
            "display_stretch \"window\" the picture is brightened exactly as the image's window "
            "shows it now, automatic or set by hand (View > Adjust Display Stretch), or not at "
            "all where the window shows it as it is. Pixels "
            "without a value (NaN) are magenta. Reduced pictures average the pixels they "
            "cover; a small region is enlarged up to 8 times. The longest side is at most "
            "max_size. With selection \"tint\" the parts the selection protects are covered "
            "with red in proportion to how much they are protected; with \"only\" the "
            "picture shows the selection's weights as grey (white selected, black protected)."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("selection"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("none"), QStringLiteral("tint"),
                                      QStringLiteral("only")}},
                          {QStringLiteral("default"), QStringLiteral("none")},
                          {QStringLiteral("description"),
                           QStringLiteral("Show the image's selection over it (tint) or "
                                          "instead of it (only).")}}},
             {QStringLiteral("region"),
              object_schema({{QStringLiteral("x"), integer(QStringLiteral("Left column."), 0)},
                             {QStringLiteral("y"), integer(QStringLiteral("Top row."), 0)},
                             {QStringLiteral("width"), integer(QStringLiteral("Width."), 1)},
                             {QStringLiteral("height"), integer(QStringLiteral("Height."), 1)}},
                            {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("width"),
                             QStringLiteral("height")})},
             {QStringLiteral("max_size"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 16},
                          {QStringLiteral("maximum"), McpTools::largest_render},
                          {QStringLiteral("default"), default_render},
                          {QStringLiteral("description"),
                           QStringLiteral("Longest side of the picture in pixels.")}}},
             {QStringLiteral("display_stretch"),
              QJsonObject{
                  {QStringLiteral("enum"), QJsonArray{true, false, QStringLiteral("window")}},
                  {QStringLiteral("default"), true},
                  {QStringLiteral("description"),
                   QStringLiteral("Brighten a linear image for viewing. Turn it off "
                                  "for an image that is already stretched, to see its "
                                  "values as they are; \"window\" to see it with the "
                                  "display stretch of its window.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Look at an image"), true)));

    const auto sample_side = [](const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                           {QStringLiteral("minimum"), 1},
                           {QStringLiteral("maximum"), McpTools::largest_sample_region},
                           {QStringLiteral("default"), 1},
                           {QStringLiteral("description"), description}};
    };
    definitions.append(
        tool(QStringLiteral("get_sample_values"), QStringLiteral("Read sample values"),
             QStringLiteral("The raw sample values (32-bit floating point) of a pixel or a small "
                            "region of at most 16 x 16 pixels, per channel, row by row: "
                            "values[channel][row][column]. null marks a sample without a finite "
                            "value. Coordinates start at the top left pixel (0, 0)."),
             object_schema({{QStringLiteral("image"), image_property()},
                            {QStringLiteral("x"), integer(QStringLiteral("Left column."), 0)},
                            {QStringLiteral("y"), integer(QStringLiteral("Top row."), 0)},
                            {QStringLiteral("width"), sample_side(QStringLiteral("Width."))},
                            {QStringLiteral("height"), sample_side(QStringLiteral("Height."))}},
                           {QStringLiteral("image"), QStringLiteral("x"), QStringLiteral("y")}),
             annotations(QStringLiteral("Read sample values"), true)));

    definitions.append(tool(
        QStringLiteral("line_profile"), QStringLiteral("Read a profile along a line"),
        QStringLiteral(
            "The values of the image along a line or a polyline (points), per channel, each "
            "averaged over width pixels across the line: to see how a gradient or a vignetting "
            "runs, how wide a filament, a halo or a star's wing is, or where a seam lies. The "
            "values are the linear samples of the composite, as image_statistics reads them, "
            "not the display stretch. Coordinates in pixels as select_shape takes them: x to the "
            "right, y downwards, the pixel at column i and row j covers i to i + 1 and j to "
            "j + 1, so the centre of the top left pixel is (0.5, 0.5); a point between the edge "
            "and the outer pixel centres takes the outer pixels' values, a point outside the "
            "image is not read. The path is sampled from its start every spacing pixels (one "
            "by default), widened to length / (most_samples - 1) for a long path so that there "
            "are at most most_samples (%1 by default); each sample reads ceil(width) points at "
            "right angles to the path, width / ceil(width) apart, by bilinear interpolation "
            "between pixel centres, and averages those that hold a number and, with selection, "
            "that the image's selection chooses (weight above 0, below 1 when inverted). "
            "Returns length, spacing (as used), across (points per sample) and samples, one "
            "row [distance, x, y, count, value per channel] per sample (values null where no "
            "point was counted, count 0). cross_at adds cross, the profile of a line "
            "cross_length long at right angles to the path at that distance along it, centred "
            "on it, from the left of the path to its right as one looks along it on the screen, "
            "with the same width, spacing and selection. Refuses an image that is shown reduced "
            "until its full image is ready.")
            .arg(McpTools::default_profile_samples),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("points"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("array")},
                  {QStringLiteral("items"),
                   QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                               {QStringLiteral("items"),
                                QJsonObject{{QStringLiteral("type"), QStringLiteral("number")}}},
                               {QStringLiteral("minItems"), 2},
                               {QStringLiteral("maxItems"), 2}}},
                  {QStringLiteral("minItems"), 2},
                  {QStringLiteral("maxItems"), static_cast<qint64>(profile_points_maximum)},
                  {QStringLiteral("description"),
                   QStringLiteral("The path: [x, y] pairs in pixels, 2 for a line, more for a "
                                  "polyline.")}}},
             {QStringLiteral("width"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), McpTools::smallest_profile_step},
                          {QStringLiteral("maximum"), profile_width_maximum},
                          {QStringLiteral("default"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("Pixels across the path over which each value is "
                                          "averaged.")}}},
             {QStringLiteral("spacing"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), McpTools::smallest_profile_step},
                          {QStringLiteral("maximum"), McpTools::largest_profile_length},
                          {QStringLiteral("default"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("Pixels between samples along the path, widened for "
                                          "a long path (most_samples).")}}},
             {QStringLiteral("most_samples"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 2},
                          {QStringLiteral("maximum"), static_cast<qint64>(profile_samples_maximum)},
                          {QStringLiteral("default"), McpTools::default_profile_samples},
                          {QStringLiteral("description"),
                           QStringLiteral("The most samples along the path (and across, for "
                                          "cross).")}}},
             {QStringLiteral("selection"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Count only the points the image's selection "
                                          "chooses.")}}},
             {QStringLiteral("cross_at"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), McpTools::largest_cross_at},
                          {QStringLiteral("description"),
                           QStringLiteral("A distance along the path, in pixels from its start, "
                                          "for a cross profile there.")}}},
             {QStringLiteral("cross_length"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), McpTools::smallest_profile_step},
                          {QStringLiteral("maximum"), McpTools::largest_profile_length},
                          {QStringLiteral("default"), McpTools::default_cross_length},
                          {QStringLiteral("description"),
                           QStringLiteral("With cross_at: the length of the cross line in "
                                          "pixels.")}}}},
            {QStringLiteral("image"), QStringLiteral("points")}),
        annotations(QStringLiteral("Read a profile along a line"), true)));

    definitions.append(tool(
        QStringLiteral("list_layers"), QStringLiteral("List layers"),
        QStringLiteral(
            "The layers of the image from the top of the stack to the bottom, as the layers "
            "panel shows them: id, name, kind (pixel; adjustment with its process and "
            "parameters, computed live on the layers below it; or group), position in the "
            "whole stack (0 is the bottom), parent (the id of the group it is in, 0 at the top "
            "level), depth (the number of groups it is in), index (its place among the layers of "
            "its group, 0 at the bottom: what change_layer move takes), visible, mask_enabled "
            "(false while its mask is switched off, so that it shows as without it; true without "
            "a mask), opacity (0 to 1), blend_mode, clipped, whether it has a mask, and which "
            "layer is active; a group "
            "also has layers, the number of layers directly in it. A group's layers follow it in "
            "the list. They act on what lies below the group as if they were not grouped; the "
            "group then mixes their result with what lies below it by its opacity and mask, and "
            "a hidden group shows nothing of them. A layer that is clipped to the layer below it "
            "(clipped true, with base, the id of the nearest layer below it in its group that is "
            "not clipped) acts only on its base's content and shows only where the base shows: "
            "the content starts as the base's own samples (for an adjustment base, its process "
            "on what lies below it), each clipped layer from the bottom up changes it as a layer "
            "changes what lies below it, and the base then mixes the content into what lies "
            "below it by its own blend mode, opacity and mask. A hidden base hides its clipped "
            "layers too. Processes (apply_process) act on the target: the active layer's pixels, "
            "its mask when the mask is selected, or, for an active adjustment "
            "layer or group, the nearest pixel layer below it in the list. To keep the layers "
            "editable, use save_image with a .xisf path and project true."),
        object_schema({{QStringLiteral("image"), image_property()}}, {QStringLiteral("image")}),
        annotations(QStringLiteral("List layers"), true)));

    QJsonArray adjustable;
    QJsonArray per_adjustment;
    for (const Process* process : all_processes()) {
        if (!suits_adjustment_layer(process->declaration())) {
            continue;
        }
        const QString identifier = to_qstring(process->declaration().identifier);
        adjustable.append(identifier);
        per_adjustment.append(QJsonObject{
            {QStringLiteral("if"),
             QJsonObject{{QStringLiteral("properties"),
                          QJsonObject{{QStringLiteral("process"),
                                       QJsonObject{{QStringLiteral("const"), identifier}}}}},
                         {QStringLiteral("required"), QJsonArray{QStringLiteral("process")}}}},
            {QStringLiteral("then"),
             QJsonObject{{QStringLiteral("properties"),
                          QJsonObject{{QStringLiteral("parameters"),
                                       mcp_parameters_schema(process->source_declaration())}}}}}});
    }
    QJsonObject adjustment_schema = object_schema(
        {{QStringLiteral("image"), image_property()},
         {QStringLiteral("process"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                      {QStringLiteral("enum"), adjustable},
                      {QStringLiteral("description"),
                       QStringLiteral("Identifier of the process: one that keeps the image size "
                                      "and does not make a selection.")}}},
         {QStringLiteral("parameters"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                      {QStringLiteral("description"),
                       QStringLiteral("Values by parameter identifier, as apply_process takes "
                                      "them; parameters left out keep their defaults.")}}},
         {QStringLiteral("name"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                      {QStringLiteral("description"),
                       QStringLiteral("Name of the layer; by default the process's label.")}}},
         {QStringLiteral("clipped"),
          QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                      {QStringLiteral("default"), false},
                      {QStringLiteral("description"),
                       QStringLiteral("Clip the new layer to the layer below it (the active "
                                      "layer, or its base if that is clipped), so that it acts "
                                      "only on that layer's content and shows only where it "
                                      "shows, instead of on everything below it.")}}}},
        {QStringLiteral("image"), QStringLiteral("process")});
    adjustment_schema.insert(QStringLiteral("allOf"), per_adjustment);
    definitions.append(tool(
        QStringLiteral("add_adjustment_layer"), QStringLiteral("Add an adjustment layer"),
        QStringLiteral(
            "Adds an adjustment layer directly above the active layer, as Layer > New "
            "Adjustment Layer does, as a new step of the history: the process with its "
            "parameters is computed live on the composite of the layers below it, so the pixels "
            "below stay as they are and the parameters can be changed later (change_layer "
            "set_parameters). With clipped true it is clipped to the layer below it and acts "
            "only on that layer's content (see list_layers). A selection that is enabled becomes "
            "the "
            "mask of the layer, so that it acts only there, and is cleared; clear it first to "
            "get a layer without a mask. The new layer becomes the active "
            "layer. Returns its id and the layers; a layer of pixel_math whose result leaves 0 "
            "to 1 adds sample_range, as apply_process returns it (so does change_layer "
            "set_parameters)."),
        adjustment_schema, annotations(QStringLiteral("Add an adjustment layer"), false)));

    definitions.append(tool(
        QStringLiteral("add_group"), QStringLiteral("Add a group"),
        QStringLiteral(
            "Adds a group as one new step of the history, as Layer > New Group and Layer > Group "
            "Layer do: without layer, an empty group directly above the active layer, beside "
            "it; with layer, a group at the place of that layer that holds it. The layers "
            "of a group act on what lies below the group as if they were not grouped; the group "
            "then mixes their result with what lies below it by its opacity and mask. The group "
            "becomes the active layer. Move layers into or out of it with change_layer move "
            "(parent and index), remove it with change_layer ungroup (its layers stay, its "
            "opacity and mask are dropped) and make it one layer with change_layer merge_group. "
            "Returns its id and the layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("name"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("Name of the group; by default \"Group\", numbered "
                                          "if the name is taken.")}}},
             {QStringLiteral("layer"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The id of a layer (or group) to put into the new "
                                          "group, from list_layers.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Add a group"), false)));

    definitions.append(tool(
        QStringLiteral("add_layer_from_image"), QStringLiteral("Add a layer from another image"),
        QStringLiteral(
            "Adds a pixel layer directly above the active layer that holds the composite of "
            "another open image (source), as Layer > New Layer from Another Image does, as one "
            "step of the history: what the source's window shows without display stretch and "
            "preview, its visible layers flattened. The layer is a copy: changing or closing the "
            "source afterwards does not change it. The source must have the image's width and "
            "height and, where the headers of both give a pixel scale (an astrometric solution, "
            "else focal length and pixel size after binning, else PIXSCALE), the same scale "
            "within 1 %; otherwise it is refused with both sizes or scales, and the two images "
            "must be registered to each other first. A grey source goes into every channel of a "
            "colour image; a colour source goes into a grey image as its luminance (0.2126 R + "
            "0.7152 G + 0.0722 B). By default the layer is named after the source, normal and "
            "opaque. To put the stars of a star removal back onto the starless image, give "
            "blend_mode add for linear data or screen for stretched data. With clipped true the "
            "layer is clipped to the layer below it and shows only where that layer shows (see "
            "list_layers). The new layer becomes the active layer. Returns its id, the layers "
            "and as_grey: whether the source's colour became grey."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("source"),
              image_property(QStringLiteral("The image whose composite becomes the layer: its id "
                                            "or name, as for image."))},
             {QStringLiteral("name"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("Name of the layer; by default the source's name, "
                                          "numbered if a layer has it.")}}},
             {QStringLiteral("blend_mode"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"), QJsonArray::fromStringList(blend_modes())},
                          {QStringLiteral("default"), QStringLiteral("normal")},
                          {QStringLiteral("description"),
                           QStringLiteral("How the layer mixes with the layers below it: add "
                                          "for stars onto a linear starless image, screen onto "
                                          "a stretched one.")}}},
             {QStringLiteral("opacity"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), 1},
                          {QStringLiteral("default"), 1},
                          {QStringLiteral("description"), QStringLiteral("0 to 1.")}}},
             {QStringLiteral("clipped"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Clip the new layer to the layer below it.")}}}},
            {QStringLiteral("image"), QStringLiteral("source")}),
        annotations(QStringLiteral("Add a layer from another image"), false)));

    definitions.append(tool(
        QStringLiteral("set_mask_from_image"), QStringLiteral("Make a mask from another image"),
        QStringLiteral(
            "Makes the grey of another open image (source) of the same width and height the mask "
            "of a layer (by default the active layer; also an adjustment layer or a group), or "
            "replaces its mask, as Layer > Mask from Another Image does, as one step of the "
            "history: what the source's window shows without display stretch and preview, its "
            "visible layers flattened; a single channel as it is, a colour image by its "
            "luminance (0.2126 R + 0.7152 G + 0.0722 B), limited to 0 to 1, as a selection from "
            "another image is made. The layer shows where the source is bright. The mask is a "
            "copy: changing or closing the source afterwards does not change it. Returns the "
            "layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("source"),
              image_property(QStringLiteral("The image whose grey becomes the mask: its id or "
                                            "name, as for image."))},
             {QStringLiteral("layer"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The id of the layer, from list_layers; by default the "
                                          "active layer.")}}}},
            {QStringLiteral("image"), QStringLiteral("source")}),
        annotations(QStringLiteral("Make a mask from another image"), false)));

    definitions.append(tool(
        QStringLiteral("change_layer"), QStringLiteral("Change a layer"),
        QStringLiteral(
            "Changes a layer as the layers panel does, each as a new step of the history the user "
            "can undo (except set_active, which only chooses what processes act on, and show, "
            "hide, disable_mask and enable_mask, which only change what is looked at, add no step "
            "and keep what can be redone; undo and redo leave visibility and the switches of "
            "masks as they are): set_active (with mask true: its mask), show, hide, disable_mask "
            "(switches the layer's mask off: the layer shows as without it, and merge_down, "
            "flatten, merge_group and flatten_image treat it as no mask; the mask is kept and "
            "can still be chosen, painted on and processed), enable_mask (switches it on again), "
            "set_opacity (opacity 0 to 1), set_blend_mode "
            "(blend_mode: how the layer mixes with the layers below it; a group has none), "
            "rename (name), move (to index among the layers of the group parent, 0 is the "
            "bottom; without parent within its own group; a group moves with everything in it), "
            "remove (not the only pixel layer; a group with everything in it), duplicate (a "
            "copy directly above it; a group with copies of its layers), "
            "add_mask_from_selection (turns the selection into a mask and clears the selection), "
            "add_mask_showing_all (a mask of 1 everywhere; resets a mask), invert_mask, "
            "remove_mask, set_parameters (parameters of an adjustment layer, as apply_process "
            "takes them for its process; each call is a step), flatten (an adjustment layer "
            "into the pixels of the layer below it: the adjustment layer is removed and the "
            "image looks the same; where several layers make up what it acts on, they become "
            "that one layer), merge_down (the layer into the one below it in its group, which "
            "must be a visible pixel layer; refused, with the reason, where the picture would "
            "change), ungroup (removes a group and leaves its layers where it was; its "
            "opacity, visibility and mask are dropped), merge_group (makes a group one pixel "
            "layer with the group's id, opacity and mask; the image looks the same), clip (clips "
            "a pixel or adjustment layer to the layer below it: it then acts only on the content "
            "of its base, the nearest layer below it in its group that is not clipped, and shows "
            "only where the base shows; refused for a group, the bottom layer of the stack or of "
            "a group, and a layer directly above a group), release (the layer acts on everything "
            "below it again; clipped layers above it then clip to it). A base that is removed or "
            "moved leaves its clipped layers clipped to the next layer below them, or released "
            "where that is a group or there is none; duplicate copies a base with its clipped "
            "layers; merge_down of a clipped layer into its base keeps the base's opacity and "
            "mask. Returns the layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("layer"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The id of the layer, from list_layers.")}}},
             {QStringLiteral("action"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"), QJsonArray::fromStringList(layer_actions())},
                          {QStringLiteral("description"), QStringLiteral("What to do.")}}},
             {QStringLiteral("mask"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("For set_active: select the layer's mask.")}}},
             {QStringLiteral("opacity"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), 1},
                          {QStringLiteral("description"), QStringLiteral("For set_opacity.")}}},
             {QStringLiteral("blend_mode"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("string")},
                  {QStringLiteral("enum"), QJsonArray::fromStringList(blend_modes())},
                  {QStringLiteral("description"),
                   QStringLiteral("For set_blend_mode. normal shows the layer itself; the others, "
                                  "listed by what they do: darkening (darken to linear_burn), "
                                  "lightening (lighten to add), contrast around mid grey (overlay "
                                  "to pin_light), difference and arithmetic (difference to "
                                  "divide), and hue, saturation, colour and luminosity, which act "
                                  "on whole pixels of a colour image (in a grey image all but "
                                  "luminosity leave it as it is).")}}},
             {QStringLiteral("name"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"), QStringLiteral("For rename.")}}},
             {QStringLiteral("index"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("description"),
                           QStringLiteral("For move: the new place among the layers of the "
                                          "group (without the moved layer), 0 for the bottom. "
                                          "Without groups, the position in the stack.")}}},
             {QStringLiteral("parent"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("description"),
                           QStringLiteral("For move: the id of the group to move the layer "
                                          "into, 0 for the top level of the stack; by default "
                                          "the group it is in.")}}},
             {QStringLiteral("parameters"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                          {QStringLiteral("description"),
                           QStringLiteral("For set_parameters: values by parameter identifier "
                                          "of the layer's process; parameters left out keep "
                                          "the values stored in the layer.")}}}},
            {QStringLiteral("image"), QStringLiteral("layer"), QStringLiteral("action")}),
        annotations(QStringLiteral("Change a layer"), false)));

    definitions.append(tool(
        QStringLiteral("flatten_image"), QStringLiteral("Flatten the image"),
        QStringLiteral(
            "Replaces all layers of the image by one pixel layer that holds the composite, as "
            "Layer > Flatten Image does, as one step of the history that the user can undo. The "
            "image looks the same; hidden layers are dropped. Returns the layers."),
        object_schema({{QStringLiteral("image"), image_property()}}, {QStringLiteral("image")}),
        annotations(QStringLiteral("Flatten the image"), false)));

    definitions.append(tool(
        QStringLiteral("new_image_from_layer"), QStringLiteral("New image from a layer"),
        QStringLiteral(
            "Opens a new image whose only layer holds the pixels of one layer of an image, as "
            "Layer > New Image from Layer does: of a pixel layer its samples as they are, "
            "without its mask, opacity and blend mode; of a group what its visible layers make "
            "on their own, over black, without the group's mask and opacity. An adjustment "
            "layer has no pixels of its own and is refused, and so is an empty group. The new "
            "image has the size and channels of the image, its header keywords and astrometric "
            "solution as duplicate_image keeps them, no file (save it with save_image), counts "
            "as modified, is named \"<image> - <layer>\" (with a number in brackets if taken) and "
            "becomes the active image. The image the layer is taken from is not changed and "
            "gets no step. Returns the new image's description, and its id and name in "
            "opened_images."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("layer"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The id of the layer or group, from list_layers; by "
                                          "default the active layer.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("New image from a layer"), false)));

    {
        const auto identifiers = [](const auto& list) {
            QJsonArray names;
            for (const auto& entry : list) {
                names.append(QString::fromLatin1(entry.identifier.data(),
                                                 static_cast<qsizetype>(entry.identifier.size())));
            }
            return names;
        };
        QStringList presets;
        for (const ChannelPreset& preset : channel_presets()) {
            presets << QStringLiteral("%1 (%2)").arg(
                QString::fromLatin1(preset.identifier.data(),
                                    static_cast<qsizetype>(preset.identifier.size())),
                QString::fromUtf8(preset.label.data(),
                                  static_cast<qsizetype>(preset.label.size())));
        }
        const QJsonObject number{{QStringLiteral("type"), QStringLiteral("number")}};
        definitions.append(tool(
            QStringLiteral("combine_channels"), QStringLiteral("Combine channels"),
            QStringLiteral(
                "Combines open one-channel images into a new colour image, as Combine of the "
                "Combine Channels window does: each channel of the result is the weighted sum of "
                "the images, in double precision (a single weight of 1 copies its image bit for "
                "bit), with the header the images agree on and their astrometric solution where "
                "they agree. The mix is one of: preset, a palette by the images' filters (%1); "
                "weights, per red, green and blue one weight per image; colours, per image a "
                "hue, strength and saturation that state its weights; or, with none, the three "
                "images as red, green and blue in their order. The filters come from the images' "
                "headers (FILTER), else from their names (\"Ha\", \"OIII\"), unless filters "
                "gives them. In a space other than rgb the images are its components in order "
                "(H, S and V of hsv), each once. With lightness, a one-channel image's CIE L* "
                "replaces the lightness of the result at lightness_strength. The images must "
                "have the same size: register them onto each other first. The images stay as "
                "they are; the result opens as a new image, unsaved, named by its mix (\"SHO\", "
                "\"LRGB\") or name, and is given in images and opened_images. For LRGB "
                "Combination's colour transfer, or Pixel Math into a new image, see apply_process "
                "with new_image.")
                .arg(presets.join(QStringLiteral(", "))),
            object_schema(
                {{QStringLiteral("images"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                              {QStringLiteral("items"), image_property()},
                              {QStringLiteral("minItems"), 1},
                              {QStringLiteral("description"),
                               QStringLiteral("The open one-channel images, by id or name, in "
                                              "the order of the weights and colours.")}}},
                 {QStringLiteral("filters"),
                  QJsonObject{
                      {QStringLiteral("type"), QStringLiteral("array")},
                      {QStringLiteral("items"),
                       QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                   {QStringLiteral("enum"), identifiers(channel_filters())}}},
                      {QStringLiteral("description"),
                       QStringLiteral("One filter per image, for preset and the name of "
                                      "the result; by default from the header, else "
                                      "from the name, else other.")}}},
                 {QStringLiteral("preset"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                              {QStringLiteral("enum"), identifiers(channel_presets())},
                              {QStringLiteral("description"),
                               QStringLiteral("A palette: each of its filters must belong to "
                                              "exactly one image.")}}},
                 {QStringLiteral("weights"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                              {QStringLiteral("items"),
                               QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                           {QStringLiteral("items"), number}}},
                              {QStringLiteral("minItems"), 3},
                              {QStringLiteral("maxItems"), 3},
                              {QStringLiteral("description"),
                               QStringLiteral("Red, green and blue, each a list with one weight "
                                              "per image; not normalised, 0 leaves an image "
                                              "out of the channel.")}}},
                 {QStringLiteral("colours"),
                  QJsonObject{
                      {QStringLiteral("type"), QStringLiteral("array")},
                      {QStringLiteral("items"),
                       QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                                   {QStringLiteral("properties"),
                                    QJsonObject{{QStringLiteral("hue"), number},
                                                {QStringLiteral("strength"), number},
                                                {QStringLiteral("saturation"), number}}},
                                   {QStringLiteral("required"), QJsonArray{QStringLiteral("hue")}},
                                   {QStringLiteral("additionalProperties"), false}}},
                      {QStringLiteral("description"),
                       QStringLiteral("One colour per image: hue in degrees (0 red, 120 green, "
                                      "240 blue), strength the largest weight (default 1, up to "
                                      "%1 as the window offers), saturation from 0 (white) to 1 "
                                      "(default).")
                           .arg(channel_colour_strength_maximum)}}},
                 {QStringLiteral("space"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                              {QStringLiteral("enum"), identifiers(colour_spaces())},
                              {QStringLiteral("default"), QStringLiteral("rgb")},
                              {QStringLiteral("description"),
                               QStringLiteral("The colour space whose components the images "
                                              "are; mixes are in rgb only.")}}},
                 {QStringLiteral("lightness"),
                  image_property(QStringLiteral("An open one-channel image whose CIE L* "
                                                "replaces the lightness (rgb, hsv and hsi): "
                                                "its id or name."))},
                 {QStringLiteral("lightness_strength"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                              {QStringLiteral("minimum"), lightness_strength_minimum},
                              {QStringLiteral("maximum"), lightness_strength_maximum},
                              {QStringLiteral("default"), lightness_strength_default},
                              {QStringLiteral("description"),
                               QStringLiteral("With lightness: how far it replaces the "
                                              "lightness, 1 fully.")}}},
                 {QStringLiteral("name"),
                  QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                              {QStringLiteral("minLength"), 1},
                              {QStringLiteral("description"),
                               QStringLiteral("The name of the new image in place of the mix's "
                                              "letters, made unique as every new image's name "
                                              "is.")}}}},
                {QStringLiteral("images")}),
            annotations(QStringLiteral("Combine channels"), false)));
    }

    definitions.append(tool(
        QStringLiteral("join_fields"), QStringLiteral("Join fields into a mosaic"),
        QStringLiteral(
            "Joins open images that lie on one sky grid into a new image, the mosaic, as the "
            "Join Fields window does with Result \"Make a new image\". Put the fields onto one "
            "grid first with apply_process and the process sky_grid_reprojection, naming all "
            "fields in its parameter fields (one name per line) each time, so that each gets the "
            "same grid (with its parameter placement \"refined\" the fields' placements are "
            "first brought together by the stars of their overlaps). Each pixel of the mosaic is "
            "the mean of the fields with data there, weighted by a smooth step over feather "
            "pixels from the edge of each field's data and, with noise_weights, by the inverse "
            "of its noise squared; with seam \"line\" each pixel of an overlap comes from one "
            "field instead, along lines where the fields agree and around stars, mixed over a "
            "band of 8 pixels (the noise there is one field's, up to 1.41 times the mean's). A "
            "pixel without any field is NaN. The fields stay as they are. The mosaic opens named "
            "\"Mosaic\" (with a "
            "number in brackets if taken), with maps also its coverage (fields per pixel, "
            "\"_coverage\") and field index (the field that counts most, 1 for the first, "
            "\"_fields\"). Refused for fields on different grids, of different numbers of "
            "channels, or a mosaic larger than half the memory, with the figures. Returns the "
            "new images, and in messages every field's box, noise, weight and share and every "
            "overlap's step in units of the noise, as the console shows them."),
        object_schema(
            {{QStringLiteral("images"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                          {QStringLiteral("minItems"), 1},
                          {QStringLiteral("items"), image_property()},
                          {QStringLiteral("description"),
                           QStringLiteral("The fields: ids or names of open images.")}}},
             {QStringLiteral("feather"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), 5000},
                          {QStringLiteral("default"), 200},
                          {QStringLiteral("description"),
                           QStringLiteral("Pixels of the grid over which a field's weight rises "
                                          "from its data's edge; 0 gives every field its full "
                                          "weight up to its edge.")}}},
             {QStringLiteral("noise_weights"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), true},
                          {QStringLiteral("description"),
                           QStringLiteral("Weights each field by the inverse of its noise "
                                          "squared, per channel.")}}},
             {QStringLiteral("seam"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("mean"), QStringLiteral("line")}},
                          {QStringLiteral("default"), QStringLiteral("mean")},
                          {QStringLiteral("description"),
                           QStringLiteral("mean: the feathered mean; line: each pixel of an "
                                          "overlap from one field, along seam lines.")}}},
             {QStringLiteral("maps"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("Also opens the coverage and field index maps.")}}}},
            {QStringLiteral("images")}),
        annotations(QStringLiteral("Join fields into a mosaic"), false)));

    definitions.append(tool(
        QStringLiteral("match_fields"), QStringLiteral("Match the fields of a mosaic"),
        QStringLiteral(
            "Brings open images that lie on one sky grid, the fields of a mosaic, to one "
            "brightness and background, as the Match Fields window does with Apply to All "
            "Fields: each field gets a step of its own history with the process field_match, "
            "all settled against the fields as they are before the first step. All fields are "
            "solved together from their overlaps: per channel a gain from the stars measured in "
            "both fields of an overlap (held at 1 where they do not pin it to 2 %, or with gains "
            "false), then per field a constant, a plane (the default) or a gently curved "
            "background from the differences in small cells; a slope no overlap shows stays 0. "
            "reference names the field that keeps its values (by default the one with the most "
            "overlaps), or \"mean\" for none, or \"catalogue\": the stars of the star "
            "catalogue with a spectrum tie every field's gain, so that fields no overlap ties "
            "share one brightness (the mean gain stays 1); a field the catalogue cannot measure "
            "(offline without its stars stored, a narrowband filter, fewer than 10 stars) is "
            "refused, never matched otherwise. Put the fields onto one grid first with "
            "apply_process and sky_grid_reprojection; join them afterwards with join_fields. "
            "Refused for fields on different grids, of different numbers of channels, or taking "
            "the same box. Returns per field its image, history position and correction, and in "
            "messages and warnings the report as the console shows it: gains with their errors "
            "and stars, backgrounds, what was held, every overlap's step in units of the noise "
            "before and after."),
        object_schema(
            {{QStringLiteral("images"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                          {QStringLiteral("minItems"), 2},
                          {QStringLiteral("items"), image_property()},
                          {QStringLiteral("description"),
                           QStringLiteral("The fields: ids or names of open images.")}}},
             {QStringLiteral("gains"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), true},
                          {QStringLiteral("description"),
                           QStringLiteral("Measures each field's gain from the stars of its "
                                          "overlaps; false holds every gain at 1.")}}},
             {QStringLiteral("background"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("constant"), QStringLiteral("plane"),
                                      QStringLiteral("curved")}},
                          {QStringLiteral("default"), QStringLiteral("plane")},
                          {QStringLiteral("description"),
                           QStringLiteral("The background each field may differ by.")}}},
             {QStringLiteral("reference"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("The name of the field that keeps its values, "
                                          "\"mean\" for none or \"catalogue\" for the star "
                                          "catalogue; by default the field with the most "
                                          "overlaps.")}}}},
            {QStringLiteral("images")}),
        annotations(QStringLiteral("Match the fields of a mosaic"), false, false, false, true)));
    const auto brush_number = [](double minimum, double maximum, double fallback,
                                 const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                           {QStringLiteral("minimum"), minimum},
                           {QStringLiteral("maximum"), maximum},
                           {QStringLiteral("default"), fallback},
                           {QStringLiteral("description"), description}};
    };
    const QJsonObject stroke_points{
        {QStringLiteral("type"), QStringLiteral("array")},
        {QStringLiteral("minItems"), 1},
        {QStringLiteral("maxItems"), McpTools::most_stroke_points},
        {QStringLiteral("items"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                     {QStringLiteral("prefixItems"),
                      QJsonArray{coordinate(QStringLiteral("x")), coordinate(QStringLiteral("y"))}},
                     {QStringLiteral("minItems"), 2},
                     {QStringLiteral("maxItems"), 2},
                     {QStringLiteral("items"), false}}},
        {QStringLiteral("description"),
         QStringLiteral("The path as [x, y] pairs of pixels, in order.")}};
    definitions.append(tool(
        QStringLiteral("paint_stroke"), QStringLiteral("Paint a stroke"),
        QStringLiteral(
            "Paints a stroke with a round brush on the active layer of the image, as the Brush "
            "and Eraser tools of the image window do, as one new step of the history that the "
            "user can undo: on the active layer's pixels, or on its mask when the mask is "
            "chosen (change_layer set_active with mask true). points is the path in image "
            "pixels (x to the right, y downwards, pixel (i, j) is the square from (i, j) to "
            "(i + 1, j + 1)); a single point paints one dab. hardness 1 gives a sharp, "
            "anti-aliased edge; below it the paint fades out from hardness times the radius to "
            "the radius. opacity is the most the stroke covers anywhere, however often the path "
            "crosses itself; flow is how much one pass covers, and further passes over a pixel "
            "build up towards opacity. value is the paint: for pixels one number per channel "
            "(a single number paints it into every channel), for a mask a grey from 0 (hides "
            "the layer) to 1 (shows it). With erase true no value is given: the stroke paints 0 "
            "into the chosen mask, or else into the layer's mask, added (white) if the layer "
            "has none, so that the layers below show; the bottom layer cannot be erased, since "
            "an image has no transparency. The selection limits the stroke. Refused for a "
            "hidden layer, for the pixels of an adjustment layer (paint its mask), and while "
            "another step runs on the image. Returns the layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("points"), stroke_points},
             {QStringLiteral("diameter"),
              brush_number(starbench::smallest_brush_diameter, starbench::largest_brush_diameter,
                           starbench::Brush{}.diameter,
                           QStringLiteral("The brush's diameter in pixels."))},
             {QStringLiteral("hardness"),
              brush_number(0.0, 1.0, starbench::Brush{}.hardness,
                           QStringLiteral("The part of the radius that paints fully."))},
             {QStringLiteral("opacity"),
              brush_number(0.0, 1.0, 1.0, QStringLiteral("The most the stroke covers; above 0."))},
             {QStringLiteral("flow"),
              brush_number(0.0, 1.0, 1.0, QStringLiteral("What one pass covers; above 0."))},
             {QStringLiteral("value"),
              QJsonObject{{QStringLiteral("type"),
                           QJsonArray{QStringLiteral("number"), QStringLiteral("array")}},
                          {QStringLiteral("items"),
                           QJsonObject{{QStringLiteral("type"), QStringLiteral("number")}}},
                          {QStringLiteral("description"),
                           QStringLiteral("The paint of the brush: a number, or one per channel "
                                          "of the image (pixels); a grey from 0 to 1 (mask). Not "
                                          "with erase.")}}},
             {QStringLiteral("erase"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), false},
                          {QStringLiteral("description"),
                           QStringLiteral("The eraser rather than the brush.")}}}},
            {QStringLiteral("image"), QStringLiteral("points")}),
        annotations(QStringLiteral("Paint a stroke"), false)));
    const auto pair_of = [](const QString& type, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                           {QStringLiteral("items"), QJsonObject{{QStringLiteral("type"), type}}},
                           {QStringLiteral("minItems"), 2},
                           {QStringLiteral("maxItems"), 2},
                           {QStringLiteral("description"), description}};
    };
    definitions.append(tool(
        QStringLiteral("clone_stroke"), QStringLiteral("Paint a clone stroke"),
        QStringLiteral(
            "Paints a stroke of the clone stamp on the active layer's pixels, as the Clone Stamp "
            "tool of the image window does, as one new step of the history that the user can "
            "undo: to retouch a satellite trail, a hot pixel or another artefact with the "
            "background next to it. Every pixel the brush covers takes the samples of the pixel "
            "offset = [dx, dy] whole pixels away (x to the right, y downwards), copied without "
            "interpolation so that their noise stays as it is, mixed in by the brush's weight "
            "(points, diameter, hardness, opacity and flow as for paint_stroke: hardness 1 at "
            "opacity 1 copies the pixels exactly). Where that pixel lies outside the image "
            "nothing is painted. Give either offset or source_point, the point whose pixel goes "
            "where the stroke starts (the offset is then from the pixel of the first point to "
            "the pixel of source_point). source \"layer\" takes the active layer's own pixels, "
            "\"image\" the composite of the layers up to and including the active layer (the "
            "layers above it are left out, since they act on its result): with it one can "
            "retouch on a copy of the image as a layer of its own. The source is read as it was "
            "before the stroke, so the stroke never takes what it has just painted. The "
            "selection limits the stroke. Refused for a chosen mask, an adjustment layer, a "
            "hidden layer, and while another step runs on the image. Returns the layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("points"), stroke_points},
             {QStringLiteral("diameter"),
              brush_number(starbench::smallest_brush_diameter, starbench::largest_brush_diameter,
                           starbench::Brush{}.diameter,
                           QStringLiteral("The brush's diameter in pixels."))},
             {QStringLiteral("hardness"),
              brush_number(0.0, 1.0, starbench::Brush{}.hardness,
                           QStringLiteral("The part of the radius that paints fully."))},
             {QStringLiteral("opacity"),
              brush_number(0.0, 1.0, 1.0, QStringLiteral("The most the stroke covers; above 0."))},
             {QStringLiteral("flow"),
              brush_number(0.0, 1.0, 1.0, QStringLiteral("What one pass covers; above 0."))},
             {QStringLiteral("offset"),
              pair_of(QStringLiteral("integer"),
                      QStringLiteral("[dx, dy]: where the samples come from, in whole pixels "
                                     "from each painted pixel, -1e9 to 1e9. Not with "
                                     "source_point."))},
             {QStringLiteral("source_point"),
              pair_of(QStringLiteral("number"),
                      QStringLiteral("[x, y] in image pixels: the point whose pixel goes where "
                                     "the stroke starts. Not with offset."))},
             {QStringLiteral("source"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("layer"), QStringLiteral("image")}},
                          {QStringLiteral("default"), QStringLiteral("layer")},
                          {QStringLiteral("description"),
                           QStringLiteral("Where the samples come from: the active layer, or "
                                          "the image up to and including it.")}}}},
            {QStringLiteral("image"), QStringLiteral("points")}),
        annotations(QStringLiteral("Paint a clone stroke"), false)));
    const QJsonObject paint_value{
        {QStringLiteral("type"), QJsonArray{QStringLiteral("number"), QStringLiteral("array")}},
        {QStringLiteral("items"), QJsonObject{{QStringLiteral("type"), QStringLiteral("number")}}},
        {QStringLiteral("description"),
         QStringLiteral("A number, or one per channel of the image (pixels); a grey from 0 to 1 "
                        "(mask).")}};
    const QJsonObject point{
        {QStringLiteral("type"), QStringLiteral("array")},
        {QStringLiteral("prefixItems"),
         QJsonArray{coordinate(QStringLiteral("x")), coordinate(QStringLiteral("y"))}},
        {QStringLiteral("minItems"), 2},
        {QStringLiteral("maxItems"), 2},
        {QStringLiteral("items"), false},
        {QStringLiteral("description"), QStringLiteral("[x, y] in image pixels.")}};
    definitions.append(
        tool(QStringLiteral("paint_gradient"), QStringLiteral("Paint a gradient"),
             QStringLiteral(
                 "Paints a gradient on the active layer of the image, as the Gradient tool of the "
                 "image window does, as one new step of the history that the user can undo: on the "
                 "active layer's pixels, or on its mask when the mask is chosen (change_layer "
                 "set_active with mask true). start and end are image pixels (x to the right, y "
                 "downwards, pixel (i, j) is the square from (i, j) to (i + 1, j + 1), measured at "
                 "its centre). linear runs from start_value at start to end_value at end along the "
                 "line between them and stays the same across it; radial runs from start_value at "
                 "start out to end_value on the circle through end. Beyond the ends it keeps their "
                 "values. smooth eases in and out (smoothstep) instead of a straight ramp. opacity "
                 "is how much the gradient covers what it is painted on. The values: for pixels a "
                 "number (into every channel) or one per channel; for a mask a grey from 0 (hides "
                 "the layer) to 1 (shows it). The selection limits it. Refused for a hidden layer, "
                 "for the pixels of an adjustment layer (paint its mask), and while another step "
                 "runs on the image. Returns the layers."),
             object_schema(
                 {{QStringLiteral("image"), image_property()},
                  {QStringLiteral("shape"),
                   QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                               {QStringLiteral("enum"),
                                QJsonArray{QStringLiteral("linear"), QStringLiteral("radial")}},
                               {QStringLiteral("default"), QStringLiteral("linear")}}},
                  {QStringLiteral("start"), point},
                  {QStringLiteral("end"), point},
                  {QStringLiteral("start_value"), paint_value},
                  {QStringLiteral("end_value"), paint_value},
                  {QStringLiteral("opacity"),
                   brush_number(0.0, 1.0, 1.0, QStringLiteral("How much it covers; above 0."))},
                  {QStringLiteral("smooth"),
                   QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                               {QStringLiteral("default"), false},
                               {QStringLiteral("description"),
                                QStringLiteral("Smoothstep instead of a straight ramp.")}}}},
                 {QStringLiteral("image"), QStringLiteral("start"), QStringLiteral("end"),
                  QStringLiteral("start_value"), QStringLiteral("end_value")}),
             annotations(QStringLiteral("Paint a gradient"), false)));
    definitions.append(tool(
        QStringLiteral("fill"), QStringLiteral("Fill a layer"),
        QStringLiteral(
            "Fills the active layer of the image with one value, as Layer > Fill does, as one "
            "new step of the history that the user can undo: its pixels, or its mask when the "
            "mask is chosen (change_layer set_active with mask true). value is a number (into "
            "every channel) or one per channel for pixels, a grey from 0 to 1 for a mask. "
            "opacity is how much the fill covers what was there. The selection limits it, so "
            "fill with a selection to paint an area. Refused as paint_gradient is. Returns the "
            "layers."),
        object_schema({{QStringLiteral("image"), image_property()},
                       {QStringLiteral("value"), paint_value},
                       {QStringLiteral("opacity"),
                        [&] {
                            QJsonObject opacity = brush_number(
                                0.0, 1.0, 1.0, QStringLiteral("How much it covers; above 0."));
                            opacity.remove(QStringLiteral("minimum"));
                            opacity.insert(QStringLiteral("exclusiveMinimum"), 0);
                            return opacity;
                        }()}},
                      {QStringLiteral("image"), QStringLiteral("value")}),
        annotations(QStringLiteral("Fill a layer"), false)));
    definitions.append(tool(
        QStringLiteral("select_similar"), QStringLiteral("Select similar pixels"),
        QStringLiteral(
            "Makes the image's selection from the pixels similar to one pixel, as the Magic "
            "Wand of the image window does, as a new step of its history that the user can "
            "undo. x and y are image pixels; the seed is the pixel whose square contains them. "
            "The composite of the image is measured, either as shown (measure \"as_shown\": "
            "through the automatic display stretch, so that faint parts of a linear image can "
            "be told apart) or as its sample values (\"samples\"). The distance of a pixel to "
            "the seed is the difference of their values for a grey image, the root mean square "
            "of the differences of red, green and blue for a colour one. Pixels within "
            "tolerance are selected fully; with softness the weight falls smoothly to 0 at "
            "tolerance + softness. The values compared, the seed's and every pixel's, are "
            "first smoothed with a Gaussian of standard deviation smoothing (pixels; 0 for "
            "none), so that the selection follows structures rather than the noise of single "
            "pixels. contiguous keeps only the pixels connected to the seed "
            "through selected pixels side by side (4-connected); otherwise every similar pixel "
            "is selected. feather softens the edges with a Gaussian blur. Samples that are not "
            "finite are never selected. Refused while another step runs on the image."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("x"), coordinate(QStringLiteral("Pixels."))},
             {QStringLiteral("y"), coordinate(QStringLiteral("Pixels."))},
             {QStringLiteral("tolerance"),
              brush_number(0.0, starbench::largest_similarity_tolerance,
                           starbench::SimilarPixels{}.tolerance,
                           QStringLiteral("The largest distance that is selected fully."))},
             {QStringLiteral("softness"),
              brush_number(0.0, starbench::largest_similarity_tolerance, 0.0,
                           QStringLiteral("How far beyond the tolerance the weight falls to 0."))},
             {QStringLiteral("contiguous"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                          {QStringLiteral("default"), true},
                          {QStringLiteral("description"),
                           QStringLiteral("Only the pixels connected to the seed.")}}},
             {QStringLiteral("measure"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("as_shown"), QStringLiteral("samples")}},
                          {QStringLiteral("default"), QStringLiteral("as_shown")}}},
             {QStringLiteral("smoothing"),
              brush_number(0.0, starbench::largest_similarity_smoothing,
                           starbench::SimilarPixels{}.smoothing,
                           QStringLiteral("Standard deviation of the Gaussian that smooths the "
                                          "values before they are compared, in pixels; 0 for "
                                          "none."))},
             {QStringLiteral("feather"),
              [&] {
                  QJsonObject feather = brush_number(
                      0.0, 5000.0, 0.0,
                      QStringLiteral("Radius of the Gaussian blur of the edges, 0.3 to 5000 "
                                     "pixels; 0 for sharp edges."));
                  feather.remove(QStringLiteral("minimum"));
                  feather.remove(QStringLiteral("maximum"));
                  feather.insert(QStringLiteral("anyOf"), feather_values);
                  return feather;
              }()},
             {QStringLiteral("combination"),
              select_properties.value(QStringLiteral("combination"))}},
            {QStringLiteral("image"), QStringLiteral("x"), QStringLiteral("y")}),
        annotations(QStringLiteral("Select similar pixels"), false)));
    QJsonArray interpolations;
    for (const starbench::Interpolation interpolation : starbench::all_interpolations()) {
        interpolations.append(to_qstring(starbench::interpolation_identifier(interpolation)));
    }
    const auto scale = [](const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                           {QStringLiteral("minimum"), -starbench::largest_layer_scale},
                           {QStringLiteral("maximum"), starbench::largest_layer_scale},
                           {QStringLiteral("default"), 1},
                           {QStringLiteral("description"), description}};
    };
    definitions.append(tool(
        QStringLiteral("transform_layer"), QStringLiteral("Move or transform a layer"),
        QStringLiteral(
            "Moves, scales, rotates or flips a layer of the image, as the Move tool and Layer > "
            "Transform of the image window do, as one new step of the history that the user can "
            "undo. The image keeps its size. A point q of the layer lands at c + R S (q - c) + "
            "(dx, dy): scaled by scale_x and scale_y (a negative scale flips; magnitudes 0.01 to "
            "100) and rotated by rotation degrees (clockwise as the image is shown) about the "
            "pivot c, then moved by (dx, dy) pixels (x to the right, y downwards). The default "
            "pivot is the centre of the image. A pixel layer moves its pixels and its mask "
            "together, an adjustment layer only its mask (refused without one). Where the moved "
            "layer no longer covers the image, a layer above the bottom one becomes transparent "
            "(its mask hides it there) and the bottom layer black. interpolation computes the "
            "new pixels: nearest copies the nearest pixel, bilinear and bicubic blend 2 x 2 and "
            "4 x 4 pixels, lanczos3 (the default) 6 x 6 and keeps detail best; bicubic and "
            "lanczos3 are clamped to the pixels they blend, so stars get no dark rings. Whole "
            "pixel moves, flips and rotations by multiples of 90 degrees copy the samples "
            "exactly. The selection does not limit it. Refused for a hidden layer and while "
            "another step runs on the image. Returns the layers."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("layer"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("minimum"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("The id of the layer, from list_layers; the active "
                                          "layer if left out.")}}},
             {QStringLiteral("dx"), coordinate(QStringLiteral("Pixels to the right."))},
             {QStringLiteral("dy"), coordinate(QStringLiteral("Pixels downwards."))},
             {QStringLiteral("scale_x"), scale(QStringLiteral("Width factor; negative flips."))},
             {QStringLiteral("scale_y"), scale(QStringLiteral("Height factor; negative flips."))},
             {QStringLiteral("rotation"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), -360},
                          {QStringLiteral("maximum"), 360},
                          {QStringLiteral("default"), 0},
                          {QStringLiteral("description"), QStringLiteral("Degrees, clockwise.")}}},
             {QStringLiteral("pivot"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("array")},
                  {QStringLiteral("prefixItems"),
                   QJsonArray{coordinate(QStringLiteral("x")), coordinate(QStringLiteral("y"))}},
                  {QStringLiteral("minItems"), 2},
                  {QStringLiteral("maxItems"), 2},
                  {QStringLiteral("items"), false},
                  {QStringLiteral("description"),
                   QStringLiteral("[x, y] in image pixels; the centre of the image if "
                                  "left out.")}}},
             {QStringLiteral("interpolation"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"), interpolations},
                          {QStringLiteral("default"), QStringLiteral("lanczos3")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Move or transform a layer"), false)));

    const auto coordinate_text = [](const QString& description) {
        return QJsonObject{{QStringLiteral("type"),
                            QJsonArray{QStringLiteral("number"), QStringLiteral("string")}},
                           {QStringLiteral("description"), description}};
    };
    definitions.append(tool(
        QStringLiteral("plate_solve"), QStringLiteral("Plate solve an image"),
        QStringLiteral(
            "Finds where on the sky the image looks (its astrometric solution: the gnomonic "
            "projection with SIP distortion) from its stars and those of the Gaia DR3 catalogue "
            "around an approximate centre, as Process > Astrometry > Plate Solve does, and writes "
            "it into the image's header keywords as one new step of the history that the user can "
            "undo. The pixels do not change. The centre and the pixel scale come from the header "
            "(RA and DEC or OBJCTRA and OBJCTDEC; FOCALLEN and XPIXSZ, or an earlier solution) "
            "unless given; without a scale, 0.3 to 30 arcsec/pixel are tried, which takes longer. "
            "Stars come from the local catalogue and the cache; online services are asked only as "
            "the user's settings allow, which may ask the user first. Takes seconds, up to minutes "
            "for a wrong hint. Without a centre, or when nothing is found around it, Skyshot (a "
            "blind plate solver that runs as a separate program, if the user installed it and its "
            "index) finds the position from the stars alone (blind). Refused while another step "
            "or plate solve runs. Returns the solution (centre, pixel_scale, rotation, mirrored, "
            "field size, distortion_order), the number of stars matched, the residual, how far "
            "the hint was off, and the blind solver if it gave the position; or why no solution "
            "was found."),
        object_schema(
            {{QStringLiteral("image"), image_property()},
             {QStringLiteral("ra"),
              coordinate_text(QStringLiteral("Right ascension of the centre, about: degrees as a "
                                             "number, or hours as text (\"10 00 00\")."))},
             {QStringLiteral("dec"),
              coordinate_text(QStringLiteral("Declination of the centre, about: degrees as a "
                                             "number or text (\"+30 00 00\")."))},
             {QStringLiteral("pixel_scale"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0.01},
                          {QStringLiteral("maximum"), 3600},
                          {QStringLiteral("description"),
                           QStringLiteral("Arcseconds per pixel, about (within 15 %).")}}},
             {QStringLiteral("search_radius"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("maximum"), 90},
                          {QStringLiteral("default"), 2},
                          {QStringLiteral("description"),
                           QStringLiteral("Degrees around the centre to search.")}}},
             {QStringLiteral("distortion_order"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                          {QStringLiteral("enum"), QJsonArray{0, 2, 3, 4, 5}},
                          {QStringLiteral("default"), 2},
                          {QStringLiteral("description"),
                           QStringLiteral("Order of the SIP distortion. Use 0 for none. For mosaic "
                                          "panels try 3 and compare the RMS and alignment of stars "
                                          "in the overlaps.")}}},
             {QStringLiteral("blind"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("enum"),
                           QJsonArray{QStringLiteral("when_needed"), QStringLiteral("always"),
                                      QStringLiteral("off")}},
                          {QStringLiteral("default"), QStringLiteral("when_needed")},
                          {QStringLiteral("description"),
                           QStringLiteral("When Skyshot looks for the position from the stars "
                                          "alone: when there is no centre or nothing is found "
                                          "around it, always first, or never.")}}}},
            {QStringLiteral("image")}),
        annotations(QStringLiteral("Plate solve an image"), false, false, false, true)));
    definitions.append(combine_frames_definition());
    definitions.append(make_superbias_definition());
    definitions.append(calibrate_frames_definition());
    definitions.append(cosmetic_correct_frames_definition());
    definitions.append(debayer_frames_definition());
    definitions.append(register_frames_definition());
    definitions.append(normalise_frames_definition());

    const auto names = [](const std::vector<std::string_view>& identifiers) {
        QJsonArray list;
        for (const std::string_view identifier : identifiers) {
            list.append(to_qstring(identifier));
        }
        return list;
    };
    const auto choice = [](const QJsonArray& options, const QString& fallback,
                           const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                           {QStringLiteral("enum"), options},
                           {QStringLiteral("default"), fallback},
                           {QStringLiteral("description"), description}};
    };
    const auto real = [](double minimum, double maximum, double fallback,
                         const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                           {QStringLiteral("minimum"), minimum},
                           {QStringLiteral("maximum"), maximum},
                           {QStringLiteral("default"), fallback},
                           {QStringLiteral("description"), description}};
    };
    const auto whole = [](qint64 minimum, qint64 maximum, qint64 fallback,
                          const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                           {QStringLiteral("minimum"), minimum},
                           {QStringLiteral("maximum"), maximum},
                           {QStringLiteral("default"), fallback},
                           {QStringLiteral("description"), description}};
    };
    const auto flag = [](bool fallback, const QString& description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")},
                           {QStringLiteral("default"), fallback},
                           {QStringLiteral("description"), description}};
    };
    const auto limit = [](const QString& description) {
        return QJsonObject{
            {QStringLiteral("type"), QJsonArray{QStringLiteral("number"), QStringLiteral("null")}},
            {QStringLiteral("description"), description}};
    };
    const IntegrationOptions defaults;
    QJsonObject cutoff = mcp_parameter_schema(
        *starbench::integration_declaration().find_parameter("winsorisation_cutoff"));
    cutoff.remove(QStringLiteral("title"));
    cutoff.insert(QStringLiteral("description"),
                  QStringLiteral("Samples more than this many standard deviations from the "
                                 "median are left out first, for winsorised_sigma_clipping. "
                                 "Use 0 for none, otherwise at least 1."));
    QJsonObject integrate_annotations =
        annotations(QStringLiteral("Integrate registered frames"), false);
    definitions.append(tool(
        QStringLiteral("integrate_frames"), QStringLiteral("Integrate registered frames"),
        QStringLiteral(
            "Integrates registered image files (FITS, XISF, TIFF or camera raw of one size and "
            "channel count) into one image, as File > Integration does, and opens the result as a "
            "new "
            "unsaved image named \"Integration\", with its rejection maps (the share of the "
            "frames rejected at each pixel below and above the centre) as two more images unless "
            "rejection_maps is false. Each frame is normalised to the reference frame by its "
            "median and scale, outlying samples of each pixel are rejected, and the rest are "
            "combined with the frames' weights. No file is written and no open image changes. "
            "The rejection and combination run on the device chosen in Starbench's Device menu, "
            "with the same result, bit for bit, as on the CPU. "
            "Takes seconds to minutes, by the number and size of the frames. Returns the ids of "
            "the images opened and the report: per frame its location (median), scale, noise "
            "and where it came from, weight, whether it was used and the samples rejected; for "
            "the result its noise, the noise reduction against the reference, the pixels where "
            "every sample was rejected, the gain and read noise sensor_noise_clipping used "
            "(sensor_gain, sensor_gain_from_header: whether from EGAIN, sensor_read_noise), the "
            "GPU device that combined rows (with how many) or why the CPU did, and warnings.") +
            mcp_credits_text(common_area_credits()),
        object_schema(
            {{QStringLiteral("frames"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                          {QStringLiteral("items"),
                           QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}},
                          {QStringLiteral("minItems"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("Absolute paths of the registered frames.")}}},
             {QStringLiteral("combination"),
              choice(names(integration_combination_identifiers()), QStringLiteral("average"),
                     QStringLiteral("How the samples kept become one: the weighted average, "
                                    "the median (no weights), the minimum or the maximum."))},
             {QStringLiteral("normalisation"),
              choice(names(integration_normalisation_identifiers()),
                     QStringLiteral("additive_with_scaling"),
                     QStringLiteral("How the frames are brought to the reference for the "
                                    "combination; multiplicative for flats; "
                                    "multiplicative_with_scaling also scales by the ratio of "
                                    "the spreads; local uses the frames' local normalisation "
                                    "data (local_normalisation, else beside the frames)."))},
             {QStringLiteral("rejection_normalisation"),
              choice(names(integration_normalisation_identifiers()),
                     QStringLiteral("additive_with_scaling"),
                     QStringLiteral("How the frames are brought to the reference before the "
                                    "rejection judges their samples; the same choices as "
                                    "normalisation."))},
             {QStringLiteral("scale_estimator"),
              choice(names(scale_estimator_identifiers()), QStringLiteral("biweight_midvariance"),
                     QStringLiteral("How the spread of each frame is measured."))},
             {QStringLiteral("weights"),
              choice(names(integration_weighting_identifiers()), QStringLiteral("noise"),
                     QStringLiteral("noise: inverse noise variance after scaling; snr: scale^2 "
                                    "/ noise^2; psf_signal: the stars' light inside their "
                                    "fitted profiles times its concentration over the noise "
                                    "and the background spread (keywords PSFFLX00.. written by "
                                    "calibration and debayering, else measured); psf_snr: the "
                                    "stars' light squared over the noise squared; "
                                    "exposure_time: TEXPTIME, else EXPTIME, else "
                                    "EXPOSURE; keyword: "
                                    "the number in weight_keyword; stored: channel weights or "
                                    "SSWEIGHT; formula: weight_formula; none: equal."))},
             {QStringLiteral("weight_formula"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("string")},
                  {QStringLiteral("description"),
                   QStringLiteral(
                       "For weights formula: fwhm, "
                       "eccentricity, stars, noise, background, exposure, psf_signal and snr.")}}},
             {QStringLiteral("weight_keyword"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("description"),
                           QStringLiteral("The header keyword of the weights, for weights "
                                          "keyword.")}}},
             {QStringLiteral("minimum_weight"),
              real(0.0, 0.99, defaults.minimum_weight,
                   QStringLiteral("Frames whose weight is below this share of the highest are "
                                  "left out."))},
             {QStringLiteral("weight_overshoot"),
              choice(names(weight_overshoot_identifiers()), QStringLiteral("none"),
                     QStringLiteral("A frame whose weight overshoots, above "
                                    "weight_overshoot_limit times the upper quartile of the "
                                    "weights in a channel (from four frames with a weight): "
                                    "none keeps it; median gives it the median weight; "
                                    "leave_out leaves it out."))},
             {QStringLiteral("weight_overshoot_limit"),
              real(2.0, 1000.0, defaults.weight_overshoot_limit,
                   QStringLiteral("The factor of the upper quartile of the weights above which "
                                  "a weight overshoots."))},
             {QStringLiteral("reference"),
              QJsonObject{{QStringLiteral("type"),
                           QJsonArray{QStringLiteral("integer"), QStringLiteral("string")}},
                          {QStringLiteral("minimum"), 0},
                          {QStringLiteral("default"), 0},
                          {QStringLiteral("description"),
                           QStringLiteral("The reference frame: its index in frames (from 0), "
                                          "or \"best\" for the frame of the highest weight.")}}},
             {QStringLiteral("rejection"),
              choice(names(integration_rejection_identifiers()),
                     QStringLiteral("winsorised_sigma_clipping"),
                     QStringLiteral(
                         "sigma_clipping: median and standard deviation; "
                         "winsorised_sigma_clipping (the default): the same on winsorised samples, "
                         "from about 10 frames, beyond winsorisation_cutoff left out "
                         "first; averaged_sigma_clipping (photon noise, its factor "
                         "measured on each image row) and percentile_clipping for "
                         "few frames; sensor_noise_clipping from the sensor's gain "
                         "and noise in each frame's own units, scaled to the noise "
                         "measured on each frame, for frames whose normalisation "
                         "brings their signal to one level; min_max; the robust_ variants use the "
                         "median absolute deviation as masters are combined (Preprocessing's "
                         "automatic choice takes robust_sigma_clipping for 6 to 9 lights); "
                         "linear_fit_clipping: a line fitted to the sorted samples, "
                         "for many frames whose sky changes; "
                         "generalised_esd: the generalised extreme Studentised "
                         "deviate test, for many frames; none."))},
             {QStringLiteral("sigma_low"),
              real(0.1, 10.0, defaults.sigma_low,
                   QStringLiteral("Low limit in standard deviations, for the sigma "
                                  "clippings."))},
             {QStringLiteral("sigma_high"),
              real(0.1, 10.0, defaults.sigma_high,
                   QStringLiteral("High limit in standard deviations, for the sigma "
                                  "clippings."))},
             {QStringLiteral("min_max_low"),
              whole(0, 100, 1, QStringLiteral("Lowest samples left out, for min_max."))},
             {QStringLiteral("min_max_high"),
              whole(0, 100, 1, QStringLiteral("Highest samples left out, for min_max."))},
             {QStringLiteral("percentile_low"),
              real(0.0, 1.0, defaults.percentile_low,
                   QStringLiteral("Share of the median below it, for percentile_clipping."))},
             {QStringLiteral("percentile_high"),
              real(0.0, 1.0, defaults.percentile_high,
                   QStringLiteral("Share of the median above it, for percentile_clipping."))},
             {QStringLiteral("clip_low"),
              flag(true, QStringLiteral("Whether samples below the centre may be rejected."))},
             {QStringLiteral("clip_high"),
              flag(true, QStringLiteral("Whether samples above the centre may be rejected."))},
             {QStringLiteral("sensor_gain"),
              real(0.001, 1000.0, defaults.sensor_gain,
                   QStringLiteral("Electrons per data number, for sensor_noise_clipping."))},
             {QStringLiteral("sensor_gain_from_header"),
              flag(false, QStringLiteral("Take the gain from EGAIN of the frames, for "
                                         "sensor_noise_clipping; sensor_gain counts only if none "
                                         "has it. The read noise then counts at most as high as "
                                         "the noise measured on the frames allows."))},
             {QStringLiteral("sensor_read_noise"),
              real(0.0, 1000.0, defaults.sensor_read_noise,
                   QStringLiteral("Read noise in electrons, for sensor_noise_clipping."))},
             {QStringLiteral("sensor_scale_noise"),
              real(0.0, 1.0, defaults.sensor_scale_noise,
                   QStringLiteral("Noise as a share of the signal, for "
                                  "sensor_noise_clipping."))},
             {QStringLiteral("sensor_full_scale"),
              real(1.0, 4294967295.0, defaults.sensor_full_scale,
                   QStringLiteral("Data numbers of a sample of 1 (65535 for 16 bits), for "
                                  "sensor_noise_clipping."))},
             {QStringLiteral("winsorisation_cutoff"), cutoff},
             {QStringLiteral("linear_fit_low"),
              real(0.1, 20.0, defaults.linear_fit_low,
                   QStringLiteral("Low limit in spreads below the fitted line, for "
                                  "linear_fit_clipping."))},
             {QStringLiteral("linear_fit_high"),
              real(0.1, 20.0, defaults.linear_fit_high,
                   QStringLiteral("High limit in spreads above the fitted line, for "
                                  "linear_fit_clipping."))},
             {QStringLiteral("esd_outliers"),
              real(0.01, 1.0, defaults.esd_outliers,
                   QStringLiteral("Largest share of outliers, for generalised_esd."))},
             {QStringLiteral("esd_significance"),
              real(0.001, 0.5, defaults.esd_significance,
                   QStringLiteral("Significance of the test, for generalised_esd."))},
             {QStringLiteral("esd_low_relaxation"),
              real(1.0, 10.0, defaults.esd_low_relaxation,
                   QStringLiteral("Samples below the mean are rejected less readily by this "
                                  "factor, for generalised_esd."))},
             {QStringLiteral("large_scale"),
              choice({QStringLiteral("none"), QStringLiteral("low"), QStringLiteral("high"),
                      QStringLiteral("both")},
                     QStringLiteral("none"),
                     QStringLiteral("After the pixel rejection, also reject a frame's samples "
                                    "around large areas it lost on that side (a trail, a "
                                    "cloud); an isolated rejected pixel is not grown. The run "
                                    "then reads the frames twice."))},
             {QStringLiteral("large_scale_low_layers"),
              whole(1, 6, static_cast<qint64>(defaults.large_scale_low_layers),
                    QStringLiteral("Starlet layers that smooth the low rejection map: areas "
                                   "narrower than about 2^layers pixels are not grown."))},
             {QStringLiteral("large_scale_low_growth"),
              whole(0, 8, static_cast<qint64>(defaults.large_scale_low_growth),
                    QStringLiteral("Growth of a large low area, in steps of 2^(layers - 1) "
                                   "pixels."))},
             {QStringLiteral("large_scale_high_layers"),
              whole(1, 6, static_cast<qint64>(defaults.large_scale_high_layers),
                    QStringLiteral("Starlet layers that smooth the high rejection map."))},
             {QStringLiteral("large_scale_high_growth"),
              whole(0, 8, static_cast<qint64>(defaults.large_scale_high_growth),
                    QStringLiteral("Growth of a large high area, in steps of 2^(layers - 1) "
                                   "pixels."))},
             {QStringLiteral("range_low"),
              limit(QStringLiteral("Samples at or below this value are left out before "
                                   "anything else (default 0, as edges of 0 around registered "
                                   "frames); null for none."))},
             {QStringLiteral("range_high"),
              limit(QStringLiteral("Samples at or above this value are left out before "
                                   "anything else; null (the default) for none."))},
             {QStringLiteral("rejection_maps"),
              flag(true, QStringLiteral("Open the two rejection maps too."))},
             {QStringLiteral("map_range_rejection"),
              flag(true, QStringLiteral("The rejection maps count the samples the range "
                                        "rejection left out as well."))},
             {QStringLiteral("evaluate_noise"),
              flag(true, QStringLiteral("Estimate the noise of the result from the frames' "
                                        "noise (NOISE00..), measure it on the result too "
                                        "(MNOISE00..), and give its reduction."))},
             {QStringLiteral("common_area_share"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("number")},
                          {QStringLiteral("minimum"), 1e-9},
                          {QStringLiteral("maximum"), 1},
                          {QStringLiteral("default"), defaults.common_area_share},
                          {QStringLiteral("description"),
                           QStringLiteral("The share of the frames combined that every pixel of "
                                          "the area all frames cover has data from, rounded to "
                                          "whole frames (1 asks every frame). The area, the "
                                          "largest upright rectangle of such pixels, is recorded "
                                          "in the result's header for apply_process crop with "
                                          "common_area, and returned as common_area.")}}},
             {QStringLiteral("crop_to_common_area"),
              flag(false, QStringLiteral("Crop the result and the rejection maps to the area "
                                         "all frames cover."))},
             {QStringLiteral("region"),
              QJsonObject{
                  {QStringLiteral("type"), QStringLiteral("object")},
                  {QStringLiteral("properties"),
                   QJsonObject{{QStringLiteral("x"),
                                QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                            {QStringLiteral("minimum"), 0}}},
                               {QStringLiteral("y"),
                                QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                            {QStringLiteral("minimum"), 0}}},
                               {QStringLiteral("width"),
                                QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                            {QStringLiteral("minimum"), 1}}},
                               {QStringLiteral("height"),
                                QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                            {QStringLiteral("minimum"), 1}}}}},
                  {QStringLiteral("required"),
                   QJsonArray{QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("width"),
                              QStringLiteral("height")}},
                  {QStringLiteral("additionalProperties"), false},
                  {QStringLiteral("description"),
                   QStringLiteral("Integrate only this rectangle, in pixels from the top left, "
                                  "to try settings quickly; the frames are still measured "
                                  "whole.")}}},
             {QStringLiteral("local_normalisation"),
              QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                          {QStringLiteral("minLength"), 1},
                          {QStringLiteral("description"),
                           QStringLiteral("Normalise the frames locally with their data files "
                                          "(normalise_frames): \"beside\" for the files beside "
                                          "the frames, or the absolute path of their folder. "
                                          "Frames whose data are marked invalid are left "
                                          "out.")}}},
             {QStringLiteral("local_rejection"),
              flag(true, QStringLiteral("With local_normalisation: for the rejection."))},
             {QStringLiteral("local_output"),
              flag(true, QStringLiteral("With local_normalisation: for the result."))},
             {QStringLiteral("local_fallback"),
              flag(false, QStringLiteral("With local_normalisation: if a frame has no data, "
                                         "normalise every frame globally instead of "
                                         "failing."))}},
            {QStringLiteral("frames")}),
        integrate_annotations));
    definitions.append(drizzle_frames_definition());
    definitions.append(preprocessing_arrangement_definition());
    definitions.append(preprocessing_check_definition());
    definitions.append(preprocessing_run_definition());
    for (qsizetype i = 0; i < definitions.size(); ++i) {
        auto definition = definitions.at(i).toObject();
        if (!supports_file_run(definition.value(QStringLiteral("name")).toString()))
            continue;
        auto schema = definition.value(QStringLiteral("inputSchema")).toObject();
        auto properties = schema.value(QStringLiteral("properties")).toObject();
        properties.insert(
            QStringLiteral("background"),
            schema_flag(
                false,
                QStringLiteral(
                    "Return a run_id as soon as the work is queued. Use run_result for the answer "
                    "or cancel_run to request cancellation.")));
        schema.insert(QStringLiteral("properties"), properties);
        definition.insert(QStringLiteral("inputSchema"), schema);
        definitions[i] = definition;
    }
    const QJsonObject run_id{{QStringLiteral("type"), QStringLiteral("string")},
                             {QStringLiteral("description"),
                              QStringLiteral("The run_id returned by a background file run.")}};
    const QJsonObject wait{{QStringLiteral("type"), QStringLiteral("number")},
                           {QStringLiteral("minimum"), 0},
                           {QStringLiteral("maximum"), McpTools::longest_result_wait},
                           {QStringLiteral("default"), McpTools::default_result_wait}};
    definitions.append(tool(
        QStringLiteral("run_result"), QStringLiteral("Get a file run result"),
        QStringLiteral(
            "Wait up to wait_seconds for a background file run. Use zero to poll. "
            "Returns run_state running, stopping or ended. Ended includes the original answer, "
            "including any error. The last 16 completed answers can be fetched again. "
            "Cancelling this wait leaves the run alone."),
        object_schema({{QStringLiteral("run_id"), run_id}, {QStringLiteral("wait_seconds"), wait}},
                      {QStringLiteral("run_id")}),
        annotations(QStringLiteral("Get a file run result"), true)));
    definitions.append(
        tool(QStringLiteral("cancel_run"), QStringLiteral("Stop a file run"),
             QStringLiteral("Ask a background file run to stop. Files already written can remain. "
                            "Use run_result for the final outcome."),
             object_schema({{QStringLiteral("run_id"), run_id}}, {QStringLiteral("run_id")}),
             annotations(QStringLiteral("Stop a file run"), false, true, true)));
    return definitions;
}

/// An image's astrometric solution for image_info and plate_solve, or nothing.
std::optional<QJsonObject> solution_info(const Document& document) {
    const WorldCoordinatesReading reading = read_world_coordinates(document.metadata());
    const auto& solution = reading.solution;
    if (!solution) {
        return std::nullopt;
    }
    const SkyPosition centre = solution->field_centre(document.width(), document.height());
    auto info =
        QJsonObject{{QStringLiteral("ra"), centre.ra},
                    {QStringLiteral("dec"), centre.dec},
                    {QStringLiteral("centre"), right_ascension_text(centre.ra) + QLatin1Char(' ') +
                                                   declination_text(centre.dec)},
                    {QStringLiteral("pixel_scale"), solution->pixel_scale()},
                    {QStringLiteral("rotation"), solution->rotation()},
                    {QStringLiteral("mirrored"), solution->mirrored()},
                    {QStringLiteral("field_width"),
                     static_cast<double>(document.width()) * solution->pixel_scale() / 3600.0},
                    {QStringLiteral("field_height"),
                     static_cast<double>(document.height()) * solution->pixel_scale() / 3600.0},
                    {QStringLiteral("distortion_order"), solution->distortion.a.order()}};
    if (!reading.note.empty()) {
        info.insert(QStringLiteral("note"), to_qstring(reading.note));
    }
    return info;
}

/// Whether the program shows its own texts in English: then the messages of its steps are
/// English.
bool program_shows_english() {
    const TranslatedTexts translated;
    static constexpr const char* probe = "%1 was undone in %2.";
    return QCoreApplication::translate("starbench::app::ImageSession", probe) ==
           QLatin1String(probe);
}

/// The message of a step that ended, in English: as the session words it in English (a step that
/// applied a process, a save, an export), the message of a step whose owner asked for English, or
/// the message itself while the program shows English; empty otherwise (a change of layers or
/// the selection, undo or redo that the program ran in another language).
QString english_message_of(const QObject* owner, const StepResult& result) {
    if (!result.english_message.isEmpty()) {
        return result.english_message;
    }
    return wants_source_texts(owner) || program_shows_english() ? result.message : QString();
}

} // namespace

/// One call of a tool: its arguments, who made it, and how it ends. Lives until it has finished.
class McpTools::Call : public QObject {
  public:
    Call(QString tool, QJsonObject given, McpClient caller, std::function<void(McpToolResult)> done,
         QObject* parent)
        : QObject(parent), name(std::move(tool)), arguments(std::move(given)),
          client(std::move(caller)), done_(std::move(done)) {
        // The steps it runs on images give their messages in English (source_texts.h).
        ask_for_source_texts(*this);
    }

    const QString name;
    const QJsonObject arguments;
    const McpClient client;
    /// Asks the work of the call to stop.
    std::function<void()> on_cancel;
    /// Whether a step of this call runs on a session.
    bool step_running = false;
    /// Whether the call answers as soon as its step has started (background: true).
    bool background = false;
    /// The session whose steps the call follows (follow_steps).
    QPointer<ImageSession> step_session;
    /// Receives the result before the client does (a kept answer, step_result).
    std::function<void(const McpToolResult&)> record;

    [[nodiscard]] bool finished() const noexcept { return !done_; }

    /// Ends the call with the result; calls after the first do nothing.
    void finish(McpToolResult result) {
        if (!done_) {
            return;
        }
        auto done = std::move(done_);
        done_ = nullptr;
        step_running = false;
        deleteLater();
        if (auto keep = std::move(record)) {
            record = nullptr;
            keep(result);
        }
        done(std::move(result));
    }

    /// Hands out the way to answer the client, so that the client can be answered now while
    /// the call goes on: the result it ends with goes to record only.
    std::function<void(McpToolResult)> answer_now() {
        auto done = std::move(done_);
        done_ = [](const McpToolResult& /*result*/) {};
        return done;
    }

  private:
    std::function<void(McpToolResult)> done_;
};

void McpTools::follow_steps(Call& call, ImageSession& session,
                            std::function<void(const StepResult&)> finished,
                            std::function<void(const QString&)> refused) {
    call.step_session = &session;
    if (!refused) {
        refused = [&call](const QString& reason) { call.finish(McpToolResult::failure(reason)); };
    }
    connect(&session, &ImageSession::step_refused, &call,
            [&call, refused = std::move(refused)](QObject* owner, const QString& reason) {
                if (owner == &call) {
                    const SourceTexts english;
                    contain(call, [&] { refused(reason); });
                }
            });
    connect(&session, &ImageSession::step_finished, &call,
            [&call, finished = std::move(finished)](QObject* owner, const StepResult& result) {
                if (owner == &call) {
                    call.step_running = false;
                    const SourceTexts english;
                    contain(call, [&] { finished(result); });
                }
            });
    connect(&session, &QObject::destroyed, &call, [&call] {
        call.finish(McpToolResult::failure(QStringLiteral(
            "The image was closed while the step ran; nothing of the step was kept.")));
    });
    const QPointer<ImageSession> guarded(&session);
    call.on_cancel = [guarded, &call] {
        // Only a step of this call: another may run on the image by now.
        if (guarded != nullptr && guarded->step_owner() == &call) {
            guarded->cancel_step();
        }
    };
}

void McpTools::await_step_end(Call& call, ImageSession& session, std::chrono::milliseconds limit,
                              std::function<void(const std::optional<StepResult>&)> ended) {
    // Whichever comes first answers: the end of the step, the limit, or the cancellation of
    // the call. After the answer the session is no concern of the wait any more (close_image
    // goes on to close it).
    auto pending =
        std::make_shared<std::function<void(const std::optional<StepResult>&)>>(std::move(ended));
    auto connections = std::make_shared<std::vector<QMetaObject::Connection>>();
    const auto stop_waiting = [pending, connections] {
        *pending = nullptr;
        for (const QMetaObject::Connection& connection : *connections) {
            QObject::disconnect(connection);
        }
    };
    const auto answer = [&call, pending, stop_waiting](const std::optional<StepResult>& result) {
        if (!*pending || call.finished()) {
            return;
        }
        auto then = std::move(*pending);
        stop_waiting();
        const SourceTexts english;
        contain(call, [&] { then(result); });
        // What it did then (closing the image) cannot be called back.
        if (!call.finished()) {
            call.on_cancel = nullptr;
        }
    };
    // Whoever owns the step: the end of the one running now is the first end that follows.
    connections->push_back(connect(&session, &ImageSession::step_finished, &call,
                                   [answer](QObject* owner, StepResult result) {
                                       result.english_message = english_message_of(owner, result);
                                       answer(result);
                                   }));
    connections->push_back(connect(&session, &QObject::destroyed, &call, [&call] {
        call.finish(McpToolResult::failure(
            QStringLiteral("The image was closed while its step was stopping.")));
    }));
    // A client that cancels the call cancels what it was to do when the step has ended (close
    // the image); the step was asked to stop already and is not asked back.
    call.on_cancel = [&call, stop_waiting] {
        stop_waiting();
        call.finish(McpToolResult::failure(
            QStringLiteral("%1 was cancelled while it waited for the step on the image to end; "
                           "it does nothing more.")
                .arg(call.name)));
    };
    at_deadline(call, Clock::now() + limit, [answer] { answer(std::nullopt); });
}

void McpTools::at_deadline(Call& call, Clock::time_point deadline, std::function<void()> then) {
    // A precise timer, which does not fire early (a coarse one may by 5 %), and the deadline
    // looked at besides: the wait is never shorter than promised.
    auto expire = std::make_shared<std::function<void()>>();
    *expire = [&call, then = std::move(then), deadline,
               weak = std::weak_ptr<std::function<void()>>(expire)] {
        if (const auto left = deadline - Clock::now(); left > Clock::duration::zero()) {
            if (const auto again = weak.lock()) {
                QTimer::singleShot(std::chrono::ceil<std::chrono::milliseconds>(left),
                                   Qt::PreciseTimer, &call, [again] { (*again)(); });
            }
            return;
        }
        then();
    };
    QTimer::singleShot(std::chrono::ceil<std::chrono::milliseconds>(
                           std::max(deadline - Clock::now(), Clock::duration::zero())),
                       Qt::PreciseTimer, &call, [expire] { (*expire)(); });
}

namespace {

/// The name of how a step ended, for the tools' results.
QString step_end_name(StepResult::Kind kind) {
    switch (kind) {
    case StepResult::Kind::applied:
        return QStringLiteral("applied");
    case StepResult::Kind::undone:
        return QStringLiteral("undone");
    case StepResult::Kind::redone:
        return QStringLiteral("redone");
    case StepResult::Kind::moved:
        return QStringLiteral("moved");
    case StepResult::Kind::saved:
        return QStringLiteral("saved");
    case StepResult::Kind::exported:
        return QStringLiteral("exported");
    case StepResult::Kind::failed:
        return QStringLiteral("failed");
    case StepResult::Kind::cancelled:
        return QStringLiteral("cancelled");
    case StepResult::Kind::gpu_failed:
        return QStringLiteral("gpu_failed");
    }
    return QStringLiteral("failed");
}

/// Seconds to a tenth, for the tools' results.
double tenths(double seconds) { return std::round(seconds * 10.0) / 10.0; }

/// Seconds in words, for the tools' texts.
QString seconds_words(double seconds) { return QString::number(seconds, 'f', 1); }

/// What a running step does, in English: its text where the session knows it in English
/// (a step the program started in another language may have none).
QString english_step_text(const std::optional<RunningStep>& running) {
    if (running && running->english_text) {
        return *running->english_text;
    }
    return QStringLiteral("a step started in the program");
}

/// Where an external tool runs its model, for the tools' results.
QString tool_device_name(ExternalToolDevice device) {
    switch (device) {
    case ExternalToolDevice::processor:
        return QStringLiteral("cpu");
    case ExternalToolDevice::graphics_card:
        return QStringLiteral("gpu");
    case ExternalToolDevice::tool_chooses:
        return QStringLiteral("tool_chooses");
    }
    return QStringLiteral("tool_chooses");
}

} // namespace

QJsonObject McpTools::step_info(const ImageSession& session) {
    const std::optional<RunningStep> running = session.running_step();
    if (!running) {
        return {};
    }
    QJsonObject step{
        {QStringLiteral("text"),
         running->english_text ? QJsonValue(*running->english_text) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("device"),
         running->device.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(running->device)},
        {QStringLiteral("started"), running->started.toString(Qt::ISODate)},
        {QStringLiteral("seconds"), tenths(running->seconds)},
        {QStringLiteral("can_cancel"), running->can_cancel}};
    if (running->tool_device) {
        step.insert(QStringLiteral("tool_device"), tool_device_name(*running->tool_device));
    }
    // Who started it: a call of this server (of which assistant), or the program (the user in
    // a window, or another part of the program).
    if (const auto* call = dynamic_cast<const Call*>(running->owner)) {
        step.insert(QStringLiteral("started_by"), QStringLiteral("mcp"));
        step.insert(QStringLiteral("client"), call->client.name);
        step.insert(QStringLiteral("tool"), call->name);
    } else {
        step.insert(QStringLiteral("started_by"), running->owner != nullptr
                                                      ? QStringLiteral("program")
                                                      : QStringLiteral("unknown"));
    }
    if (running->progress) {
        // To a thousandth, as the session hears of it (background.h, progress_steps).
        step.insert(QStringLiteral("progress"), std::round(*running->progress * 1000.0) / 1000.0);
    }
    if (running->cancel_asked) {
        step.insert(QStringLiteral("cancel_asked_seconds_ago"), tenths(*running->cancel_asked));
    }
    if (running->waiting && running->waiting->device_memory) {
        // Memory of the GPU device that other runs of the program hold.
        step.insert(QStringLiteral("waiting_for"),
                    QJsonObject{{QStringLiteral("device_memory"), true},
                                {QStringLiteral("seconds"), tenths(running->waiting->seconds)}});
    } else if (running->waiting) {
        step.insert(
            QStringLiteral("waiting_for"),
            QJsonObject{{QStringLiteral("process"), running->waiting->english_process},
                        {QStringLiteral("image"), running->waiting->image.isEmpty()
                                                      ? QJsonValue(QJsonValue::Null)
                                                      : QJsonValue(running->waiting->image)},
                        {QStringLiteral("seconds"), tenths(running->waiting->seconds)},
                        {QStringLiteral("total_seconds"), tenths(running->waiting->total_seconds)},
                        {QStringLiteral("runs"), running->waiting->runs}});
    }
    return step;
}

bool McpTools::settle_running_call(Call& call) {
    ImageSession* session = call.step_session;
    if (session == nullptr || session->step_owner() != &call) {
        return false;
    }
    std::optional<int> found;
    for (const McpImage& image : workspace_.images()) {
        if (image.session == session) {
            found = image.id;
        }
    }
    if (!found) {
        return false;
    }
    const int id = *found;
    const std::optional<RunningStep> running = session->running_step();
    pending_[id] = &call;
    // Kept whether or not the client is still there to hear it: a client that stopped waiting
    // fetches it with step_result.
    call.record = [this, id, &call, guarded = QPointer<ImageSession>(session), tool = call.name,
                   client = call.client.name, background = call.background,
                   started = running ? running->started : QDateTime::currentDateTimeUtc()](
                      const McpToolResult& result) {
        if (const auto pending = pending_.find(id);
            pending != pending_.end() && pending->second == &call) {
            pending_.erase(pending);
        }
        if (guarded == nullptr) {
            emit answer_settled(id);
            return;
        }
        {
            KeptAnswer kept;
            kept.result = result;
            kept.tool = tool;
            kept.client = client;
            kept.background = background;
            kept.started = started;
            kept.ended = QDateTime::currentDateTimeUtc();
            // The text of a result with structured content is its summary, a line break and the
            // content as compact JSON, which holds no line break (McpToolResult::data).
            const QString text =
                result.content.isEmpty()
                    ? QString()
                    : result.content.first().toObject().value(QStringLiteral("text")).toString();
            const qsizetype json = text.lastIndexOf(QLatin1Char('\n'));
            kept.summary = result.structured.isObject() && json >= 0 ? text.left(json) : text;
            // Kept unless a step started since (whoever started it): the answer describes a
            // state that is gone, and the next step drops it anyway. A step_result that waits
            // for this step hears it either way, while answer_settled is emitted.
            if (guarded->busy()) {
                settling_ = &kept;
                emit answer_settled(id);
            } else {
                keep_answer(id, *guarded, std::move(kept));
                settling_ = &kept_.at(id);
                emit answer_settled(id);
            }
            settling_ = nullptr;
        }
    };
    if (!call.background) {
        return false;
    }
    const QJsonObject step = step_info(*session);
    const QJsonObject started{{QStringLiteral("image"), id},
                              {QStringLiteral("name"), session->name()},
                              {QStringLiteral("tool"), call.name},
                              {QStringLiteral("background"), true},
                              {QStringLiteral("step_state"), QStringLiteral("running")},
                              {QStringLiteral("step"), step}};
    workspace_.log().info(tr("%1 leaves the step on %2 running in the background: %3.")
                              .arg(who(call.client), session->name(), session->busy_text()));
    const QString text =
        QStringLiteral("%1 runs in the background on %2 (image %3): %4. step_result with image %3 "
                       "gives the answer of this call once the step has ended (wait_seconds "
                       "waits up to %5 s for the end); meanwhile list_images shows the step with "
                       "its progress and the run it waits for, if any, %6.")
            .arg(call.name, session->name())
            .arg(id)
            .arg(english_step_text(running))
            .arg(longest_result_wait)
            .arg(running && running->can_cancel
                     ? QStringLiteral("and cancel_step stops it")
                     : QStringLiteral("and it cannot be stopped: a save or an export ends by "
                                      "itself"));
    call.answer_now()(McpToolResult::data(text, started));
    return true;
}

void McpTools::keep_answer(int id, ImageSession& session, KeptAnswer kept) {
    drop_answer(id);
    kept.connections.push_back(
        connect(&session, &ImageSession::step_started, this, [this, id] { drop_answer(id); }));
    kept.connections.push_back(
        connect(&session, &QObject::destroyed, this, [this, id] { drop_answer(id); }));
    kept_.insert_or_assign(id, std::move(kept));
}

void McpTools::drop_answer(int id) {
    const auto found = kept_.find(id);
    if (found == kept_.end()) {
        return;
    }
    for (const QMetaObject::Connection& connection : found->second.connections) {
        disconnect(connection);
    }
    kept_.erase(found);
}

McpToolResult
McpTools::kept_answer(int id, KeptAnswer& kept,
                      const std::function<void(QJsonObject&, QString&)>& and_now) const {
    const QJsonObject of{{QStringLiteral("image"), id},
                         {QStringLiteral("tool"), kept.tool},
                         {QStringLiteral("client"), kept.client},
                         {QStringLiteral("background"), kept.background},
                         {QStringLiteral("started"), kept.started.toString(Qt::ISODate)},
                         {QStringLiteral("ended"), kept.ended.toString(Qt::ISODate)},
                         {QStringLiteral("fetched_before"), kept.fetches}};
    QString said =
        kept.fetches == 0
            ? QStringLiteral("The step that %1 ran on image %2 has ended; the answer of that call "
                             "follows. ")
                  .arg(kept.tool)
                  .arg(id)
            : QStringLiteral("The step that %1 ran on image %2 has ended; the answer of that call "
                             "follows (given %3 time(s) before). ")
                  .arg(kept.tool)
                  .arg(id)
                  .arg(kept.fetches);
    ++kept.fetches;
    // The call's own structured content, with what step_result adds; a failure has none.
    QJsonObject structured = kept.result.structured.toObject();
    structured.insert(QStringLiteral("step_state"), QStringLiteral("ended"));
    structured.insert(QStringLiteral("result_of"), of);
    if (and_now) {
        and_now(structured, said);
        said += QLatin1Char(' ');
    }
    McpToolResult answer = McpToolResult::data(said + kept.summary, structured);
    // A failure, a cancellation and a step that failed on the GPU stay errors, as the call's
    // own answer was.
    answer.error = kept.result.error;
    for (qsizetype item = 1; item < kept.result.content.size(); ++item) {
        answer.content.append(kept.result.content.at(item));
    }
    return answer;
}

McpTools::McpTools(McpWorkspace& workspace, QObject* parent)
    : QObject(parent), workspace_(workspace), definitions_([] {
          // English whatever language the program shows (source_texts.h).
          const SourceTexts english;
          return make_definitions();
      }()) {
    tools_ = {
        {QStringLiteral("list_images"), &McpTools::list_images},
        {QStringLiteral("open_image"), &McpTools::open_image},
        {QStringLiteral("save_image"), &McpTools::save_image},
        {QStringLiteral("close_image"), &McpTools::close_image},
        {QStringLiteral("cancel_step"), &McpTools::cancel_step},
        {QStringLiteral("step_result"), &McpTools::step_result},
        {QStringLiteral("rename_image"), &McpTools::rename_image},
        {QStringLiteral("duplicate_image"), &McpTools::duplicate_image},
        {QStringLiteral("image_statistics"), &McpTools::image_statistics},
        {QStringLiteral("image_header"), &McpTools::image_header},
        {QStringLiteral("edit_image_header"), &McpTools::edit_image_header},
        {QStringLiteral("inspect_stars"), &McpTools::inspect_stars},
        {QStringLiteral("inspect_illumination"), &McpTools::inspect_illumination},
        {QStringLiteral("list_processes"), &McpTools::list_processes},
        {QStringLiteral("describe_process"), &McpTools::describe_process},
        {QStringLiteral("apply_process"), &McpTools::apply_process},
        {QStringLiteral("make_selection"), &McpTools::make_selection},
        {QStringLiteral("selection_as_image"), &McpTools::selection_as_image},
        {QStringLiteral("change_selection"), &McpTools::change_selection},
        {QStringLiteral("select_shape"), &McpTools::select_shape},
        {QStringLiteral("history"), &McpTools::history},
        {QStringLiteral("undo"), &McpTools::undo},
        {QStringLiteral("redo"), &McpTools::redo},
        {QStringLiteral("render_view"), &McpTools::render_view},
        {QStringLiteral("get_sample_values"), &McpTools::get_sample_values},
        {QStringLiteral("line_profile"), &McpTools::line_profile},
        {QStringLiteral("list_layers"), &McpTools::list_layers},
        {QStringLiteral("add_adjustment_layer"), &McpTools::add_adjustment_layer},
        {QStringLiteral("add_group"), &McpTools::add_group},
        {QStringLiteral("add_layer_from_image"), &McpTools::add_layer_from_image},
        {QStringLiteral("set_mask_from_image"), &McpTools::set_mask_from_image},
        {QStringLiteral("change_layer"), &McpTools::change_layer},
        {QStringLiteral("flatten_image"), &McpTools::flatten_image},
        {QStringLiteral("new_image_from_layer"), &McpTools::new_image_from_layer},
        {QStringLiteral("combine_channels"), &McpTools::combine_channels},
        {QStringLiteral("join_fields"), &McpTools::join_fields},
        {QStringLiteral("match_fields"), &McpTools::match_fields},
        {QStringLiteral("paint_stroke"), &McpTools::paint_stroke},
        {QStringLiteral("clone_stroke"), &McpTools::clone_stroke},
        {QStringLiteral("paint_gradient"), &McpTools::paint_gradient},
        {QStringLiteral("fill"), &McpTools::fill},
        {QStringLiteral("select_similar"), &McpTools::select_similar},
        {QStringLiteral("transform_layer"), &McpTools::transform_layer},
        {QStringLiteral("plate_solve"), &McpTools::plate_solve},
        {QStringLiteral("combine_frames"), &McpTools::combine_frames},
        {QStringLiteral("make_superbias"), &McpTools::make_superbias},
        {QStringLiteral("calibrate_frames"), &McpTools::calibrate_frames},
        {QStringLiteral("cosmetic_correct_frames"), &McpTools::cosmetic_correct_frames},
        {QStringLiteral("debayer_frames"), &McpTools::debayer_frames},
        {QStringLiteral("register_frames"), &McpTools::register_frames},
        {QStringLiteral("normalise_frames"), &McpTools::normalise_frames},
        {QStringLiteral("integrate_frames"), &McpTools::integrate_frames},
        {QStringLiteral("drizzle_frames"), &McpTools::drizzle_frames},
        {QStringLiteral("preprocessing_arrangement"), &McpTools::preprocessing_arrangement},
        {QStringLiteral("preprocessing_check"), &McpTools::preprocessing_check},
        {QStringLiteral("preprocessing_run"), &McpTools::preprocessing_run},
        {QStringLiteral("run_result"), &McpTools::run_result},
        {QStringLiteral("cancel_run"), &McpTools::run_result},
    };
}

McpTools::~McpTools() = default;

QString McpTools::instructions() {
    return QStringLiteral(
        "Starbench is an image processing program for deep-sky astrophotography. These tools "
        "drive the copy the user has open: the user sees every image you open and every change "
        "you make, and every call appears in Starbench's console. Images hold 32-bit floating "
        "point samples, nominally 0 to 1; a stacked image is linear (dark, median of a few "
        "thousandths) until it is stretched. Start with list_images, or open_image with an "
        "absolute path; tools take an image by its id or its name. rename_image names an image, "
        "duplicate_image opens a copy to try something on without touching the original. "
        "Look at an image with render_view and measure it with "
        "image_statistics, line_profile reads the values along a line. Find processes with "
        "list_processes and describe_process (compact; detail \"full\" or choices_of for "
        "more), and apply them with apply_process, which with new_image makes new images with "
        "pixel_math, lrgb_combination, dual_band_separation or field_join, and with "
        "keep_removed keeps the part a process takes out (the stars of a star removal); "
        "combine_channels puts one-channel images together into a colour image. Every result "
        "that opens images names them in opened_images, by id and name. A selection (mask) limits "
        "where processes act: make it with "
        "make_selection, select_shape (a rectangle, ellipse or polygon in pixel coordinates) or "
        "select_similar (the pixels similar to one, as a magic wand), change it with "
        "change_selection, see it with render_view. An image is a "
        "stack of layers (list_layers): processes act on the active layer, adjustment layers "
        "(add_adjustment_layer) apply a process live on the layers below them, groups "
        "(add_group) hold layers and mix what they do by their opacity and mask, change_layer "
        "chooses, shows, hides, blends, moves (also into and out of groups), renames, removes, "
        "masks, flattens (an adjustment layer into the pixels) and merges down layers, ungroups "
        "and merges groups, add_layer_from_image and set_mask_from_image take the picture or "
        "the grey of another open image as a layer or a mask, flatten_image makes one layer of "
        "all, new_image_from_layer opens the pixels of one layer as an image of their own, "
        "paint_stroke paints on a layer or its mask with a brush or an eraser, paint_gradient "
        "and fill paint a gradient or one value on it, and clone_stroke retouches with pixels "
        "from elsewhere in the image, and transform_layer moves, scales, rotates or flips a layer. "
        "plate_solve finds where on the sky an image looks and writes it into its header "
        "keywords; list_images then gives the solution. image_header reads the header keywords "
        "of an image and edit_image_header changes them. register_frames aligns frame files by "
        "their stars into a folder, normalise_frames writes the local normalisation data of "
        "registered frame files, integrate_frames integrates "
        "registered frame files into a new image with its rejection maps, and drizzle_frames "
        "drizzles the frames of a registration record into a file. Preprocessing goes the "
        "whole way from raw bias, darks, flats and lights to stacks, as the Preprocessing "
        "window does: preprocessing_arrangement puts the frames, the output folder and the "
        "settings together (for all, or as own settings of a group, target or stack, with the "
        "keys the plan gives), preprocessing_check gives its plan and the findings of the "
        "checks, and preprocessing_run runs it into the output folder. Every change "
        "is a step of the image's history that the user can undo; undo and redo move through "
        "it, history lists it. Choosing the active layer and showing or hiding a layer are no "
        "steps. One step runs on an image "
        "at a time: a call on a busy image is refused, and can be repeated once the step has "
        "finished. list_images says what runs on a busy image, since when, on which device, who "
        "started it and whether it can be stopped; cancel_step stops it, whoever started it, and "
        "close_image with cancel_step stops it and closes the image. This server sets no time "
        "limit on a call: a step runs until it ends, also when your client stops waiting for the "
        "answer (a time-out), and its result lands in the image's history, where history and "
        "list_images show it; only a call that your client cancels (notifications/cancelled, or "
        "in revision 2026-07-28 closing the connection) stops the step it started. External "
        "tools that use the graphics card run one at a time: another such run waits for the "
        "first (list_images names the run it waits for, and cancel_step stops the wait). "
        "For a step that may outlast your client's wait for an answer (an external tool such as "
        "a star removal or a deconvolution on a large image, a long process, saving a large "
        "file), pass background true to apply_process, make_selection or save_image: the call "
        "answers as soon as the step has started, and list_images shows its progress. "
        "step_result then gives the answer of the call once the step has ended (wait_seconds "
        "waits for the end), also of a call whose answer your client stopped waiting for. "
        "Nothing is written to disk except by save_image, which replaces an existing "
        "file only when asked to, combine_frames, which writes a master from raw frames, "
        "make_superbias, which writes the model of a master bias "
        "file, calibrate_frames, cosmetic_correct_frames and "
        "debayer_frames, which calibrate light frame files with master files, replace their "
        "defective pixels and make raw colour frames into colour images, each into a folder "
        "without opening them, register_frames, which writes aligned frames and a registration "
        "record into a folder, normalise_frames, which writes data files into a folder, "
        "drizzle_frames, which writes the drizzled image and its weight map, "
        "preprocessing_arrangement, which writes an arrangement file when given one, and "
        "preprocessing_run, which writes masters, stacks and logs into the output folder. "
        "For long file runs including integrate_frames and preprocessing_run, request "
        "background true and use the returned run_id with run_result or cancel_run.");
}

std::function<void()> McpTools::call(const QString& name, const QJsonObject& arguments,
                                     const McpClient& client,
                                     std::function<void(McpToolResult)> done) {
    const auto found = tools_.find(name);
    if (found == tools_.end()) {
        unknown_tool(name, client);
        done(McpToolResult::failure(QStringLiteral("Unknown tool: %1").arg(name)));
        return {};
    }
    QJsonObject given = arguments;
    bool file_run = false;
    if (supports_file_run(name)) {
        Arguments options(arguments);
        file_run = options.boolean("background", false);
        if (!options.ok()) {
            log_refusal(client, name, options.error);
            done(McpToolResult::failure(options.error));
            return {};
        }
        given.remove(QStringLiteral("background"));
    }
    auto* call = new Call(name, std::move(given), client, std::move(done), this);
    const QPointer<Call> guarded(call);
    bool answered = false;
    {
        // Everything the call gives out is English (source_texts.h); the console's lines about
        // it (McpTools' own texts) and the windows stay in the user's language. Names are
        // reported exactly as stored in the document.
        const SourceTexts english;
        contain(*call, [this, call, tool = found->second] { (this->*tool)(*call); });
        if (guarded != nullptr && !guarded->finished()) {
            contain(*call, [this, call, &answered, file_run] {
                if (file_run && call->on_cancel) {
                    answered = true;
                    detach_run(*call);
                } else {
                    answered = settle_running_call(*call);
                }
            });
        }
    }
    // A call without a way to stop it says so (McpToolbox::call): its work runs to its end. A
    // call answered at once (background) is no longer the client's to cancel: cancel_step
    // stops its step.
    if (answered || guarded == nullptr || guarded->finished() || !guarded->on_cancel) {
        return {};
    }
    return [guarded] {
        if (guarded != nullptr && !guarded->finished() && guarded->on_cancel) {
            guarded->on_cancel();
        }
    };
}

void McpTools::unknown_tool(const QString& name, const McpClient& client) {
    // The name is the client's text: one line of bounded length.
    constexpr qsizetype longest_name = 80;
    log_refusal(client, name.simplified().left(longest_name),
                QStringLiteral("there is no tool of this name."));
}

void McpTools::log_refusal(const McpClient& client, const QString& tool, const QString& reason) {
    workspace_.log().warning(
        tr("%1 called %2, which was refused: %3").arg(who(client), tool, reason));
}

McpToolResult McpTools::FileRun::status() const {
    QJsonObject fields{{QStringLiteral("run_id"), id},
                       {QStringLiteral("tool"), tool},
                       {QStringLiteral("background"), true},
                       {QStringLiteral("run_state"),
                        stopping ? QStringLiteral("stopping") : QStringLiteral("running")}};
    return McpToolResult::data(
        QStringLiteral("%1 is %2. Use run_result with run_id %3 for its answer.")
            .arg(tool, fields.value(QStringLiteral("run_state")).toString(), id),
        fields);
}

void McpTools::detach_run(Call& call) {
    auto run = std::make_shared<FileRun>();
    run->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    run->tool = call.name;
    run->cancel = call.on_cancel;
    runs_.emplace(run->id, run);
    call.record = [this, run](const McpToolResult& result) {
        run->cancel = {};
        auto fields = result.structured.toObject();
        fields.insert(QStringLiteral("run_id"), run->id);
        fields.insert(QStringLiteral("run_state"), QStringLiteral("ended"));
        fields.insert(QStringLiteral("tool"), run->tool);
        QString text = result.content.first().toObject().value(QStringLiteral("text")).toString();
        if (result.structured.isObject() && text.contains(QLatin1Char('\n')))
            text.truncate(text.lastIndexOf(QLatin1Char('\n')));
        auto answer = McpToolResult::data(text, fields);
        answer.error = result.error;
        for (qsizetype i = 1; i < result.content.size(); ++i)
            answer.content.append(result.content.at(i));
        run->answer = std::move(answer);
        completed_.push_back(run->id);
        if (completed_.size() > 16) {
            runs_.erase(completed_.front());
            completed_.pop_front();
        }
        emit run_settled(run->id);
    };
    call.answer_now()(run->status());
}

void McpTools::run_result(Call& call) {
    Arguments arguments(call.arguments);
    const bool stop = call.name == QStringLiteral("cancel_run");
    if (stop)
        arguments.only({"run_id"});
    else
        arguments.only({"run_id", "wait_seconds"});
    const QString id = arguments.string("run_id", std::nullopt);
    const double wait = arguments.number("wait_seconds", default_result_wait, 0.0,
                                         static_cast<double>(longest_result_wait));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const auto found = runs_.find(id);
    if (found == runs_.end()) {
        refuse(call, QStringLiteral("Unknown or expired run_id."));
        return;
    }
    const auto run = found->second;
    if (stop) {
        const bool stops = run->cancel && !run->stopping;
        workspace_.log().info((stops ? tr("%1 stops %2 (run %3).")
                                     : tr("%1 asks to stop %2 (run %3), which has ended or is "
                                          "stopping already."))
                                  .arg(who(call.client), run->tool, run->id));
        if (stops) {
            run->stopping = true;
            run->cancel();
        }
    } else if (!run->answer && run->asked.insert(call.client.name).second) {
        // An assistant can ask every second for hours.
        workspace_.log().info(tr("%1 asks for the answer of %2 (run %3). Further questions while "
                                 "it runs are not written here.")
                                  .arg(who(call.client), run->tool, run->id));
    }
    const auto reply = [this, &call, run, stop] {
        if (call.finished()) {
            return;
        }
        if (run->answer && !stop) {
            workspace_.log().info(
                tr("%1 gets the answer of %2 (run %3).").arg(who(call.client), run->tool, run->id));
        }
        call.finish(run->answer ? *run->answer : run->status());
    };
    if (stop || run->answer || wait == 0) {
        reply();
        return;
    }
    connect(this, &McpTools::run_settled, &call, [reply, id](const QString& ended) {
        if (id == ended)
            reply();
    });
    call.on_cancel = [&call] {
        call.finish(McpToolResult::failure(QStringLiteral("Stopped waiting for the file run.")));
    };
    at_deadline(call,
                Clock::now() +
                    std::chrono::ceil<Clock::duration>(std::chrono::duration<double>(wait)),
                reply);
}

void McpTools::contain(Call& call, const std::function<void()>& work) {
    QString problem;
    try {
        work();
        return;
    } catch (const std::exception& error) {
        problem = QString::fromUtf8(error.what());
    } catch (...) {
        problem = QStringLiteral("an unknown error");
    }
    if (call.finished()) {
        return;
    }
    // A step it started stops where it can; the call ends now either way.
    if (call.on_cancel) {
        call.on_cancel();
    }
    if (auto* tools = qobject_cast<McpTools*>(call.parent())) {
        tools->workspace_.log().error(tr("%1 called %2, which failed unexpectedly: %3")
                                          .arg(who(call.client), call.name, problem));
    }
    call.finish(McpToolResult::failure(
        QStringLiteral("%1 failed unexpectedly: %2").arg(call.name, problem)));
}

void McpTools::refuse(Call& call, const QString& reason) {
    log_refusal(call.client, call.name, reason);
    call.finish(McpToolResult::failure(reason));
}

std::optional<McpImage> McpTools::image_argument(Call& call) {
    auto found =
        find_image(call.arguments.value(QStringLiteral("image")), "image", workspace_.images());
    if (auto* why = std::get_if<QString>(&found)) {
        refuse(call, *why);
        return std::nullopt;
    }
    return std::get<McpImage>(found);
}

QJsonObject McpTools::image_info(const McpImage& image) {
    const ImageSession& session = *image.session;
    const Document& document = session.document();
    QJsonObject info{
        {QStringLiteral("id"), image.id},
        {QStringLiteral("name"), session.name()},
        {QStringLiteral("path"), session.file_path().isEmpty()
                                     ? QJsonValue(QJsonValue::Null)
                                     : QJsonValue(QDir::toNativeSeparators(session.file_path()))},
        {QStringLiteral("width"), static_cast<qint64>(document.width())},
        {QStringLiteral("height"), static_cast<qint64>(document.height())},
        {QStringLiteral("channels"), static_cast<qint64>(document.channels())},
        {QStringLiteral("layers"), static_cast<qint64>(document.layer_count())},
        {QStringLiteral("modified"), session.modified()},
        {QStringLiteral("busy"), session.busy()},
        {QStringLiteral("active"), image.active},
        {QStringLiteral("history_position"), static_cast<qint64>(document.history_position())},
        {QStringLiteral("history_steps"), static_cast<qint64>(document.history().size())},
        {QStringLiteral("can_undo"), session.undo_description().has_value()},
        {QStringLiteral("can_redo"), session.redo_description().has_value()},
        {QStringLiteral("selection"), selection_info(session)}};
    if (!session.copied_from().isEmpty()) {
        info.insert(QStringLiteral("copied_from"), session.copied_from());
    }
    if (!session.file_path().isEmpty()) {
        // What the file holds: a project keeps the layers, a picture the composite.
        switch (session.file_contents()) {
        case FileContents::project:
            info.insert(QStringLiteral("file"), QStringLiteral("project"));
            break;
        case FileContents::unread_project:
            info.insert(QStringLiteral("file"), QStringLiteral("project_opened_as_picture"));
            break;
        case FileContents::picture:
            info.insert(QStringLiteral("file"), QStringLiteral("picture"));
            break;
        }
        if (session.file_image_count() > 1) {
            info.insert(QStringLiteral("file_image_count"),
                        static_cast<qint64>(session.file_image_count()));
        }
        const SourceTexts english;
        if (const QString unread = unread_project_text(session.file_path(), session.file_unread());
            !unread.isEmpty()) {
            info.insert(QStringLiteral("file_not_read"), unread);
        }
    }
    if (session.history_copied()) {
        info.insert(QStringLiteral("history_copied"), true);
    }
    if (const auto& function = session.file_display_function(); function && !function->identity()) {
        // The file was saved with a screen stretch: its window opened with the display stretch
        // on, showing the image as the file says while it is in the state the file holds.
        info.insert(QStringLiteral("file_display_function"), true);
    }
    if (session.busy()) {
        info.insert(QStringLiteral("running"), english_step_text(session.running_step()));
        info.insert(QStringLiteral("step"), step_info(session));
    }
    if (const auto solution = solution_info(document)) {
        info.insert(QStringLiteral("solution"), *solution);
    }
    return info;
}

// --- Images -------------------------------------------------------------------------------------

void McpTools::list_images(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    workspace_.log().info(tr("%1 lists the open images.").arg(who(call.client)));
    QJsonArray images;
    for (const McpImage& image : workspace_.images()) {
        images.append(image_info(image));
    }
    call.finish(McpToolResult::data(QStringLiteral("%1 open image(s).").arg(images.size()),
                                    QJsonObject{{QStringLiteral("images"), images}}));
}

void McpTools::open_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"path", "image"});
    const QString path = arguments.string("path", std::nullopt);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const QJsonValue chosen = call.arguments.value(QStringLiteral("image"));
    if (!chosen.isUndefined() && !chosen.isString() &&
        !(chosen.isDouble() && chosen.toDouble() >= 0 &&
          std::floor(chosen.toDouble()) == chosen.toDouble())) {
        refuse(call, QStringLiteral("\"image\" must be an index from 0 or an id, not %1.")
                         .arg(json_text(chosen)));
        return;
    }
    if (!QDir::isAbsolutePath(path)) {
        refuse(call, QStringLiteral("The path must be absolute; \"%1\" is not.").arg(path));
        return;
    }
    const QFileInfo info(QDir::cleanPath(path));
    if (!info.exists()) {
        refuse(call, QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (!info.isFile()) {
        refuse(call, QStringLiteral("%1 is not a file.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (!info.isReadable()) {
        refuse(call, QStringLiteral("%1 cannot be read.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    // The images of the file: the one asked for, and how many there are for the answer.
    std::vector<FileImage> images;
    try {
        images = starbench::list_images(to_path(info.filePath()));
    } catch (const std::exception&) {
        // Opening says what is wrong with the file.
    }
    std::size_t index = 0;
    if (!chosen.isUndefined()) {
        const QString text =
            chosen.isString() ? chosen.toString() : QString::number(chosen.toInteger());
        const auto found = starbench::find_image(images, text.toStdString());
        if (!found) {
            QStringList named;
            for (const FileImage& image : images) {
                named << (image.id.empty() ? QString::number(image.index)
                                           : QStringLiteral("%1 (%2)")
                                                 .arg(image.index)
                                                 .arg(QString::fromStdString(image.id)));
            }
            refuse(call, QStringLiteral("%1 holds no image %2; its images are: %3.")
                             .arg(QDir::toNativeSeparators(path), json_text(chosen),
                                  named.isEmpty() ? QStringLiteral("none that can be read")
                                                  : named.join(QStringLiteral(", "))));
            return;
        }
        index = *found;
    }
    workspace_.log().info(
        tr("%1 opens %2.").arg(who(call.client), QDir::toNativeSeparators(info.filePath())));
    const QPointer<Call> guarded(&call);
    workspace_.open(info.filePath(), index, [this, guarded, images](McpOpened opened) {
        const SourceTexts english;
        if (guarded == nullptr) {
            return;
        }
        if (!opened.id) {
            guarded->finish(McpToolResult::failure(
                QStringLiteral("The file could not be opened: %1").arg(opened.error)));
            return;
        }
        for (const McpImage& image : workspace_.images()) {
            if (image.id == *opened.id) {
                QJsonObject data = with_opened_images(image_info(image), {image});
                QString text = QStringLiteral("Opened the file.");
                if (images.size() > 1) {
                    QJsonArray listed;
                    for (const FileImage& entry : images) {
                        QJsonObject item{
                            {QStringLiteral("index"), static_cast<qint64>(entry.index)},
                            {QStringLiteral("id"), QString::fromStdString(entry.id)}};
                        if (!entry.problem.empty()) {
                            item.insert(QStringLiteral("problem"),
                                        QString::fromStdString(entry.problem));
                        }
                        listed.append(item);
                    }
                    data.insert(QStringLiteral("file_images"), listed);
                    text = QStringLiteral("Opened one of the %1 images of the file; \"image\" "
                                          "opens another.")
                               .arg(images.size());
                }
                if (const QString unread = data.value(QStringLiteral("file_not_read")).toString();
                    !unread.isEmpty()) {
                    text += QLatin1Char(' ') + unread;
                }
                // The user is asked about it in a box (ColourProfileOffer); here the answer says
                // it.
                if (const auto foreign = foreign_profile(*image.session)) {
                    QString note = foreign_profile_note(image.session->name(), *foreign);
                    if (foreign->kind == ForeignProfile::Case::stretched) {
                        note += QStringLiteral(" apply_process with convert_to_srgb does that.");
                    }
                    data.insert(QStringLiteral("colour_profile"), note);
                    text += QLatin1Char(' ') + note;
                }
                guarded->finish(McpToolResult::data(with_opened_text(text, {image}), data));
                return;
            }
        }
        guarded->finish(McpToolResult::failure(
            QStringLiteral("The image was opened and closed again at once.")));
    });
}

namespace {

// Defined with the results of apply_process.
QJsonObject sample_range_json(const std::any& findings);

} // namespace

void McpTools::save_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "path", "sample_format", "overwrite", "quality", "longest_side",
                    "as_shown", "background", "project", "checksums"});
    const bool requested_project = arguments.boolean("project", false);
    call.background = arguments.boolean("background", false);
    const QString path = arguments.string("path", std::nullopt);
    // A PNG or JPEG file is an export for sharing (starbench/image_export.h), as File > Export
    // writes it.
    const auto exported = export_format_from_extension(to_path(QDir::cleanPath(path)));
    const QString samples = arguments.string("sample_format", exported ? QStringLiteral("uint8")
                                                                       : QStringLiteral("float32"));
    const bool overwrite = arguments.boolean("overwrite", false);
    const auto quality =
        static_cast<int>(arguments.integer("quality", default_jpeg_quality, 1, 100));
    const qint64 longest_side =
        arguments.integer("longest_side", 0, 1, static_cast<qint64>(largest_export_side));
    const bool as_shown = arguments.boolean("as_shown", false);
    const bool checksums = arguments.boolean("checksums", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const auto sample =
        std::find_if(sample_choices.begin(), sample_choices.end(), [&](const SampleChoice& choice) {
            return samples == QLatin1String(choice.name);
        });
    if (sample == sample_choices.end()) {
        refuse(call, QStringLiteral("sample_format must be float32, uint16, uint8 or uint32, not "
                                    "\"%1\".")
                         .arg(samples));
        return;
    }
    if (!QDir::isAbsolutePath(path)) {
        refuse(call, QStringLiteral("The path must be absolute; \"%1\" is not.").arg(path));
        return;
    }
    const QString clean = QDir::cleanPath(path);
    const QString shown = QDir::toNativeSeparators(clean);
    const auto format = format_from_extension(to_path(clean));
    if (exported) {
        if (sample->format != SampleFormat::uint8 &&
            !(sample->format == SampleFormat::uint16 && *exported == ExportFormat::png)) {
            refuse(call, *exported == ExportFormat::png
                             ? QStringLiteral("A PNG file holds uint8 or uint16 samples.")
                             : QStringLiteral("A JPEG file holds uint8 samples."));
            return;
        }
        if (arguments.has("quality") && quality != default_jpeg_quality &&
            *exported != ExportFormat::jpeg) {
            refuse(call, QStringLiteral("quality is for .jpg and .jpeg files only."));
            return;
        }
    } else {
        // Their defaults, given explicitly, change nothing.
        if ((arguments.has("quality") && quality != default_jpeg_quality) ||
            arguments.has("longest_side") || as_shown) {
            refuse(call, QStringLiteral("quality, longest_side and as_shown are for .png, .jpg "
                                        "and .jpeg files only."));
            return;
        }
        if (!format) {
            refuse(call, QStringLiteral("The file name %1 has no image extension; use .fits, "
                                        ".fit, .fts, .xisf, .tif or .tiff, or .png, .jpg or .jpeg "
                                        "for an export.")
                             .arg(shown));
            return;
        }
        if (!format_available(*format)) {
            refuse(call, QStringLiteral("This build of Starbench cannot write %1 files.")
                             .arg(to_qstring(format_name(*format))));
            return;
        }
    }
    if (checksums && format != FileFormat::xisf) {
        refuse(call, QStringLiteral("checksums is for .xisf files only."));
        return;
    }
    const QFileInfo info(clean);
    if (!info.absoluteDir().exists()) {
        refuse(call, QStringLiteral("The folder %1 does not exist.")
                         .arg(QDir::toNativeSeparators(info.absolutePath())));
        return;
    }
    if (info.exists() && !info.isFile()) {
        refuse(call, QStringLiteral("%1 exists and is not a file.").arg(shown));
        return;
    }
    const bool replaces = info.exists();
    ImageSession& session = *image->session;
    if (replaces) {
        // Nobody is asked here, so overwrite does not cover the other contents of such a file. It
        // covers a project, which this tool also writes.
        try {
            check_replaces_one_image(to_path(clean), false);
        } catch (const ImageIoError& error) {
            refuse(call, QStringLiteral("Nothing was written: %1.")
                             .arg(to_qstring(std::string_view(error.what()))));
            return;
        }
    }
    if (replaces && !overwrite) {
        QString refusal = QStringLiteral("%1 exists. Choose another path, or pass overwrite true "
                                         "to replace it.")
                              .arg(shown);
        // What the window asks about first (MainWindow::confirm_replacing).
        const SourceTexts english;
        if (const QString loss = replacing_text(session, clean, false); !loss.isEmpty()) {
            refusal += QLatin1Char(' ') + loss;
        }
        refuse(call, refusal);
        return;
    }
    const int id = image->id;
    const bool can_project = format == FileFormat::xisf && sample->format == SampleFormat::float32;
    if (requested_project && !can_project) {
        refuse(call, QStringLiteral("A project requires a .xisf path and float32 samples."));
        return;
    }
    const Document& document = session.document();
    const bool layered = saving_flattens(document);
    const bool project = arguments.has("project")
                             ? requested_project
                             : can_project && (layered || session.has_project_data() ||
                                               session.file_contents() == FileContents::project);
    const auto flattened = !project && layered ? static_cast<qint64>(document.layer_count()) : 0;
    const QString sample_text = QString::fromLatin1(sample->name);
    const auto finish_with = [this, &call, id, shown, sample_text,
                              flattened](StepResult::Kind expected, const QString& format_text) {
        return [this, &call, id, shown, sample_text, expected, flattened,
                format_text](const StepResult& result) {
            if (result.kind != expected) {
                call.finish(McpToolResult::failure(result.message));
                return;
            }
            QJsonObject saved{{QStringLiteral("path"), shown},
                              {QStringLiteral("format"), format_text},
                              {QStringLiteral("sample_format"), sample_text}};
            if (flattened > 0) {
                saved.insert(QStringLiteral("flattened_layers"), flattened);
            }
            for (const McpImage& entry : workspace_.images()) {
                if (entry.id == id) {
                    saved.insert(QStringLiteral("image"), image_info(entry));
                }
            }
            // What the integer samples of the file limited (kind stored).
            if (const QJsonObject range = sample_range_json(result.findings); !range.isEmpty()) {
                saved.insert(QStringLiteral("sample_range"), range);
            }
            if (!result.notes.isEmpty()) {
                saved.insert(QStringLiteral("notes"), QJsonArray::fromStringList(result.notes));
            }
            call.finish(McpToolResult::data(result.message, saved));
        };
    };
    if (exported) {
        workspace_.log().info((replaces ? tr("%1 exports %2 as %3, replacing the existing file.")
                                        : tr("%1 exports %2 as %3."))
                                  .arg(who(call.client), session.name(), shown));
        ExportOptions options;
        options.format = *exported;
        options.png_bits = sample->format == SampleFormat::uint16 ? 16 : 8;
        options.jpeg_quality = quality;
        // Also against a file that appears while the export runs.
        options.replace_existing = overwrite;
        if (longest_side > 0) {
            options.longest_side = static_cast<std::size_t>(longest_side);
        }
        if (as_shown) {
            options.transfers = image->shown_transfers;
        }
        follow_steps(
            call, session,
            finish_with(StepResult::Kind::exported, to_qstring(export_format_name(*exported))));
        // An export cannot be stopped once it writes.
        call.on_cancel = nullptr;
        call.step_running = session.export_image(&call, clean, options);
        if (!call.step_running && !call.finished()) {
            call.finish(McpToolResult::failure(QStringLiteral("The image was not exported.")));
        }
        return;
    }
    workspace_.log().info((replaces ? tr("%1 saves %2 as %3, replacing the existing file.")
                                    : tr("%1 saves %2 as %3."))
                              .arg(who(call.client), session.name(), shown));
    SaveOptions options;
    options.format = *format;
    options.sample_format = sample->format;
    options.checksum_xisf = checksums;
    // Also against a file that appears while the save runs.
    options.replace_existing = overwrite;
    follow_steps(call, session,
                 finish_with(StepResult::Kind::saved, to_qstring(format_name(*format))));
    // A save cannot be stopped once it writes.
    call.on_cancel = nullptr;
    call.step_running = session.save_as(&call, clean, options, image->display_function_to_save,
                                        project, image->project_view);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The image was not saved.")));
    }
}

void McpTools::close_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "discard_changes", "cancel_step"});
    const bool discard = arguments.boolean("discard_changes", false);
    const bool stop = arguments.boolean("cancel_step", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    // As the window asks before it closes an image (MainWindow::confirm_discard).
    const ImageSession::ClosingLoss loss = session.closing_loss();
    if (loss == ImageSession::ClosingLoss::more_than_picture && !discard) {
        refuse(call, QStringLiteral("Only the picture of %1 is saved, not its steps, layers and "
                                    "other parts, which are unsaved changes. Save it as a project "
                                    "with save_image (a .xisf path, project true), or pass "
                                    "discard_changes true to close it and lose them.")
                         .arg(session.name()));
        return;
    }
    if (loss != ImageSession::ClosingLoss::nothing && !discard) {
        refuse(call, QStringLiteral("%1 has unsaved changes. Save it with save_image first, or "
                                    "pass discard_changes true to close it and lose them.")
                         .arg(session.name()));
        return;
    }
    if (!session.busy()) {
        close_session(call, image->id, session, discard);
        return;
    }
    if (!stop) {
        refuse(call, QStringLiteral("%1 is busy (%2). Pass cancel_step true to stop that step "
                                    "and close the image, stop it with cancel_step, or close "
                                    "the image once list_images shows it is no longer busy.")
                         .arg(session.name(), english_step_text(session.running_step())));
        return;
    }
    // A save or an export cannot be stopped: it is waited for, as a stopped step is. The
    // console's line in the user's language, the answer in English.
    const QString running = session.busy_text();
    const QString english_running = english_step_text(session.running_step());
    if (session.cancel_step()) {
        workspace_.log().info(tr("%1 stops the step on %2 to close it: %3.")
                                  .arg(who(call.client), session.name(), running));
    } else {
        workspace_.log().info(tr("%1 waits for the step on %2 to end to close it: %3.")
                                  .arg(who(call.client), session.name(), running));
    }
    const int id = image->id;
    const QPointer<ImageSession> guarded(&session);
    // The image is closed only within the wait: an end that the GUI thread hears of after it
    // (busy with other work) does not close it.
    const auto deadline = Clock::now() + std::chrono::seconds(default_stop_wait);
    await_step_end(
        call, session, std::chrono::seconds(default_stop_wait),
        [this, &call, id, guarded, discard, english_running,
         deadline](const std::optional<StepResult>& ended) {
            if (guarded == nullptr) {
                return;
            }
            if (ended && !guarded->busy() && Clock::now() > deadline) {
                refuse(call, QStringLiteral("The step on %1 ended (%2), but only after the %3 s "
                                            "close_image waits; the image stays open. Call "
                                            "close_image again to close it.")
                                 .arg(guarded->name(), step_end_name(ended->kind))
                                 .arg(default_stop_wait));
                return;
            }
            if (!ended || guarded->busy()) {
                const auto now = guarded->running_step();
                refuse(call,
                       QStringLiteral("%1 is still busy (%2) after %3 s; it was asked to "
                                      "stop where it can. Call close_image again once "
                                      "list_images shows it is no longer busy.")
                           .arg(guarded->name(), now ? english_step_text(now) : english_running)
                           .arg(default_stop_wait));
                return;
            }
            // The step may have finished by itself after all and changed the image.
            if (guarded->closing_loss() != ImageSession::ClosingLoss::nothing && !discard) {
                refuse(call, QStringLiteral("The step on %1 ended (%2) and the image has unsaved "
                                            "changes now. Save it with save_image first, or "
                                            "pass discard_changes true to close it and lose "
                                            "them.")
                                 .arg(guarded->name(), ended->english_message.isEmpty()
                                                           ? step_end_name(ended->kind)
                                                           : ended->english_message));
                return;
            }
            close_session(call, id, *guarded, discard);
        });
}

void McpTools::close_session(Call& call, int id, ImageSession& session, bool discard) {
    const bool loses = session.closing_loss() != ImageSession::ClosingLoss::nothing;
    workspace_.log().info((loses && discard ? tr("%1 closes %2 and discards its unsaved changes.")
                                            : tr("%1 closes %2."))
                              .arg(who(call.client), session.name()));
    const QString name = session.name();
    connect(&session, &QObject::destroyed, &call, [&call, id, name] {
        call.finish(McpToolResult::data(QStringLiteral("Closed image %1.").arg(id),
                                        QJsonObject{{QStringLiteral("id"), id},
                                                    {QStringLiteral("name"), name},
                                                    {QStringLiteral("closed"), true}}));
    });
    QTimer::singleShot(close_wait_milliseconds, &call, [&call] {
        call.finish(McpToolResult::failure(QStringLiteral("The image did not close.")));
    });
    workspace_.close(id);
}

void McpTools::cancel_step(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "wait_seconds"});
    const double wait = arguments.number("wait_seconds", default_stop_wait, 0.0,
                                         static_cast<double>(longest_stop_wait));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const int id = image->id;
    const std::optional<RunningStep> running = session.running_step();
    QJsonObject result{{QStringLiteral("image"), id}, {QStringLiteral("name"), session.name()}};
    if (!running) {
        result.insert(QStringLiteral("state"), QStringLiteral("idle"));
        call.finish(McpToolResult::data(
            QStringLiteral("No step runs on %1; there is nothing to stop.").arg(session.name()),
            result));
        return;
    }
    if (!running->can_cancel) {
        refuse(call, QStringLiteral("%1 is busy (%2), which cannot be stopped: a save or an "
                                    "export cannot be stopped once it writes. It ends by itself; "
                                    "list_images shows when the image is no longer busy.")
                         .arg(session.name(), english_step_text(running)));
        return;
    }
    workspace_.log().info(
        tr("%1 stops the step on %2: %3.").arg(who(call.client), session.name(), running->text));
    session.cancel_step();
    result.insert(QStringLiteral("step"), step_info(session));
    const QPointer<ImageSession> guarded(&session);
    const auto start = Clock::now();
    await_step_end(
        // Rounded up: the wait is never shorter than asked.
        call, session,
        std::chrono::ceil<std::chrono::milliseconds>(std::chrono::duration<double>(wait)),
        [&call, guarded, result, start](const std::optional<StepResult>& ended) mutable {
            const double waited = std::chrono::duration<double>(Clock::now() - start).count();
            result.insert(QStringLiteral("waited_seconds"), tenths(waited));
            if (ended) {
                const bool stopped = ended->kind == StepResult::Kind::cancelled;
                result.insert(QStringLiteral("state"),
                              stopped ? QStringLiteral("cancelled") : QStringLiteral("finished"));
                result.insert(QStringLiteral("outcome"), step_end_name(ended->kind));
                // Its message in English where the session knows it (source_texts.h).
                const QString& message = ended->english_message;
                if (!message.isEmpty()) {
                    result.insert(QStringLiteral("message"), message);
                }
                const QString said = stopped
                                         ? QStringLiteral("The step was stopped.")
                                         : QStringLiteral("The step ended by itself (%1) before "
                                                          "it could stop.")
                                               .arg(step_end_name(ended->kind));
                call.finish(McpToolResult::data(
                    message.isEmpty() ? said : said + QLatin1Char(' ') + message, result));
                return;
            }
            result.insert(QStringLiteral("state"), QStringLiteral("stopping"));
            // Asked when it was first asked, by this call or one before it.
            double asked = waited;
            if (guarded != nullptr) {
                if (const auto now = guarded->running_step(); now && now->cancel_asked) {
                    asked = *now->cancel_asked;
                }
                if (const QJsonObject now = step_info(*guarded); !now.isEmpty()) {
                    result.insert(QStringLiteral("step"), now);
                }
            }
            call.finish(McpToolResult::data(
                QStringLiteral("The step was asked to stop %1 s ago and still runs: it stops at "
                               "its next check (an external program ends at once, work on a "
                               "GPU device between its tiles). Look again with list_images, or "
                               "call cancel_step again to wait longer.")
                    .arg(seconds_words(asked)),
                result));
        });
}

void McpTools::step_result(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "wait_seconds"});
    const double wait = arguments.number("wait_seconds", default_result_wait, 0.0,
                                         static_cast<double>(longest_result_wait));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const int id = image->id;
    const QPointer<ImageSession> guarded(&session);
    workspace_.log().info(
        tr("%1 asks for the result of the step on %2.").arg(who(call.client), session.name()));
    const auto start = Clock::now();
    auto connections = std::make_shared<std::vector<QMetaObject::Connection>>();
    const auto finish = [&call, connections](McpToolResult result) {
        for (const QMetaObject::Connection& connection : *connections) {
            QObject::disconnect(connection);
        }
        connections->clear();
        call.on_cancel = nullptr;
        call.finish(std::move(result));
    };
    // What runs on the image now, for an answer about a step that has ended while the next one
    // started at once (a process icon that applies several processes).
    const auto running_now = [guarded](QJsonObject& result, QString& text) {
        if (guarded != nullptr && guarded->busy()) {
            const std::optional<RunningStep> next = guarded->running_step();
            result.insert(QStringLiteral("running_now"), step_info(*guarded));
            text += QStringLiteral(" Another step runs on the image now: %1.")
                        .arg(english_step_text(next));
        }
    };
    // The answer about a step that ended without an answer of a call kept for the image: one
    // the program started, or a call that runs steps on several images (match_fields).
    const auto ended_elsewhere = [id, guarded, running_now](const StepResult& ended,
                                                            const QObject* owner) {
        const QString name = guarded->name();
        QJsonObject result{{QStringLiteral("image"), id},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("step_state"), QStringLiteral("ended")},
                           {QStringLiteral("outcome"), step_end_name(ended.kind)}};
        const QString message = english_message_of(owner, ended);
        if (!message.isEmpty()) {
            result.insert(QStringLiteral("message"), message);
        }
        QString text =
            QStringLiteral("The step on %1 ended (%2).").arg(name, step_end_name(ended.kind));
        if (!message.isEmpty()) {
            text += QLatin1Char(' ') + message;
        }
        if (const auto* by = dynamic_cast<const Call*>(owner)) {
            result.insert(QStringLiteral("started_by"), QStringLiteral("mcp"));
            result.insert(QStringLiteral("client"), by->client.name);
            result.insert(QStringLiteral("tool"), by->name);
            text += QStringLiteral(" %1 started it, a call that runs steps on several images; no "
                                   "answer of a single image is kept for it: that call's own "
                                   "answer gives them.")
                        .arg(by->name);
        } else {
            result.insert(QStringLiteral("started_by"), QStringLiteral("program"));
            text += QStringLiteral(" It was not started by a call of this server, so there is no "
                                   "answer of a call to give; history lists the step.");
        }
        running_now(result, text);
        return McpToolResult::data(text, result);
    };
    // Answers when it can, or, at the deadline (last), with what is true then; true once the
    // call has finished.
    const auto settle = [this, &call, id, guarded, start, finish](bool last) -> bool {
        if (call.finished()) {
            return true;
        }
        if (guarded == nullptr) {
            finish(McpToolResult::failure(
                QStringLiteral("The image was closed while step_result waited; no answer of its "
                               "step is kept.")));
            return true;
        }
        const QString name = guarded->name();
        if (const auto kept = kept_.find(id); kept != kept_.end()) {
            finish(kept_answer(id, kept->second, nullptr));
            return true;
        }
        const auto pending = pending_.find(id);
        const bool answer_coming =
            pending != pending_.end() && pending->second != nullptr && !pending->second->finished();
        QJsonObject result{{QStringLiteral("image"), id}, {QStringLiteral("name"), name}};
        if (!answer_coming && !guarded->busy()) {
            result.insert(QStringLiteral("step_state"), QStringLiteral("none"));
            finish(McpToolResult::data(
                QStringLiteral("No step runs on %1, and no answer of a step is kept for it: the "
                               "answer of a call that ran a step on an image is kept from the "
                               "step's end until the next step on the image starts or the image "
                               "closes. history lists the image's steps.")
                    .arg(name),
                result));
            return true;
        }
        if (!last) {
            return false;
        }
        result.insert(QStringLiteral("step_state"), QStringLiteral("running"));
        result.insert(QStringLiteral("waited_seconds"),
                      tenths(std::chrono::duration<double>(Clock::now() - start).count()));
        const std::optional<RunningStep> running = guarded->running_step();
        if (!running) {
            // Ended, and its call is about to answer (it opens the image of a kept part).
            finish(McpToolResult::data(
                QStringLiteral("The step on %1 has ended and its call is finishing; call "
                               "step_result again for its answer.")
                    .arg(name),
                result));
            return true;
        }
        result.insert(QStringLiteral("step"), step_info(*guarded));
        const QString progress = running->progress
                                     ? QStringLiteral(", %1 % done")
                                           .arg(QString::number(*running->progress * 100.0, 'f', 1))
                                     : QString();
        const QString stop = running->can_cancel
                                 ? QStringLiteral("or cancel_step to stop it")
                                 : QStringLiteral("a save or an export cannot be stopped");
        finish(McpToolResult::data(
            QStringLiteral("A step still runs on %1 (image %2): %3%4, for %5 s so far. Call "
                           "step_result again to wait longer (wait_seconds up to %6), %7.")
                .arg(name)
                .arg(id)
                .arg(english_step_text(running), progress, seconds_words(running->seconds))
                .arg(longest_result_wait)
                .arg(stop),
            result));
        return true;
    };
    if (settle(wait <= 0.0)) {
        return;
    }
    // The first end that follows is the end of the step that runs now (one runs at a time): the
    // wait answers with its outcome, also when the next step has started at once.
    connections->push_back(connect(
        this, &McpTools::answer_settled, &call,
        [this, &call, id, finish, running_now, settle](int settled) {
            if (settled != id || call.finished()) {
                return;
            }
            if (settling_ == nullptr) {
                settle(false);
                return;
            }
            const auto kept = kept_.find(id);
            finish(kept_answer(id, kept != kept_.end() ? kept->second : *settling_, running_now));
        }));
    connections->push_back(connect(
        &session, &ImageSession::step_finished, &call,
        [this, &call, id, finish, ended_elsewhere](QObject* owner, const StepResult& ended) {
            const auto pending = pending_.find(id);
            if (call.finished() || (pending != pending_.end() && pending->second == owner)) {
                // Its call answers through answer_settled.
                return;
            }
            finish(ended_elsewhere(ended, owner));
        }));
    connections->push_back(
        connect(&session, &QObject::destroyed, &call, [settle] { settle(false); }));
    call.on_cancel = [&call, connections] {
        for (const QMetaObject::Connection& connection : *connections) {
            QObject::disconnect(connection);
        }
        call.finish(McpToolResult::failure(
            QStringLiteral("step_result was cancelled while it waited; the step runs on.")));
    };
    at_deadline(
        call,
        start + std::chrono::ceil<std::chrono::milliseconds>(std::chrono::duration<double>(wait)),
        [settle] { settle(true); });
}

void McpTools::rename_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "name"});
    const QString name = arguments.string("name", std::nullopt);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const QString before = image->session->name();
    const QString problem = workspace_.rename(image->id, name);
    if (!problem.isEmpty()) {
        refuse(call, QStringLiteral("%1 was not renamed: %2").arg(before, problem));
        return;
    }
    workspace_.log().info(
        tr("%1 renames %2 to %3.").arg(who(call.client), before, image->session->name()));
    call.finish(McpToolResult::data(
        QStringLiteral("Image %1 is called %2 now.").arg(image->id).arg(image->session->name()),
        image_info(*image)));
}

void McpTools::duplicate_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "history"});
    const bool with_history = arguments.boolean("history", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    workspace_.log().info((with_history ? tr("%1 makes a copy of %2 with its history.")
                                        : tr("%1 makes a copy of %2."))
                              .arg(who(call.client), image->session->name()));
    const std::optional<int> copy = workspace_.duplicate(image->id, with_history);
    for (const McpImage& open : workspace_.images()) {
        if (copy && open.id == *copy) {
            call.finish(McpToolResult::data(
                with_opened_text((with_history ? QStringLiteral("Made a copy of %1 with its "
                                                                "history.")
                                               : QStringLiteral("Made a copy of %1."))
                                     .arg(image->session->name()),
                                 {open}),
                with_opened_images(image_info(open), {open})));
            return;
        }
    }
    call.finish(McpToolResult::failure(QStringLiteral("No copy was made.")));
}

void McpTools::image_statistics(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "statistics", "region", "range", "selection", "luminance"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const Document& document = session.document();
    const bool with_options = arguments.has("statistics") || arguments.has("region") ||
                              arguments.has("range") || arguments.has("selection") ||
                              arguments.has("luminance");
    if (!with_options) {
        workspace_.log().info(
            tr("%1 reads the statistics of %2.").arg(who(call.client), session.name()));
        const std::shared_ptr<const Statistics> statistics = session.statistics();
        call.finish(McpToolResult::data(
            QStringLiteral("Exact statistics of image %1 (%2), from all %3 pixels of each "
                           "channel.")
                .arg(image->id)
                .arg(session.name())
                .arg(static_cast<qint64>(document.width() * document.height())),
            QJsonObject{{QStringLiteral("image"), image->id},
                        {QStringLiteral("width"), static_cast<qint64>(document.width())},
                        {QStringLiteral("height"), static_cast<qint64>(document.height())},
                        {QStringLiteral("exact"), true},
                        {QStringLiteral("channels"),
                         statistics ? mcp_statistics(*statistics) : QJsonArray{}}}));
        return;
    }

    // With options the statistics are measured anew, on the workspace's thread pool, from the
    // image as the cached ones are: the document's render.
    const std::shared_ptr<const Image> pixels = session.image();
    const auto width = static_cast<qint64>(pixels->width());
    const auto height = static_cast<qint64>(pixels->height());
    StatisticsOptions options;
    QJsonObject described{{QStringLiteral("image"), image->id},
                          {QStringLiteral("width"), width},
                          {QStringLiteral("height"), height},
                          {QStringLiteral("exact"), true}};
    if (arguments.has("statistics")) {
        const QJsonValue listed = arguments.value("statistics");
        if (!listed.isArray()) {
            arguments.error = QStringLiteral("\"statistics\" must be a list of names, not %1.")
                                  .arg(json_text(listed));
        }
        for (const QJsonValue& entry : listed.toArray()) {
            const QString name = entry.toString();
            if (name == QLatin1String("average_deviation")) {
                options.compute.average_deviation = true;
            } else if (name == QLatin1String("biweight_midvariance")) {
                options.compute.biweight_midvariance = true;
            } else if (name == QLatin1String("noise")) {
                options.compute.noise = true;
            } else if (name == QLatin1String("extreme_positions")) {
                options.compute.extreme_positions = true;
            } else {
                arguments.error = QStringLiteral("\"statistics\" takes average_deviation, "
                                                 "biweight_midvariance, noise and "
                                                 "extreme_positions, not %1.")
                                      .arg(json_text(entry));
                break;
            }
        }
    }
    if (arguments.ok() && arguments.has("region")) {
        const QJsonValue region = arguments.value("region");
        Arguments area(region.toObject());
        area.only({"x", "y", "width", "height"});
        const qint64 x = area.integer("x", std::nullopt, 0, width - 1);
        const qint64 y = area.integer("y", std::nullopt, 0, height - 1);
        const qint64 columns = area.integer("width", std::nullopt, 1, width);
        const qint64 rows = area.integer("height", std::nullopt, 1, height);
        if (area.ok() && (x + columns > width || y + rows > height)) {
            area.error = QStringLiteral("the region %1, %2, %3 x %4 reaches beyond the image "
                                        "(%5 x %6).")
                             .arg(x)
                             .arg(y)
                             .arg(columns)
                             .arg(rows)
                             .arg(width)
                             .arg(height);
        }
        if (!region.isObject()) {
            arguments.error =
                QStringLiteral("region must be an object with x, y, width and height.");
        } else if (!area.ok()) {
            arguments.error = QStringLiteral("region: ") + area.error;
        } else {
            options.region =
                PixelRectangle{static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                               static_cast<std::size_t>(columns), static_cast<std::size_t>(rows)};
            described.insert(QStringLiteral("region"), region);
        }
    }
    if (arguments.ok() && arguments.has("range")) {
        const QJsonValue range = arguments.value("range");
        Arguments limits(range.toObject());
        limits.only({"low", "high"});
        const double low = limits.number("low", std::nullopt, -1e30, 1e30);
        const double high = limits.number("high", std::nullopt, -1e30, 1e30);
        if (limits.ok() && !(low < high)) {
            limits.error = QStringLiteral("low must be below high.");
        }
        if (!range.isObject()) {
            arguments.error = QStringLiteral("range must be an object with low and high.");
        } else if (!limits.ok()) {
            arguments.error = QStringLiteral("range: ") + limits.error;
        } else {
            options.range = StatisticsRange{low, high};
            described.insert(QStringLiteral("range"), range);
        }
    }
    std::shared_ptr<const Image> weights;
    if (arguments.boolean("selection", false) && arguments.ok()) {
        const SelectionView selection = selection_view(document);
        if (!selection.weights) {
            arguments.error = QStringLiteral("the image has no selection.");
        } else if (!selection.enabled) {
            arguments.error = QStringLiteral("the image's selection is switched off.");
        } else if (selection.weights->width() != pixels->width() ||
                   selection.weights->height() != pixels->height()) {
            arguments.error = QStringLiteral("the selection is not of the image's size.");
        } else {
            weights = selection.weights;
            options.mask_inverted = selection.inverted;
            described.insert(QStringLiteral("selection"), selection_info(session));
        }
    }
    const bool luminance = arguments.boolean("luminance", false);
    if (arguments.ok() && luminance && pixels->channels() != 3) {
        arguments.error = QStringLiteral("luminance needs a colour image of three channels.");
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    workspace_.log().info(
        tr("%1 reads the statistics of %2.").arg(who(call.client), session.name()));
    struct Measured {
        Statistics channels;
        std::optional<ChannelStatistics> luminance;
    };
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    const QString name = session.name();
    const int id = image->id;
    run_in_background<Measured>(
        workspace_.pool(), &call,
        [pixels, weights, options, luminance,
         cancel](const std::function<void(double)>& /*progress*/) {
            StatisticsOptions chosen = options;
            if (weights) {
                chosen.mask = weights->plane(0);
            }
            ExecutionContext context;
            context.cancel = cancel.get();
            Measured measured;
            measured.channels = starbench::image_statistics(*pixels, chosen, context);
            if (luminance) {
                measured.luminance = luminance_statistics(*pixels, chosen, context);
            }
            return measured;
        },
        [&call, described, options, id, name](Outcome<Measured> outcome) {
            const SourceTexts english;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(McpToolResult::failure(
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The statistics were cancelled.")
                        : QStringLiteral("The statistics could not be computed: %1")
                              .arg(failure->message)));
                return;
            }
            const Measured& measured = std::get<Measured>(outcome);
            QJsonObject result = described;
            result.insert(QStringLiteral("channels"),
                          mcp_statistics(measured.channels, options.compute));
            if (measured.luminance) {
                QJsonObject entry =
                    mcp_statistics(std::span(&*measured.luminance, 1), options.compute)[0]
                        .toObject();
                entry.remove(QStringLiteral("channel"));
                result.insert(QStringLiteral("luminance"), entry);
            }
            const qint64 measured_pixels =
                measured.channels.empty()
                    ? 0
                    : static_cast<qint64>(measured.channels.front().finite_count +
                                          measured.channels.front().non_finite_count);
            call.finish(McpToolResult::data(
                QStringLiteral("Exact statistics of image %1 (%2), from %3 pixels of each "
                               "channel.")
                    .arg(id)
                    .arg(name)
                    .arg(measured_pixels),
                result));
        });
}

void McpTools::inspect_stars(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "profile", "beta", "grid", "stars"});
    const QString profile = arguments.string("profile", QStringLiteral("gaussian"));
    StarFieldOptions options;
    if (profile == QLatin1String("moffat")) {
        options.detection.profile = StarProfile::moffat;
    } else if (profile != QLatin1String("gaussian") && arguments.ok()) {
        arguments.error = QStringLiteral("\"profile\" must be gaussian or moffat, not %1.")
                              .arg(json_text(arguments.value("profile")));
    }
    if (arguments.has("beta") && options.detection.profile != StarProfile::moffat &&
        arguments.ok()) {
        arguments.error = QStringLiteral("\"beta\" needs the profile moffat.");
    }
    options.detection.moffat_beta = arguments.number("beta", 0.0, 1.5, 10.0);
    options.grid = static_cast<std::size_t>(arguments.integer("grid", 3, 2, 9));
    const auto listed = static_cast<std::size_t>(arguments.integer("stars", 0, 0, 1000));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    workspace_.log().info(tr("%1 measures the stars of %2.").arg(who(call.client), session.name()));
    const std::shared_ptr<const Image> pixels = session.image();
    // The render does not carry the header; the document has it.
    const std::optional<ImagePixelScale> scale = find_pixel_scale(session.document().metadata());
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    const QString name = session.name();
    const int id = image->id;
    struct Inspected {
        StarFieldReport report;
        std::optional<ImagePixelScale> scale;
    };
    run_in_background<std::shared_ptr<Inspected>>(
        workspace_.pool(), &call,
        [pixels, options, scale, cancel](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            auto inspected = std::make_shared<Inspected>();
            inspected->report = inspect_star_field(*pixels, options, context);
            inspected->scale = scale;
            return inspected;
        },
        [&call, id, name, profile, listed](Outcome<std::shared_ptr<Inspected>> outcome) {
            const SourceTexts english;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(McpToolResult::failure(
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The measurement of the stars was cancelled.")
                        : QStringLiteral("The stars could not be measured: %1")
                              .arg(failure->message)));
                return;
            }
            const Inspected& inspected = *std::get<std::shared_ptr<Inspected>>(outcome);
            QJsonObject result = star_field_json(inspected.report, inspected.scale, listed);
            result.insert(QStringLiteral("image"), id);
            result.insert(QStringLiteral("profile"), profile);
            call.finish(McpToolResult::data(
                QStringLiteral("The stars of image %1 (%2): %3")
                    .arg(id)
                    .arg(name)
                    .arg(QString::fromStdString(inspected.report.evaluation.verdict)),
                result));
        });
}

void McpTools::inspect_illumination(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "situation", "flat", "flat_file", "offset", "cells", "dust"});
    IlluminationOptions options;
    if (arguments.has("situation")) {
        const QString text = arguments.string("situation", QString());
        options.situation = illumination_situation_from_identifier(text.toStdString());
        if (!options.situation && arguments.ok()) {
            arguments.error =
                QStringLiteral("\"situation\" must be light, flat, corrected or stack, not %1.")
                    .arg(json_text(arguments.value("situation")));
        }
    }
    options.cells = static_cast<std::size_t>(arguments.integer("cells", 48, 16, 128));
    options.dust = arguments.boolean("dust", true);
    const QString flat_file = arguments.string("flat_file", QString());
    if (arguments.ok() && call.arguments.contains(QStringLiteral("flat")) && !flat_file.isEmpty()) {
        arguments.error = QStringLiteral("Give \"flat\" or \"flat_file\", not both.");
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    // The flat and the offset: other open images, as their renders.
    std::shared_ptr<const Image> flat;
    QString flat_name;
    std::shared_ptr<const Image> offset;
    for (const char* name : {"flat", "offset"}) {
        const QString key = QLatin1String(name);
        if (!call.arguments.contains(key)) {
            continue;
        }
        auto found = find_image(call.arguments.value(key), name, workspace_.images());
        if (auto* why = std::get_if<QString>(&found)) {
            refuse(call, *why);
            return;
        }
        (key == QLatin1String("flat") ? flat : offset) = std::get<McpImage>(found).session->image();
        if (key == QLatin1String("flat")) {
            flat_name = std::get<McpImage>(found).session->name();
        }
    }
    const ImageSession& session = *image->session;
    workspace_.log().info(
        tr("%1 measures the illumination of %2.").arg(who(call.client), session.name()));
    const std::shared_ptr<const Image> pixels = session.image();
    // The render does not carry the header; the document has it.
    const ImageMetadata header = session.document().metadata();
    const IlluminationHeader read = read_illumination_header(header);
    const IlluminationSituation measured = options.situation.value_or(read.situation);
    if (offset && measured == IlluminationSituation::stack) {
        refuse(call, QStringLiteral("A stack is measured as it is: \"offset\" is for a light "
                                    "frame."));
        return;
    }
    // The flat is looked for on the measuring thread, beside the image's file.
    const std::filesystem::path image_file =
        session.file_path().isEmpty() ? std::filesystem::path() : to_path(session.file_path());
    const bool search = !flat && !image_file.empty() &&
                        (!flat_file.isEmpty() || illumination_flat_wanted(read, measured));
    if (!flat_file.isEmpty() && image_file.empty()) {
        refuse(call, QStringLiteral("\"flat_file\" chooses among the flat files found beside "
                                    "the image's file, and this image has no file."));
        return;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    const QString name = session.name();
    const int id = image->id;
    struct Inspected {
        IlluminationReport report;
        QString flat_file;
        QString refusal;
    };
    run_in_background<std::shared_ptr<Inspected>>(
        workspace_.pool(), &call,
        [pixels, header, options, flat, flat_name, offset, image_file, search, flat_file,
         cancel](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            auto inspected = std::make_shared<Inspected>();
            IlluminationOptions chosen = options;
            std::optional<Image> loaded;
            std::optional<IlluminationFlatSearch> found;
            std::filesystem::path named;
            if (flat) {
                chosen.flat_source =
                    IlluminationFlatSource{.origin = IlluminationFlatOrigin::chosen,
                                           .place = std::nullopt,
                                           .name = flat_name.toStdString()};
            } else if (search) {
                found = find_illumination_flat(image_file, pixels->width(), pixels->height(),
                                               pixels->channels(), header);
                if (!flat_file.isEmpty()) {
                    // Only a file the search lists may be chosen: by its path, or by a file
                    // name that one file of the list has.
                    const IlluminationFlatCandidate* by_path = nullptr;
                    std::vector<const IlluminationFlatCandidate*> by_name;
                    for (const IlluminationFlatCandidate& candidate : found->candidates) {
                        const QString path = QString::fromStdU16String(candidate.path.u16string());
                        const QString file_name =
                            QString::fromStdU16String(candidate.path.filename().u16string());
                        if (flat_file == path) {
                            by_path = &candidate;
                        } else if (flat_file == file_name) {
                            by_name.push_back(&candidate);
                        }
                    }
                    if (by_path == nullptr && by_name.size() > 1) {
                        QStringList paths;
                        for (const IlluminationFlatCandidate* candidate : by_name) {
                            paths << QDir::toNativeSeparators(
                                QString::fromStdU16String(candidate->path.u16string()));
                        }
                        inspected->refusal =
                            QStringLiteral("\"flat_file\" %1 names several of the flat files that "
                                           "fit the image: %2. Give its path.")
                                .arg(flat_file, paths.join(QStringLiteral(", ")));
                        return inspected;
                    }
                    if (const IlluminationFlatCandidate* taken =
                            by_path != nullptr ? by_path
                                               : (by_name.empty() ? nullptr : by_name.front())) {
                        named = taken->path;
                        chosen.flat_source =
                            IlluminationFlatSource{.origin = IlluminationFlatOrigin::chosen,
                                                   .place = taken->place,
                                                   .name = std::string()};
                    }
                    if (named.empty()) {
                        inspected->refusal =
                            QStringLiteral("\"flat_file\" %1 is none of the flat files that fit "
                                           "the image beside its file (%2 found).")
                                .arg(flat_file)
                                .arg(found->candidates.size());
                        return inspected;
                    }
                } else if (found->taken) {
                    const IlluminationFlatCandidate& taken = found->candidates[*found->taken];
                    named = taken.path;
                    chosen.flat_source = IlluminationFlatSource{
                        .origin = taken.named ? IlluminationFlatOrigin::named
                                              : IlluminationFlatOrigin::found,
                        .place = taken.place,
                        .name = std::string()};
                }
                chosen.flat_search = &*found;
            }
            if (!named.empty()) {
                loaded = open_flat_file(named);
                inspected->flat_file = QString::fromStdU16String(named.filename().u16string());
            }
            chosen.flat = flat ? flat.get() : (loaded ? &*loaded : nullptr);
            chosen.offset = offset.get();
            inspected->report = starbench::inspect_illumination(*pixels, header, chosen, context);
            return inspected;
        },
        [&call, id, name](Outcome<std::shared_ptr<Inspected>> outcome) {
            const SourceTexts english;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(McpToolResult::failure(
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The measurement of the illumination was cancelled.")
                        : QStringLiteral("The illumination could not be measured: %1")
                              .arg(failure->message)));
                return;
            }
            const Inspected& inspected = *std::get<std::shared_ptr<Inspected>>(outcome);
            if (!inspected.refusal.isEmpty()) {
                call.finish(McpToolResult::failure(inspected.refusal));
                return;
            }
            QJsonObject result = illumination_json(inspected.report);
            result.insert(QStringLiteral("image"), id);
            if (!inspected.flat_file.isEmpty()) {
                result.insert(QStringLiteral("flat_file"), inspected.flat_file);
            }
            call.finish(
                McpToolResult::data(QStringLiteral("The illumination of image %1 (%2): %3")
                                        .arg(id)
                                        .arg(name)
                                        .arg(QString::fromStdString(inspected.report.verdict)),
                                    result));
        });
}

// --- Processes ----------------------------------------------------------------------------------

void McpTools::list_processes(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    workspace_.log().info(tr("%1 lists the processes.").arg(who(call.client)));
    QJsonArray processes;
    for (const Process* process : all_processes()) {
        const ProcessDeclaration& declaration = process->source_declaration();
        QJsonArray parameters;
        for (const ParameterDeclaration& parameter : declaration.parameters) {
            parameters.append(to_qstring(parameter.identifier));
        }
        processes.append(
            QJsonObject{{QStringLiteral("identifier"), to_qstring(declaration.identifier)},
                        {QStringLiteral("label"), to_qstring(declaration.label)},
                        {QStringLiteral("summary"), to_qstring(declaration.summary)},
                        {QStringLiteral("parameters"), parameters},
                        {QStringLiteral("gpu"), declaration.gpu.has_value()},
                        {QStringLiteral("keeps_size"), declaration.keeps_size},
                        {QStringLiteral("every_layer"), declaration.every_layer}});
    }
    call.finish(McpToolResult::data(QStringLiteral("%1 processes.").arg(processes.size()),
                                    QJsonObject{{QStringLiteral("processes"), processes}}));
}

void McpTools::describe_process(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"process", "detail", "choices_of", "filter"});
    const QString identifier = arguments.string("process", std::nullopt);
    const QString detail = arguments.string("detail", QStringLiteral("compact"));
    const QString choices_of = arguments.string("choices_of", QString());
    const QString filter = arguments.string("filter", QString());
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (detail != QStringLiteral("compact") && detail != QStringLiteral("full")) {
        refuse(call, QStringLiteral("detail must be compact or full, not \"%1\".").arg(detail));
        return;
    }
    if (arguments.has("filter") && !arguments.has("choices_of")) {
        refuse(call, QStringLiteral("filter belongs to choices_of: it narrows the choices of one "
                                    "parameter."));
        return;
    }
    if (arguments.has("choices_of") && detail != QStringLiteral("compact")) {
        refuse(call, QStringLiteral("choices_of lists the choices of one parameter, without the "
                                    "description: leave detail out."));
        return;
    }
    const Process* process = find_process(identifier.toStdString());
    if (process == nullptr) {
        refuse(call, QStringLiteral("There is no process \"%1\"; list_processes lists them.")
                         .arg(identifier));
        return;
    }
    workspace_.log().info(tr("%1 reads the description of %2.")
                              .arg(who(call.client), to_qstring(process->declaration().label)));
    if (arguments.has("choices_of")) {
        auto listed = mcp_parameter_choices(process->source_declaration(), choices_of, filter);
        if (const auto* why = std::get_if<QString>(&listed)) {
            refuse(call, *why);
            return;
        }
        const QJsonObject choices = std::get<QJsonObject>(std::move(listed));
        const QString kind = choices.contains(QStringLiteral("options"))
                                 ? QStringLiteral("options")
                                 : QStringLiteral("reference entries");
        const qsizetype shown =
            choices
                .value(choices.contains(QStringLiteral("options")) ? QStringLiteral("options")
                                                                   : QStringLiteral("reference"))
                .toArray()
                .size();
        call.finish(McpToolResult::data(
            filter.isEmpty() ? QStringLiteral("The %1 %2 of %3 of %4.")
                                   .arg(shown)
                                   .arg(kind, choices_of, identifier)
                             : QStringLiteral("%1 of the %2 %3 of %4 of %5 hold \"%6\".")
                                   .arg(shown)
                                   .arg(choices.value(QStringLiteral("count")).toInteger())
                                   .arg(kind, choices_of, identifier, filter),
            choices));
        return;
    }
    const bool full = detail == QStringLiteral("full");
    QJsonObject description = mcp_process_description(process->source_declaration(),
                                                      full ? McpDetail::full : McpDetail::compact);
    // What a program can keep beside the result with the defaults (keep_removed, keep_model).
    const ParameterSet defaults = process->default_parameters();
    const std::optional<std::string> part = process->takes_out(defaults);
    description.insert(QStringLiteral("takes_out"),
                       part ? QJsonValue(to_qstring(*part)) : QJsonValue(QJsonValue::Null));
    const std::optional<FittedModel> model = process->fitted_model(defaults);
    description.insert(QStringLiteral("fits_model"),
                       model ? QJsonValue(to_qstring(model->name)) : QJsonValue(QJsonValue::Null));
    call.finish(McpToolResult::data(
        full ? QStringLiteral("Description of %1.").arg(identifier)
             : QStringLiteral("Compact description of %1: detail \"full\" adds the help texts, "
                              "credits and the JSON Schema; choices_of lists the options of a "
                              "parameter whose options_count is given, or the reference of a "
                              "text.")
                   .arg(identifier),
        description));
}

void McpTools::apply_process(Call& call) { run_process(call, false); }

namespace {

QJsonValue header_value_json(const HeaderValue& value) {
    return std::visit(
        [](const auto& each) -> QJsonValue {
            using Type = std::decay_t<decltype(each)>;
            if constexpr (std::is_same_v<Type, std::monostate>) {
                return QJsonValue(QJsonValue::Null);
            } else if constexpr (std::is_same_v<Type, std::string>) {
                return to_qstring(each);
            } else if constexpr (std::is_same_v<Type, std::int64_t>) {
                return static_cast<qint64>(each);
            } else {
                return each;
            }
        },
        value);
}

/// The records of a header, as image_header and edit_image_header give them.
QJsonObject header_info(int id, const ImageSession& session) {
    const Document& document = session.document();
    const ImageMetadata& metadata = document.metadata();
    QJsonArray records;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        QJsonObject record{{QStringLiteral("name"), to_qstring(keyword.name)}};
        if (is_text_record_name(keyword.name)) {
            record.insert(QStringLiteral("text"), to_qstring(keyword.comment));
        } else {
            record.insert(QStringLiteral("value"), header_value_json(keyword.value));
            record.insert(QStringLiteral("value_text"),
                          to_qstring(header_value_text(keyword.value)));
            record.insert(QStringLiteral("comment"), to_qstring(keyword.comment));
        }
        QJsonArray read_by;
        for (const KeywordUse& use : keyword_uses(keyword.name)) {
            read_by.append(QJsonObject{{QStringLiteral("reader"), to_qstring(use.reader)},
                                       {QStringLiteral("purpose"), to_qstring(use.purpose)}});
        }
        if (!read_by.isEmpty()) {
            record.insert(QStringLiteral("read_by"), read_by);
        }
        if (holds_solution(metadata, keyword.name)) {
            record.insert(QStringLiteral("solution"), true);
        }
        records.append(record);
    }
    QJsonArray written;
    for (const HeaderKeyword& keyword :
         records_written_by_writers(document.width(), document.height(), document.channels())) {
        written.append(QJsonObject{
            {QStringLiteral("name"), to_qstring(keyword.name)},
            {QStringLiteral("value_text"), to_qstring(header_value_text(keyword.value))},
            {QStringLiteral("reason"), to_qstring(written_by_writers_reason(keyword.name))}});
    }
    QJsonArray properties;
    for (const ImageProperty& property :
         image_properties(metadata, document.width(), document.height(), document.channels())) {
        QJsonObject entry{{QStringLiteral("identifier"), to_qstring(property.identifier)},
                          {QStringLiteral("type"), to_qstring(property.type)},
                          {QStringLiteral("value"), to_qstring(property.value)},
                          {QStringLiteral("description"), to_qstring(property.description)}};
        if (!property.size.empty()) {
            entry.insert(QStringLiteral("size"), to_qstring(property.size));
        }
        properties.append(entry);
    }
    static constexpr std::array<const char*, 4> topics{"camera_kind", "sensor", "front_filter",
                                                       "channel_filters"};
    static constexpr std::array<const char*, 4> states{"suggested", "ambiguous", "unknown",
                                                       "unusable"};
    QJsonArray suggestions;
    const CameraSuggestions suggested = suggest_camera(metadata, document.channels());
    for (const CameraSuggestion& finding : suggested.findings) {
        QJsonArray keywords;
        for (const std::string& keyword : finding.keywords) {
            keywords.append(to_qstring(keyword));
        }
        QJsonObject settings;
        for (const auto& [identifier, value] : finding.settings) {
            const auto* option = std::get_if<std::string>(&value);
            const auto* number = std::get_if<double>(&value);
            settings.insert(to_qstring(identifier), option != nullptr
                                                        ? QJsonValue(to_qstring(*option))
                                                    : number != nullptr ? QJsonValue(*number)
                                                                        : QJsonValue());
        }
        QJsonObject entry{{QStringLiteral("topic"),
                           QString::fromLatin1(topics[static_cast<std::size_t>(finding.topic)])},
                          {QStringLiteral("status"),
                           QString::fromLatin1(states[static_cast<std::size_t>(finding.status)])},
                          {QStringLiteral("certain"), finding.certain},
                          {QStringLiteral("keywords"), keywords},
                          {QStringLiteral("text"), to_qstring(finding.text)}};
        if (!settings.isEmpty()) {
            entry.insert(QStringLiteral("parameters"), settings);
        }
        suggestions.append(entry);
    }
    QJsonObject answer{{QStringLiteral("image"), id},
                       {QStringLiteral("records"), records},
                       {QStringLiteral("written_by_writer"), written},
                       {QStringLiteral("properties"), properties},
                       {QStringLiteral("camera_suggestions"), suggestions}};
    if (!suggested.table_problems.empty()) {
        QJsonArray problems;
        for (const std::string& problem : suggested.table_problems) {
            problems.append(to_qstring(problem));
        }
        answer.insert(QStringLiteral("camera_table_problems"), problems);
    }
    return answer;
}

} // namespace

void McpTools::image_header(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    workspace_.log().info(tr("%1 reads the header of %2.").arg(who(call.client), session.name()));
    call.finish(McpToolResult::data(
        QStringLiteral("The header of image %1 (%2): %3 records.")
            .arg(image->id)
            .arg(session.name())
            .arg(static_cast<qint64>(session.document().metadata().keywords.size())),
        header_info(image->id, session)));
}

void McpTools::edit_image_header(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "edits"});
    const QString text = arguments.string("edits", std::nullopt);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const Process* process = find_process("image_header");
    if (process == nullptr || process->declaration().parameters.empty()) {
        refuse(call, QStringLiteral("This version has no process Image Header."));
        return;
    }
    ImageSession& session = *image->session;
    // Checked here first, so that the reason names the edit.
    const HeaderEditsReading reading = read_header_edits(text.toStdString());
    if (reading.problem) {
        refuse(call, QStringLiteral("The edits have a mistake at character %1: %2.")
                         .arg(static_cast<qint64>(reading.offset) + 1)
                         .arg(to_qstring(*reading.problem)));
        return;
    }
    const HeaderEditResult result =
        apply_header_edits(session.document().metadata(), reading.edits);
    if (result.problem) {
        refuse(call, QStringLiteral("No edit was applied. Edit %1 (%2): %3.")
                         .arg(static_cast<qint64>(result.failed_edit) + 1)
                         .arg(to_qstring(header_edit_text(reading.edits[result.failed_edit])),
                              to_qstring(*result.problem)));
        return;
    }
    ParameterSet parameters = process->default_parameters();
    try {
        parameters.set(process->declaration().parameters.front().identifier,
                       ParameterValue{text.toStdString()});
    } catch (const ParameterError& error) {
        refuse(call, to_qstring(error.what()));
        return;
    }
    workspace_.log().info(tr("%1 edits the header of %2 (%3).")
                              .arg(who(call.client), session.name(),
                                   to_qstring(header_edits_summary(reading.edits))));
    const int id = image->id;
    follow_steps(call, session,
                 [&call, id, guarded = QPointer<ImageSession>(&session)](const StepResult& done) {
                     if (done.kind != StepResult::Kind::applied || guarded == nullptr) {
                         call.finish(McpToolResult::failure(done.message));
                         return;
                     }
                     QJsonObject info = header_info(id, *guarded);
                     info.insert(QStringLiteral("message"), done.message);
                     info.insert(QStringLiteral("history_position"),
                                 static_cast<qint64>(guarded->document().history_position()));
                     call.finish(McpToolResult::data(done.message, info));
                 });
    call.step_running = session.apply(&call, *process, parameters, ComputeDevices::cpu());
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The header was not edited.")));
    }
}

void McpTools::make_selection(Call& call) { run_process(call, true); }

namespace {

/// What a linear fit found, for the result of apply_process.
QJsonObject linear_fit_json(const LinearFitResult& fit) {
    QJsonArray channels;
    for (const ChannelLinearFit& channel : fit.channels) {
        channels.append(QJsonObject{{QStringLiteral("offset"), channel.offset},
                                    {QStringLiteral("scale"), channel.scale},
                                    {QStringLiteral("mean_absolute_deviation"), channel.deviation},
                                    {QStringLiteral("pairs"), static_cast<qint64>(channel.pairs)},
                                    {QStringLiteral("pixels"), static_cast<qint64>(channel.pixels)},
                                    {QStringLiteral("unchanged"), channel.unchanged}});
    }
    return QJsonObject{{QStringLiteral("reference"), to_qstring(fit.reference)},
                       {QStringLiteral("reference_luminance"), fit.reference_luminance},
                       {QStringLiteral("low_limit"), fit.low_limit},
                       {QStringLiteral("high_limit"), fit.high_limit},
                       {QStringLiteral("channels"), channels}};
}

/// Three numbers as a JSON array.
QJsonArray json_numbers(std::span<const double> values) {
    QJsonArray array;
    for (const double value : values) {
        array.append(value);
    }
    return array;
}

/// What the dual-band separation measured and solved, for the result of apply_process.
QJsonObject dual_band_json(const DualBandSolution& solution) {
    QJsonArray matrix;
    for (const auto& row : solution.matrix.response) {
        matrix.append(json_numbers(row));
    }
    QJsonArray warnings;
    for (const std::string& warning : solution.warnings) {
        warnings.append(to_qstring(warning));
    }
    QJsonObject json{{QStringLiteral("matrix"), matrix},
                     {QStringLiteral("background"), json_numbers(solution.background)},
                     {QStringLiteral("pixel_noise"), json_numbers(solution.pixel_noise)},
                     {QStringLiteral("noise"), json_numbers(solution.noise)},
                     {QStringLiteral("noise_scale"), static_cast<qint64>(solution.noise_scale)},
                     {QStringLiteral("correlation"), json_numbers(solution.correlation)},
                     {QStringLiteral("weights"), json_numbers(solution.weights)},
                     {QStringLiteral("solve"),
                      QJsonArray{json_numbers(solution.solve[0]), json_numbers(solution.solve[1])}},
                     {QStringLiteral("result_noise"), json_numbers(solution.result_noise)},
                     {QStringLiteral("amplification"), json_numbers(solution.amplification)},
                     {QStringLiteral("pedestal"), solution.pedestal},
                     {QStringLiteral("warnings"), warnings}};
    if (solution.continuum_amplification && std::isfinite(*solution.continuum_amplification)) {
        json.insert(QStringLiteral("continuum_amplification"), *solution.continuum_amplification);
    }
    return json;
}

/// What the black points of statistical_stretch clipped, for the result of apply_process.
QJsonArray black_point_json(const BlackPointClipping& clipping) {
    QJsonArray points;
    for (const BlackPointClip& clip : clipping.black_points) {
        points.append(QJsonObject{{QStringLiteral("subject"), to_qstring(clip.subject)},
                                  {QStringLiteral("black_point"), clip.black_point},
                                  {QStringLiteral("clipped"), static_cast<qint64>(clip.clipped)},
                                  {QStringLiteral("counted"), static_cast<qint64>(clip.counted)},
                                  {QStringLiteral("share"), clip.share()}});
    }
    return points;
}

/// What gradient_removal's check of its polynomial background model found, for the result of
/// apply_process.
QJsonObject gradient_model_json(const GradientRemovalFindings& findings) {
    QJsonArray channels;
    for (const GradientModelCheck& check : findings.channels) {
        channels.append(QJsonObject{{QStringLiteral("channel"), to_qstring(check.channel)},
                                    {QStringLiteral("noise"), check.noise},
                                    {QStringLiteral("range"), check.range},
                                    {QStringLiteral("depth"), check.depth},
                                    {QStringLiteral("warned"), check.warned}});
    }
    QJsonArray warnings;
    for (const std::string& warning : findings.warnings) {
        warnings.append(to_qstring(warning));
    }
    return QJsonObject{{QStringLiteral("degree"), static_cast<qint64>(findings.degree)},
                       {QStringLiteral("channels"), channels},
                       {QStringLiteral("warnings"), warnings}};
}

/// What a step said about samples outside 0 to 1 (starbench/sample_range.h), for the result of
/// apply_process, of the tools that change adjustment layers and of save_image.
QJsonObject sample_range_json(const SampleRangeFindings& findings) {
    const SampleRangeCount& count = findings.count;
    QString kind = QStringLiteral("computed");
    if (findings.kind == SampleRangeFindings::Kind::limited) {
        kind = QStringLiteral("limited");
    } else if (findings.kind == SampleRangeFindings::Kind::stored) {
        kind = QStringLiteral("stored");
    }
    QJsonObject json{{QStringLiteral("kind"), kind},
                     {QStringLiteral("above"), static_cast<qint64>(count.above)},
                     {QStringLiteral("highest"),
                      count.above > 0 ? QJsonValue(count.highest) : QJsonValue(QJsonValue::Null)},
                     {QStringLiteral("below"), static_cast<qint64>(count.below)},
                     {QStringLiteral("lowest"),
                      count.below > 0 ? QJsonValue(count.lowest) : QJsonValue(QJsonValue::Null)},
                     {QStringLiteral("infinite"), static_cast<qint64>(count.infinite)},
                     {QStringLiteral("without_value"), static_cast<qint64>(count.without_value)}};
    if (findings.kind == SampleRangeFindings::Kind::limited) {
        json.insert(QStringLiteral("tool"), to_qstring(findings.tool));
    } else if (findings.kind == SampleRangeFindings::Kind::stored) {
        json.insert(QStringLiteral("file"), to_qstring(findings.file));
    }
    QJsonArray warnings;
    for (const std::string& warning : findings.warnings) {
        warnings.append(to_qstring(warning));
    }
    json.insert(QStringLiteral("warnings"), warnings);
    return json;
}

/// sample_range_json of the findings of a step, if they are such; empty otherwise.
QJsonObject sample_range_json(const std::any& findings) {
    const auto* range = std::any_cast<std::shared_ptr<const SampleRangeFindings>>(&findings);
    return range != nullptr && *range != nullptr ? sample_range_json(**range) : QJsonObject();
}

/// What halo_removal measured, for the result of apply_process: numbers that are not finite (the
/// cap of a ring too small for one) as null.
QJsonObject halo_star_json(const HaloRemovalFindings& findings) {
    const auto number = [](double value) {
        return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
    };
    const auto numbers = [&](const std::vector<double>& values) {
        QJsonArray array;
        for (const double value : values) {
            array.append(number(value));
        }
        return array;
    };
    QJsonArray channels;
    for (std::size_t c = 0; c < findings.channels.size(); ++c) {
        const auto at = [c](const std::vector<double>& values) {
            return c < values.size() ? values[c] : std::nan("");
        };
        // The channel's own fit; none where the halo could not be measured.
        const HaloFit fit = c < findings.fits.size() ? findings.fits[c]
                                                     : HaloFit{.fitted = false,
                                                               .alpha = std::nan(""),
                                                               .r0 = std::nan(""),
                                                               .blend_radius = std::nan("")};
        channels.append(
            QJsonObject{{QStringLiteral("channel"), to_qstring(findings.channels[c])},
                        {QStringLiteral("fitted"), fit.fitted},
                        {QStringLiteral("alpha"), number(fit.alpha)},
                        {QStringLiteral("r0"), number(fit.r0)},
                        {QStringLiteral("blend_radius"), number(fit.blend_radius)},
                        {QStringLiteral("amplitude"), number(at(findings.amplitudes))},
                        {QStringLiteral("background"), number(at(findings.background))},
                        {QStringLiteral("noise"), number(at(findings.background_noise))},
                        {QStringLiteral("rings_capped"), number(at(findings.rings_capped))},
                        {QStringLiteral("pixels_clamped"), number(at(findings.pixels_clamped))},
                        {QStringLiteral("below_background"), number(at(findings.below_background))},
                        {QStringLiteral("below_background_beyond"),
                         number(at(findings.below_background_beyond))}});
    }
    QJsonArray rings;
    for (const HaloRing& ring : findings.rings) {
        rings.append(QJsonObject{{QStringLiteral("radius"), ring.radius},
                                 {QStringLiteral("inner"), ring.inner},
                                 {QStringLiteral("outer"), ring.outer},
                                 {QStringLiteral("pixels"), static_cast<qint64>(ring.pixels)},
                                 {QStringLiteral("median"), numbers(ring.median)},
                                 {QStringLiteral("mode"), numbers(ring.mode)},
                                 {QStringLiteral("fit"), numbers(ring.fit)},
                                 {QStringLiteral("cap"), numbers(ring.cap)},
                                 {QStringLiteral("noise"), numbers(ring.noise)},
                                 {QStringLiteral("model"), numbers(ring.model)},
                                 {QStringLiteral("shared_median"), number(ring.shared_median)},
                                 {QStringLiteral("shared_fit"), number(ring.shared_fit)},
                                 {QStringLiteral("disc"), numbers(ring.disc)}});
    }
    // The reflection disc; null without the option.
    QJsonValue disc(QJsonValue::Null);
    if (const HaloDisc& found = findings.disc; found.sought) {
        disc = QJsonObject{{QStringLiteral("start_x"), found.start_x},
                           {QStringLiteral("start_y"), found.start_y},
                           {QStringLiteral("bound"), found.bound},
                           {QStringLiteral("edge_found"), found.edge_found},
                           {QStringLiteral("found"), found.found},
                           {QStringLiteral("x"), number(found.x)},
                           {QStringLiteral("y"), number(found.y)},
                           {QStringLiteral("outer"), number(found.outer)},
                           {QStringLiteral("inner"), number(found.inner)},
                           {QStringLiteral("softness"), number(found.softness)},
                           {QStringLiteral("edge_significance"), number(found.edge_significance)},
                           {QStringLiteral("amplitude"), numbers(found.amplitude)},
                           {QStringLiteral("fitted"), numbers(found.fitted)},
                           {QStringLiteral("significance"), numbers(found.significance)},
                           {QStringLiteral("capped"), numbers(found.capped)},
                           {QStringLiteral("at_bound"), found.at_bound},
                           {QStringLiteral("at_limit"), found.at_limit}};
    }
    QJsonArray warnings;
    for (const std::string& warning : findings.warnings) {
        warnings.append(to_qstring(warning));
    }
    return QJsonObject{
        {QStringLiteral("index"), static_cast<qint64>(findings.index)},
        {QStringLiteral("order"), static_cast<qint64>(findings.order)},
        {QStringLiteral("same_as"), findings.same_as
                                        ? QJsonValue(static_cast<qint64>(*findings.same_as))
                                        : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("shape_shared"), findings.shape_shared},
        {QStringLiteral("amplitude_rings"), static_cast<qint64>(findings.amplitude_rings)},
        {QStringLiteral("shape_misfit"), number(findings.shape_misfit)},
        {QStringLiteral("measured"), findings.measured},
        {QStringLiteral("star_found"), findings.star_found},
        {QStringLiteral("saturated"), findings.saturated},
        {QStringLiteral("star_x"), findings.star_x},
        {QStringLiteral("star_y"), findings.star_y},
        {QStringLiteral("halo_x"), findings.halo_x},
        {QStringLiteral("halo_y"), findings.halo_y},
        {QStringLiteral("core_radius"), findings.core_radius},
        {QStringLiteral("reach"), findings.reach},
        {QStringLiteral("reach_automatic"), findings.reach_automatic},
        // None where the halo was not measured (no rings, no fit).
        {QStringLiteral("blend_radius"),
         findings.measured ? number(findings.blend_radius) : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("fitted"), findings.fitted},
        {QStringLiteral("alpha"), number(findings.alpha)},
        {QStringLiteral("r0"), number(findings.r0)},
        {QStringLiteral("shared"), findings.shared},
        {QStringLiteral("channels"), channels},
        {QStringLiteral("rings"), rings},
        {QStringLiteral("disc"), disc},
        {QStringLiteral("warnings"), warnings}};
}

/// What halo_removal measured, for the result of apply_process: the first star's findings with
/// the cautions of the whole run, every star's own, and how the stars were separated.
QJsonObject halo_json(const HaloRemovalFindings& findings) {
    QJsonObject result = halo_star_json(findings);
    QJsonArray stars;
    for (const HaloRemovalFindings& star : findings.stars) {
        stars.append(halo_star_json(star));
    }
    result.insert(QStringLiteral("stars"), stars);
    result.insert(QStringLiteral("passes"), static_cast<qint64>(findings.passes));
    result.insert(QStringLiteral("settled"), findings.settled);
    result.insert(QStringLiteral("change"), findings.change);
    QJsonValue shape(QJsonValue::Null);
    if (const HaloShape& found = findings.shape; found.sought) {
        QJsonArray sharing;
        for (const std::size_t star : found.stars) {
            sharing.append(static_cast<qint64>(star));
        }
        QJsonArray alpha;
        QJsonArray r0;
        for (std::size_t c = 0; c < found.alpha.size(); ++c) {
            alpha.append(found.alpha[c]);
            r0.append(found.r0[c]);
        }
        shape = QJsonObject{{QStringLiteral("used"), found.used},
                            {QStringLiteral("stars"), sharing},
                            {QStringLiteral("alpha"), alpha},
                            {QStringLiteral("r0"), r0}};
    }
    result.insert(QStringLiteral("shape"), shape);
    return result;
}

/// What detail_preserving_stretch measured, for the result of apply_process.
QJsonObject adaptive_stretch_json(const DetailPreservingSettings& settings) {
    return QJsonObject{{QStringLiteral("offsets"), json_numbers(settings.offsets)},
                       {QStringLiteral("sky"), settings.sky},
                       {QStringLiteral("noise"), settings.noise},
                       {QStringLiteral("black_point"), settings.black_point},
                       {QStringLiteral("background"), settings.background},
                       {QStringLiteral("midtone"), settings.midtone},
                       {QStringLiteral("knee"), settings.knee},
                       {QStringLiteral("unchanged"), settings.unchanged}};
}

/// What the continuum subtraction measured from the stars, for the result of apply_process.
QJsonObject continuum_json(const ContinuumSubtraction& found) {
    const ContinuumReport& report = found.report;
    constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
    QJsonArray candidates;
    for (const ContinuumCandidate& candidate : report.candidates) {
        candidates.append(QJsonObject{
            {QStringLiteral("image"), to_qstring(candidate.image)},
            {QStringLiteral("channel"),
             QString::fromLatin1(candidate.channels == 1 ? "grey" : colours.at(candidate.channel))},
            {QStringLiteral("label"), to_qstring(continuum_candidate_label(candidate))},
            {QStringLiteral("weight"), candidate.weight},
            {QStringLiteral("weight_error"), candidate.weight_error},
            {QStringLiteral("share"), candidate.share}});
    }
    const auto count = [](std::size_t value) { return static_cast<qint64>(value); };
    QJsonArray alignment;
    for (const ContinuumAlignment& entry : report.alignment) {
        alignment.append(QJsonObject{{QStringLiteral("image"), to_qstring(entry.image)},
                                     {QStringLiteral("matched"), count(entry.matched)},
                                     {QStringLiteral("shift_x"), entry.shift_x},
                                     {QStringLiteral("shift_y"), entry.shift_y},
                                     {QStringLiteral("spread"), entry.spread},
                                     {QStringLiteral("fwhm"), entry.fwhm}});
    }
    QJsonArray cautions;
    for (const std::string& caution : report.cautions) {
        cautions.append(to_qstring(caution));
    }
    const auto finite = [](double value) {
        return std::isfinite(value) ? QJsonValue(value) : QJsonValue();
    };
    return QJsonObject{{QStringLiteral("candidates"), candidates},
                       {QStringLiteral("stars"),
                        QJsonObject{{QStringLiteral("measured"), count(report.stars.size())},
                                    {QStringLiteral("used"), count(report.used)},
                                    {QStringLiteral("rejected"), count(report.rejected)},
                                    {QStringLiteral("faint"), count(report.faint)},
                                    {QStringLiteral("saturated"), count(report.saturated)},
                                    {QStringLiteral("blended"), count(report.blended)},
                                    {QStringLiteral("edge"), count(report.edge)},
                                    {QStringLiteral("not_found"), count(report.not_found)},
                                    {QStringLiteral("not_positive"), count(report.not_positive)}}},
                       {QStringLiteral("scatter"), finite(report.scatter)},
                       {QStringLiteral("intrinsic_scatter"), finite(report.intrinsic_scatter)},
                       {QStringLiteral("narrowband_fwhm"), finite(report.narrowband_fwhm)},
                       {QStringLiteral("alignment"), alignment},
                       {QStringLiteral("narrowband_blur"), found.narrowband_blur},
                       {QStringLiteral("blur"), json_numbers(found.blur)},
                       {QStringLiteral("line_share"), found.line_share},
                       {QStringLiteral("star_removal"), to_qstring(found.star_removal)},
                       {QStringLiteral("with_stars"), found.with_stars},
                       {QStringLiteral("cautions"), cautions}};
}
} // namespace

void McpTools::run_process(Call& call, bool selection) {
    Arguments arguments(call.arguments);
    if (selection) {
        arguments.only({"image", "process", "parameters", "device", "accuracy", "combination",
                        "result", "background"});
    } else {
        arguments.only({"image", "process", "parameters", "device", "accuracy", "keep_model",
                        "keep_removed", "common_area", "new_image", "name", "background",
                        "all_layers"});
    }
    call.background = arguments.boolean("background", false);
    const QString keep_model_name =
        selection ? QString() : arguments.string("keep_model", QStringLiteral("none"));
    const QStringList keep_model_names{QStringLiteral("none"), QStringLiteral("separate_image"),
                                       QStringLiteral("layer")};
    if (!selection && arguments.ok() && !keep_model_names.contains(keep_model_name)) {
        refuse(call, QStringLiteral("keep_model must be none, separate_image or layer, not "
                                    "\"%1\".")
                         .arg(keep_model_name));
        return;
    }
    // In the order of ModelKept.
    const auto kept_model = static_cast<ModelKept>(std::max<qsizetype>(
        0, keep_model_names.indexOf(keep_model_name.isEmpty() ? QStringLiteral("none")
                                                              : keep_model_name)));
    const QString keep_removed_name =
        selection ? QString() : arguments.string("keep_removed", QStringLiteral("discarded"));
    // In the order of RemovedPart.
    const QStringList keep_removed_names{QStringLiteral("discarded"), QStringLiteral("layer_added"),
                                         QStringLiteral("layer_screened"),
                                         QStringLiteral("image_added"),
                                         QStringLiteral("image_screened")};
    if (!selection && arguments.ok() && !keep_removed_names.contains(keep_removed_name)) {
        refuse(call, QStringLiteral("keep_removed must be discarded, layer_added, "
                                    "layer_screened, image_added or image_screened, not \"%1\".")
                         .arg(keep_removed_name));
        return;
    }
    const auto removed = static_cast<RemovedPart>(std::max<qsizetype>(
        0, keep_removed_names.indexOf(keep_removed_name.isEmpty() ? QStringLiteral("discarded")
                                                                  : keep_removed_name)));
    const bool new_image = !selection && arguments.boolean("new_image", false);
    const bool common_area = !selection && arguments.boolean("common_area", false);
    const bool all_layers = !selection && arguments.boolean("all_layers", false);
    if (arguments.ok() && all_layers &&
        (new_image || common_area || keep_model_name != QStringLiteral("none") ||
         keep_removed_name != QStringLiteral("discarded"))) {
        refuse(call, QStringLiteral("all_layers acts on the pixels of every layer: it does not go "
                                    "with keep_model, keep_removed, common_area or new_image."));
        return;
    }
    const QString new_name = selection ? QString() : arguments.string("name", QString());
    if (arguments.ok() && !new_image && arguments.has("name")) {
        refuse(call, QStringLiteral("name belongs to new_image: it names the new image."));
        return;
    }
    if (arguments.ok() && new_image) {
        // Their defaults, given explicitly, change nothing.
        const std::array<std::pair<const char*, QJsonValue>, 5> others{
            {{"device", QJsonValue(QJsonValue::Undefined)},
             {"accuracy", QStringLiteral("reference")},
             {"keep_model", QStringLiteral("none")},
             {"keep_removed", QStringLiteral("discarded")},
             {"common_area", false}}};
        for (const auto& [other, fallback] : others) {
            if (arguments.has(other) && arguments.value(other) != fallback) {
                refuse(call, QStringLiteral("%1 does not apply with new_image, which makes new "
                                            "images and leaves the image as it is.")
                                 .arg(QLatin1String(other)));
                return;
            }
        }
    }
    if (arguments.ok() && new_image && arguments.has("name")) {
        if (const QString problem = new_image_name_problem(new_name); !problem.isEmpty()) {
            refuse(call, problem);
            return;
        }
    }
    const QString identifier = arguments.string("process", std::nullopt);
    const QString device_name = arguments.string("device", QString());
    if (arguments.ok() && !device_name.isEmpty() && device_name != QStringLiteral("cpu") &&
        device_name != QStringLiteral("gpu")) {
        refuse(call,
               QStringLiteral("device must be \"cpu\" or \"gpu\", not \"%1\".").arg(device_name));
        return;
    }
    const QString accuracy_name = arguments.string("accuracy", QStringLiteral("reference"));
    if (arguments.ok() && accuracy_name != QStringLiteral("reference") &&
        accuracy_name != QStringLiteral("fast")) {
        refuse(
            call,
            QStringLiteral("accuracy must be reference or fast, not \"%1\".").arg(accuracy_name));
        return;
    }
    const QString combination_name =
        selection ? arguments.string("combination", QStringLiteral("replace")) : QString();
    const QString result_name =
        selection ? arguments.string("result", QStringLiteral("selection")) : QString();
    const bool mask_image = result_name == QStringLiteral("mask_image");
    if (selection && arguments.ok() && !mask_image && result_name != QStringLiteral("selection")) {
        refuse(
            call,
            QStringLiteral("result must be selection or mask_image, not \"%1\".").arg(result_name));
        return;
    }
    if (arguments.ok() && call.background && (new_image || mask_image)) {
        refuse(call, QStringLiteral("background belongs to a step on the image, and %1 makes a "
                                    "new image instead: call without background.")
                         .arg(new_image ? QStringLiteral("new_image")
                                        : QStringLiteral("result mask_image")));
        return;
    }
    if (mask_image && combination_name != QStringLiteral("replace")) {
        refuse(call, QStringLiteral("A mask image holds the new selection alone: combination "
                                    "must be replace with result mask_image."));
        return;
    }
    SelectionCombination combination = SelectionCombination::replace;
    if (selection && arguments.ok()) {
        const auto found =
            std::find_if(combinations.begin(), combinations.end(), [&](const auto& entry) {
                return combination_name == QLatin1String(entry.first);
            });
        if (found == combinations.end()) {
            refuse(call, QStringLiteral("combination must be replace, add, subtract or "
                                        "intersect, not \"%1\".")
                             .arg(combination_name));
            return;
        }
        combination = found->second;
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    // LRGB Combination and Join Fields make their new images without an image to start from.
    std::optional<McpImage> image;
    if (!new_image || arguments.has("image")) {
        image = image_argument(call);
        if (!image) {
            return;
        }
    }
    const Process* process = find_process(identifier.toStdString());
    if (process == nullptr) {
        refuse(call, QStringLiteral("There is no process \"%1\"; list_processes lists them.")
                         .arg(identifier));
        return;
    }
    const std::string_view process_identifier = process->declaration().identifier;
    if (new_image && !ChannelCommands::makes_new_images(process_identifier)) {
        refuse(call, QStringLiteral("%1 makes no new image: new_image belongs to pixel_math, "
                                    "lrgb_combination, dual_band_separation and field_join. "
                                    "make_selection with result mask_image opens a selection as "
                                    "a new image.")
                         .arg(identifier));
        return;
    }
    if (new_image && !image &&
        (process_identifier == pixel_math_identifier ||
         process_identifier == dual_band_identifier)) {
        refuse(call, QStringLiteral("%1 makes its new image from an image: the argument "
                                    "\"image\" is missing.")
                         .arg(identifier));
        return;
    }
    auto checked = mcp_parameters_from(*process, arguments.value("parameters"));
    if (const auto* problem = std::get_if<QString>(&checked)) {
        refuse(call, QStringLiteral("%1 was not applied: %2").arg(identifier, *problem));
        return;
    }
    ParameterSet parameters = std::get<ParameterSet>(std::move(checked));
    if (common_area) {
        if (process->declaration().identifier != "crop") {
            refuse(call, QStringLiteral("common_area belongs to crop only."));
            return;
        }
        // The record of the document's header, as the Crop window takes it; without one the
        // samples of the image as shown.
        const Document& document = image->session->document();
        PixelRectangle found;
        if (const auto record =
                read_common_area(document.metadata(), document.width(), document.height())) {
            found = record->rectangle;
        } else {
            const std::shared_ptr<const Image> pixels = image->session->image();
            if (pixels == nullptr || pixels->width() != document.width() ||
                pixels->height() != document.height()) {
                refuse(call, QStringLiteral("crop was not applied: the image is shown reduced; "
                                            "try again once its full image is ready."));
                return;
            }
            const CropArea area = crop_area(*pixels);
            if (!area.usable()) {
                refuse(call, QStringLiteral("crop was not applied: the image records no area "
                                            "all frames cover. %1")
                                 .arg(to_qstring(area.refusal)));
                return;
            }
            found = area.rectangle;
        }
        ParameterSet rectangle = crop_parameters(found);
        for (const char* kept : {"fill", "fill_red", "fill_green", "fill_blue"}) {
            rectangle.set(kept, parameters.value(kept));
        }
        parameters = std::move(rectangle);
    }
    if (kept_model != ModelKept::none && !process->fitted_model(parameters)) {
        refuse(call, QStringLiteral("%1 fits no model to keep with these parameters: keep_model "
                                    "belongs to a process such as gradient_removal with result "
                                    "corrected.")
                         .arg(identifier));
        return;
    }
    const std::optional<std::string> part = process->takes_out(parameters);
    if (removed != RemovedPart::discarded && !part) {
        refuse(call, QStringLiteral("%1 takes nothing out of the image with these parameters: "
                                    "keep_removed belongs to a process that does, such as "
                                    "starnet_star_removal, which takes the stars out.")
                         .arg(identifier));
        return;
    }
    if (removed != RemovedPart::discarded && kept_model != ModelKept::none) {
        refuse(call, QStringLiteral("keep_removed and keep_model cannot be given together."));
        return;
    }
    if (removed != RemovedPart::discarded || kept_model != ModelKept::none) {
        // As the window offers both: only while the step goes to the pixels of a layer.
        bool pixels = false;
        try {
            pixels = image->session->document().target().part == TargetPart::pixels;
        } catch (const DocumentError&) {
            pixels = false;
        }
        if (!pixels) {
            refuse(call,
                   QStringLiteral("%1 needs the pixels of a layer as the target, and the image's "
                                  "target is a mask or an adjustment layer: choose a pixel layer "
                                  "with change_layer first (list_layers shows the target).")
                       .arg(removed != RemovedPart::discarded ? QStringLiteral("keep_removed")
                                                              : QStringLiteral("keep_model")));
            return;
        }
    }
    if (all_layers) {
        const SourceTexts english;
        if (const QString problem = all_layers_problem(image->session->document(), *process);
            !problem.isEmpty()) {
            refuse(call,
                   QStringLiteral("%1 was not applied to all layers: %2").arg(identifier, problem));
            return;
        }
    }
    if (selection && !process->declaration().makes_selection) {
        refuse(call, QStringLiteral("%1 does not make a selection; make_selection takes "
                                    "star_selection, brightness_selection or another process "
                                    "whose description says it makes a selection.")
                         .arg(identifier));
        return;
    }
    // Another image a process reads (the reference of linear_fit, the channels of
    // lrgb_combination, the images a pixel_math expression names) is an open image, by name.
    for (const std::string& read : process->images_read(parameters)) {
        const QString name = to_qstring(read);
        const auto images = workspace_.images();
        const bool open = std::any_of(images.begin(), images.end(), [&](const McpImage& candidate) {
            return candidate.session->name().compare(name, Qt::CaseInsensitive) == 0;
        });
        if (open) {
            continue;
        }
        QString parameter;
        for (const ParameterDeclaration& declaration : process->declaration().parameters) {
            const auto* text = std::get_if<TextParameter>(&declaration.kind);
            if (text == nullptr) {
                continue;
            }
            // A list of images (the fields of a mosaic), one name per line, names it among them.
            const std::vector<std::string> listed =
                text->names_images ? field_names(parameters.text(declaration.identifier))
                                   : std::vector<std::string>{};
            if ((text->names_image && parameters.text(declaration.identifier) == read) ||
                std::find(listed.begin(), listed.end(), read) != listed.end()) {
                parameter = to_qstring(declaration.identifier) + QStringLiteral(": ");
            }
        }
        refuse(call, name.isEmpty()
                         ? QStringLiteral("%1 was not applied: %2name the open image it reads; "
                                          "list_images lists them.")
                               .arg(identifier, parameter)
                         : QStringLiteral("%1 was not applied: %2no open image is called \"%3\"; "
                                          "list_images lists the open images.")
                               .arg(identifier, parameter, name));
        return;
    }
    // Only the user can accept a licence agreement; an assistant cannot do it for them.
    if (const std::string& tool = process->declaration().external_tool;
        !tool.empty() && licence_pending(tool)) {
        refuse(call,
               QStringLiteral("%1 was not applied: it runs %2, whose licence agreement the user "
                              "has not accepted (or has changed since). Only the user can accept "
                              "it, in Starbench: Apply in the process window of %1 shows the "
                              "agreement, as Review Agreement in Edit > Settings > External Tools "
                              "does. An assistant cannot accept it on the user's behalf; ask the "
                              "user to read and accept it, or to decline.")
                   .arg(identifier, to_qstring(find_external_tool(tool)->name)));
        return;
    }

    if (mask_image) {
        make_mask_image(call, *image, process, &parameters);
        return;
    }
    if (new_image) {
        make_new_images(call, image, *process, parameters, new_name);
        return;
    }

    ComputeDevices& devices = workspace_.devices();
    ComputeChoice device = devices.current();
    if (device_name == QStringLiteral("cpu")) {
        device = ComputeDevices::cpu();
    } else if (device_name == QStringLiteral("gpu")) {
        const GpuDeviceList& list = devices.devices();
        std::optional<std::size_t> index = device.gpu_index;
        if (!index) {
            index = list.automatic_choice;
        }
        if (!index || *index >= list.devices.size()) {
            refuse(call, QStringLiteral("There is no GPU device: %1 Use device \"cpu\".")
                             .arg(to_qstring(list.problem)));
            return;
        }
        device = ComputeChoice{index, to_qstring(list.devices[*index].name)};
    }
    // Exact unless asked: an agent's steps are repeatable by default.
    device.accuracy =
        accuracy_name == QStringLiteral("fast") ? GpuAccuracy::fast : GpuAccuracy::reference;

    ImageSession& session = *image->session;
    const QString label = to_qstring(process->declaration().label);
    QStringList values;
    for (const ParameterDeclaration& parameter : process->declaration().parameters) {
        values << to_qstring(parameter.identifier) + QLatin1Char('=') +
                      to_qstring(parameters.to_text(parameter.identifier));
    }
    // The device that computes the process (Process::computes_on_gpu), as the step names it.
    const QString computed_on = device.gpu_index && !process->computes_on_gpu(parameters)
                                    ? ComputeDevices::cpu().name
                                    : device.name;
    workspace_.log().info(tr("%1 applies %2 to %3 on %4 (%5).")
                              .arg(who(call.client), label, session.name(), computed_on,
                                   values.join(QStringLiteral(", "))));
    const auto start = Clock::now();
    const int id = image->id;
    const QJsonObject values_json = mcp_parameter_values(parameters);
    // What the step keeps beside the result: the image it opens (part_taken_out, after the step
    // has finished), the layer it adds, which is new.
    const std::vector<LayerId> layers_before = session.document().layer_ids();
    const bool opens_image = kept_model == ModelKept::separate_image ||
                             removed == RemovedPart::image_added ||
                             removed == RemovedPart::image_screened;
    QJsonObject kept;
    if (removed != RemovedPart::discarded) {
        kept.insert(QStringLiteral("part"), to_qstring(*part));
        kept.insert(QStringLiteral("as"), keep_removed_name);
    }
    follow_steps(
        call, session,
        [this, &call, id, identifier, computed_on, start, values_json, layers_before, opens_image,
         kept, guarded = QPointer<ImageSession>(&session)](const StepResult& result) {
            if (result.kind != StepResult::Kind::applied || guarded == nullptr) {
                QString message = result.message;
                if (result.kind == StepResult::Kind::gpu_failed) {
                    message += QStringLiteral(" Pass device \"cpu\" to run it on the "
                                              "CPU.");
                }
                call.finish(McpToolResult::failure(message));
                return;
            }
            const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
            const std::shared_ptr<const Statistics> statistics = guarded->statistics();
            QJsonObject applied{
                {QStringLiteral("image"), id},
                {QStringLiteral("process"), identifier},
                // As the history keeps them: settled with the catalogue.
                {QStringLiteral("parameters"),
                 result.parameters ? mcp_parameter_values(*result.parameters) : values_json},
                // Where the process computed, as the step's message names it: also the CPU where
                // the process left the device by itself (for want of its memory, or for the
                // image).
                {QStringLiteral("device"),
                 result.computed_on.isEmpty() ? computed_on : result.computed_on},
                {QStringLiteral("seconds"), seconds},
                {QStringLiteral("message"), result.message},
                {QStringLiteral("history_position"),
                 static_cast<qint64>(guarded->document().history_position())},
                {QStringLiteral("statistics"),
                 statistics ? mcp_statistics(*statistics) : QJsonArray{}},
                {QStringLiteral("selection"), selection_info(*guarded)}};
            // An external tool runs its model where it chooses, as list_images says of it.
            if (result.process != nullptr && result.parameters != nullptr) {
                if (const auto tool = external_tool_device(*result.process, *result.parameters)) {
                    applied.insert(QStringLiteral("device"),
                                   *tool == ExternalToolDevice::processor
                                       ? QJsonValue(ComputeDevices::cpu().name)
                                       : QJsonValue(QJsonValue::Null));
                    applied.insert(QStringLiteral("tool_device"), tool_device_name(*tool));
                }
            }
            if (const auto* fit =
                    std::any_cast<std::shared_ptr<const LinearFitResult>>(&result.findings);
                fit != nullptr && *fit != nullptr) {
                applied.insert(QStringLiteral("found"), linear_fit_json(**fit));
            }
            if (const QJsonObject stars = star_colour_json(result.findings); !stars.isEmpty()) {
                applied.insert(QStringLiteral("star_colours"), stars);
            }
            if (const QJsonObject colour = colour_fit_json(result.findings); !colour.isEmpty()) {
                applied.insert(QStringLiteral("colour_calibration"), colour);
            }
            if (const QJsonObject flux = flux_scale_json(result.findings); !flux.isEmpty()) {
                applied.insert(QStringLiteral("flux_calibration"), flux);
            }
            if (const auto* separation =
                    std::any_cast<std::shared_ptr<const DualBandSolution>>(&result.findings);
                separation != nullptr && *separation != nullptr) {
                applied.insert(QStringLiteral("dual_band"), dual_band_json(**separation));
            }
            if (const auto* clipping =
                    std::any_cast<std::shared_ptr<const BlackPointClipping>>(&result.findings);
                clipping != nullptr && *clipping != nullptr) {
                applied.insert(QStringLiteral("black_points"), black_point_json(**clipping));
            }
            if (const auto* model =
                    std::any_cast<std::shared_ptr<const GradientRemovalFindings>>(&result.findings);
                model != nullptr && *model != nullptr && (*model)->degree != 0) {
                applied.insert(QStringLiteral("background_model"), gradient_model_json(**model));
            }
            if (const auto* halo =
                    std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&result.findings);
                halo != nullptr && *halo != nullptr) {
                applied.insert(QStringLiteral("halo"), halo_json(**halo));
            }
            if (const auto* stretch =
                    std::any_cast<std::shared_ptr<const DetailPreservingSettings>>(
                        &result.findings);
                stretch != nullptr && *stretch != nullptr) {
                applied.insert(QStringLiteral("measured_stretch"),
                               adaptive_stretch_json(**stretch));
            }
            if (const auto* continuum =
                    std::any_cast<std::shared_ptr<const ContinuumSubtraction>>(&result.findings);
                continuum != nullptr && *continuum != nullptr) {
                applied.insert(QStringLiteral("continuum"), continuum_json(**continuum));
            }
            if (const QJsonObject range = sample_range_json(result.findings); !range.isEmpty()) {
                applied.insert(QStringLiteral("sample_range"), range);
            }
            if (!kept.isEmpty()) {
                QJsonObject kept_part = kept;
                // A kept layer: the one the step added.
                const Document& document = guarded->document();
                for (const LayerId layer : document.layer_ids()) {
                    if (std::find(layers_before.begin(), layers_before.end(), layer) ==
                        layers_before.end()) {
                        kept_part.insert(QStringLiteral("layer"), static_cast<qint64>(layer));
                        kept_part.insert(QStringLiteral("layer_name"),
                                         to_qstring(document.layer(layer).name()));
                    }
                }
                applied.insert(QStringLiteral("kept_part"), kept_part);
            }
            if (!opens_image) {
                applied.insert(QStringLiteral("opened_images"), QJsonArray{});
                call.finish(McpToolResult::data(result.message, applied));
                return;
            }
            // The image of the part or model opens when step_finished has been handled: the
            // session hands it over with part_taken_out right after this, and the main window
            // (connected to the session before this call) opens it in its window before the
            // call hears of it. The images open then that were not open now are this step's;
            // an image opened by someone else while the step ran is open now already.
            std::vector<int> open_before;
            for (const McpImage& open : workspace_.images()) {
                open_before.push_back(open.id);
            }
            const auto finish_opened = [this, &call, applied,
                                        message = result.message](const std::vector<int>& before) {
                if (call.finished()) {
                    return;
                }
                const SourceTexts english;
                std::vector<McpImage> opened;
                for (const McpImage& open : workspace_.images()) {
                    if (std::find(before.begin(), before.end(), open.id) == before.end()) {
                        opened.push_back(open);
                    }
                }
                call.finish(McpToolResult::data(with_opened_text(message, opened),
                                                with_opened_images(applied, opened)));
            };
            connect(guarded.data(), &ImageSession::part_taken_out, &call,
                    [&call, finish_opened, open_before] {
                        contain(call, [&] { finish_opened(open_before); });
                    });
            // A step that handed nothing over opened nothing.
            QMetaObject::invokeMethod(
                &call,
                [this, &call, finish_opened] {
                    std::vector<int> now;
                    for (const McpImage& open : workspace_.images()) {
                        now.push_back(open.id);
                    }
                    contain(call, [&] { finish_opened(now); });
                },
                Qt::QueuedConnection);
        });
    call.step_running = session.apply(&call, *process, parameters, device, combination, removed,
                                      kept_model, all_layers);
    if (!call.step_running && !call.finished()) {
        call.finish(
            McpToolResult::failure(QStringLiteral("%1 was not applied.")
                                       .arg(to_qstring(process->source_declaration().label))));
    }
}

void McpTools::make_new_images(Call& call, const std::optional<McpImage>& image,
                               const Process& process, const ParameterSet& parameters,
                               const QString& name) {
    const QString identifier = to_qstring(process.declaration().identifier);
    const QString label = to_qstring(process.declaration().label);
    workspace_.log().info(image ? tr("%1 makes new images from %2 with %3.")
                                      .arg(who(call.client), image->session->name(), label)
                                : tr("%1 makes a new image with %2.").arg(who(call.client), label));
    const QPointer<Call> guarded(&call);
    const QJsonObject values = mcp_parameter_values(parameters);
    workspace_.make_new_images(
        image ? std::optional<int>(image->id) : std::nullopt, process, parameters, name,
        [this, guarded, identifier, values](const std::vector<int>& ids, const QString& text,
                                            const QStringList& report) {
            const SourceTexts english;
            if (guarded == nullptr || guarded->finished()) {
                return;
            }
            if (ids.empty()) {
                guarded->finish(McpToolResult::failure(text));
                return;
            }
            const std::vector<McpImage> opened = images_with_ids(workspace_.images(), ids);
            QJsonArray made;
            for (const McpImage& open : opened) {
                made.append(image_info(open));
            }
            QJsonObject result{{QStringLiteral("process"), identifier},
                               {QStringLiteral("parameters"), values},
                               {QStringLiteral("images"), made},
                               {QStringLiteral("messages"), QJsonArray::fromStringList(report)}};
            // A new image of Pixel Math with samples outside 0 to 1.
            if (const QJsonObject range = sample_range_json(workspace_.new_image_findings());
                !range.isEmpty()) {
                result.insert(QStringLiteral("sample_range"), range);
            }
            guarded->finish(McpToolResult::data(with_opened_text(text, opened),
                                                with_opened_images(result, opened)));
        });
}

void McpTools::change_selection(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "action", "radius", "source"});
    const QString action = arguments.string("action", std::nullopt);
    const bool radial = action == QStringLiteral("feather") || action == QStringLiteral("grow") ||
                        action == QStringLiteral("shrink");
    // The limits of Document::feather_selection, grow_selection and shrink_selection.
    const double radius =
        radial ? arguments.number("radius", std::nullopt,
                                  action == QStringLiteral("feather") ? 0.3 : 0.5,
                                  action == QStringLiteral("feather") ? 5000.0 : 100.0)
               : 0.0;
    if (arguments.ok() && !radial && arguments.has("radius")) {
        refuse(call, QStringLiteral("radius belongs to feather, grow and shrink."));
        return;
    }
    if (arguments.ok() && action != QStringLiteral("from_image") && arguments.has("source")) {
        refuse(call, QStringLiteral("source belongs to from_image."));
        return;
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const QStringList actions{QStringLiteral("invert"),  QStringLiteral("clear"),
                              QStringLiteral("enable"),  QStringLiteral("disable"),
                              QStringLiteral("feather"), QStringLiteral("grow"),
                              QStringLiteral("shrink"),  QStringLiteral("from_image")};
    if (!actions.contains(action)) {
        refuse(call, QStringLiteral("action must be invert, clear, enable, disable, feather, "
                                    "grow, shrink or from_image, not \"%1\".")
                         .arg(action));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    std::shared_ptr<const Image> source_pixels;
    QString source_name;
    if (action == QStringLiteral("from_image")) {
        auto source = find_image(call.arguments.value(QStringLiteral("source")), "source",
                                 workspace_.images());
        if (auto* why = std::get_if<QString>(&source)) {
            refuse(call, QStringLiteral("No selection can be taken from it: %1").arg(*why));
            return;
        }
        source_pixels = std::get<McpImage>(source).session->image();
        source_name = std::get<McpImage>(source).session->name();
    }
    workspace_.log().info(
        tr("%1 changes the selection of %2: %3.").arg(who(call.client), session.name(), action));
    const int id = image->id;
    follow_steps(
        call, session,
        [&call, id, action, guarded = QPointer<ImageSession>(&session)](const StepResult& result) {
            if (result.kind != StepResult::Kind::applied || guarded == nullptr) {
                call.finish(McpToolResult::failure(result.message));
                return;
            }
            call.finish(McpToolResult::data(
                result.message,
                QJsonObject{{QStringLiteral("image"), id},
                            {QStringLiteral("action"), action},
                            {QStringLiteral("message"), result.message},
                            {QStringLiteral("history_position"),
                             static_cast<qint64>(guarded->document().history_position())},
                            {QStringLiteral("selection"), selection_info(*guarded)}}));
        });
    bool started = false;
    if (action == QStringLiteral("invert")) {
        started = session.invert_selection(&call);
    } else if (action == QStringLiteral("clear")) {
        started = session.clear_selection(&call);
    } else if (action == QStringLiteral("enable") || action == QStringLiteral("disable")) {
        started = session.set_selection_enabled(&call, action == QStringLiteral("enable"));
    } else if (action == QStringLiteral("feather")) {
        started = session.feather_selection(&call, radius);
    } else if (action == QStringLiteral("grow")) {
        started = session.grow_selection(&call, radius);
    } else if (action == QStringLiteral("shrink")) {
        started = session.shrink_selection(&call, radius);
    } else {
        started = session.set_selection_from_image(&call, source_pixels, source_name);
    }
    call.step_running = started;
    if (!started && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The selection was not changed.")));
    }
}

void McpTools::select_shape(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only(
        {"image", "shape", "left", "top", "width", "height", "points", "feather", "combination"});
    const QString kind = arguments.string("shape", std::nullopt);
    const QString combination_name = arguments.string("combination", QStringLiteral("replace"));
    const double feather = arguments.number("feather", 0.0, 0.0, 5000.0);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const auto found =
        std::find_if(combinations.begin(), combinations.end(), [&](const auto& entry) {
            return combination_name == QLatin1String(entry.first);
        });
    if (found == combinations.end()) {
        refuse(call, QStringLiteral("combination must be replace, add, subtract or intersect, "
                                    "not \"%1\".")
                         .arg(combination_name));
        return;
    }
    if (feather > 0.0 && feather < 0.3) {
        refuse(call, QStringLiteral("feather must be 0 (sharp edges) or from 0.3 to 5000, not %1.")
                         .arg(feather));
        return;
    }
    SelectionShape shape;
    const double limit = largest_shape_coordinate;
    if (kind == QStringLiteral("rectangle") || kind == QStringLiteral("ellipse")) {
        if (arguments.has("points")) {
            refuse(call, QStringLiteral("points belongs to polygon; %1 takes left, top, width "
                                        "and height.")
                             .arg(kind));
            return;
        }
        const double left = arguments.number("left", std::nullopt, -limit, limit);
        const double top = arguments.number("top", std::nullopt, -limit, limit);
        const double width = arguments.number("width", std::nullopt, 0.0, limit);
        const double height = arguments.number("height", std::nullopt, 0.0, limit);
        if (!arguments.ok()) {
            refuse(call, arguments.error);
            return;
        }
        shape = kind == QStringLiteral("rectangle")
                    ? SelectionShape::rectangle(left, top, left + width, top + height)
                    : SelectionShape::ellipse(left, top, left + width, top + height);
    } else if (kind == QStringLiteral("polygon")) {
        for (const char* name : {"left", "top", "width", "height"}) {
            if (arguments.has(name)) {
                refuse(call, QStringLiteral("%1 belongs to rectangle and ellipse; polygon takes "
                                            "points.")
                                 .arg(QLatin1String(name)));
                return;
            }
        }
        const QJsonValue value = arguments.value("points");
        const QJsonArray list = value.toArray();
        if (!value.isArray() || list.size() < 3 || list.size() > most_shape_points) {
            refuse(call, QStringLiteral("points must be an array of 3 to %1 [x, y] pairs.")
                             .arg(most_shape_points));
            return;
        }
        std::vector<ShapePoint> points;
        points.reserve(static_cast<std::size_t>(list.size()));
        for (qsizetype i = 0; i < list.size(); ++i) {
            const QJsonArray pair = list[i].toArray();
            const bool numbers =
                list[i].isArray() && pair.size() == 2 && pair[0].isDouble() && pair[1].isDouble();
            const double x = numbers ? pair[0].toDouble() : 0.0;
            const double y = numbers ? pair[1].toDouble() : 0.0;
            if (!numbers || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > limit ||
                std::abs(y) > limit) {
                refuse(call, QStringLiteral("point %1 must be a pair [x, y] of numbers from "
                                            "-1e9 to 1e9, not %2.")
                                 .arg(i + 1)
                                 .arg(json_text(list[i])));
                return;
            }
            points.push_back(ShapePoint{x, y});
        }
        shape = SelectionShape::polygon(std::move(points));
    } else {
        refuse(
            call,
            QStringLiteral("shape must be rectangle, ellipse or polygon, not \"%1\".").arg(kind));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    // A polygon has at least three corners, so the plural always fits.
    const QString where = kind == QStringLiteral("polygon")
                              ? tr("%1 corners").arg(shape.points.size())
                              : tr("%1, %2 to %3, %4")
                                    .arg(shape.points[0].x)
                                    .arg(shape.points[0].y)
                                    .arg(shape.points[1].x)
                                    .arg(shape.points[1].y);
    const QString what = kind == QStringLiteral("rectangle") ? tr("a rectangle")
                         : kind == QStringLiteral("ellipse") ? tr("an ellipse")
                                                             : tr("a polygon");
    workspace_.log().info(
        tr("%1 selects %2 in %3 (%4; %5).")
            .arg(who(call.client), what, session.name(), where, combination_name));
    const int id = image->id;
    follow_steps(
        call, session,
        [&call, id, kind, guarded = QPointer<ImageSession>(&session)](const StepResult& result) {
            if (result.kind != StepResult::Kind::applied || guarded == nullptr) {
                call.finish(McpToolResult::failure(result.message));
                return;
            }
            call.finish(McpToolResult::data(
                result.message,
                QJsonObject{{QStringLiteral("image"), id},
                            {QStringLiteral("shape"), kind},
                            {QStringLiteral("message"), result.message},
                            {QStringLiteral("history_position"),
                             static_cast<qint64>(guarded->document().history_position())},
                            {QStringLiteral("selection"), selection_info(*guarded)}}));
        });
    call.step_running = session.select_shape(&call, shape, feather, found->second);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The selection was not changed.")));
    }
}

// --- History ------------------------------------------------------------------------------------

void McpTools::history(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const Document& document = session.document();
    workspace_.log().info(tr("%1 reads the history of %2.").arg(who(call.client), session.name()));
    QJsonArray steps;
    const std::span<const HistoryStep> history = document.history();
    for (std::size_t i = 0; i < history.size(); ++i) {
        const HistoryStep& step = history[i];
        QJsonObject entry{
            {QStringLiteral("number"), static_cast<qint64>(i + 1)},
            {QStringLiteral("description"), full_step_description(step)},
            {QStringLiteral("kind"), step_kind_name(step.kind)},
            {QStringLiteral("replayable"), step.replayable},
            {QStringLiteral("applied"), i < document.history_position()},
            {QStringLiteral("state"), location_name(document.state_info(i + 1).location)}};
        if (step.process) {
            entry.insert(QStringLiteral("process"), to_qstring(step.process->process));
            QJsonObject parameters;
            for (const ParameterAssignment& assignment : step.process->parameters) {
                parameters.insert(to_qstring(assignment.parameter),
                                  mcp_parameter_value(assignment.value));
            }
            entry.insert(QStringLiteral("parameters"), parameters);
        }
        steps.append(entry);
    }
    QJsonObject result{
        {QStringLiteral("image"), image->id},
        {QStringLiteral("start"), session.start_text()},
        {QStringLiteral("position"), static_cast<qint64>(document.history_position())},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("busy"), session.busy()}};
    if (const auto undo = session.undo_description()) {
        result.insert(QStringLiteral("undo"), *undo);
    } else if (const QString limit = session.undo_limit_text(); !limit.isEmpty()) {
        result.insert(QStringLiteral("undo_limit"), limit);
    }
    if (const auto redo = session.redo_description()) {
        result.insert(QStringLiteral("redo"), *redo);
    }
    call.finish(McpToolResult::data(QStringLiteral("%1 step(s), %2 applied.")
                                        .arg(steps.size())
                                        .arg(static_cast<qint64>(document.history_position())),
                                    result));
}

void McpTools::undo(Call& call) { move_in_history(call, true); }

void McpTools::redo(Call& call) { move_in_history(call, false); }

void McpTools::move_in_history(Call& call, bool back) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "count"});
    const auto count = static_cast<int>(arguments.integer("count", 1, 1, most_moves));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    workspace_.log().info((back ? tr("%1 undoes %n step(s) in %2.", nullptr, count)
                                : tr("%1 redoes %n step(s) in %2.", nullptr, count))
                              .arg(who(call.client), session.name()));
    // One move, directly to the state count steps away (ImageSession::move_to); if the history
    // has fewer steps, or that state cannot be restored any more, to the farthest state on the
    // way that can.
    const Document& document = session.document();
    const std::size_t position = document.history_position();
    const std::size_t there = back ? position : document.history().size() - position;
    std::size_t steps = std::min(static_cast<std::size_t>(count), there);
    while (steps > 0 && !document.can_move_to(back ? position - steps : position + steps)) {
        --steps;
    }
    // For the result only: in English (McpTools' own texts are the console's, translated).
    QString stopped;
    if (steps < static_cast<std::size_t>(count)) {
        if (steps == there) {
            stopped = (back ? QStringLiteral("There is nothing more to undo in %1.")
                            : QStringLiteral("There is nothing more to redo in %1."))
                          .arg(session.name());
        } else {
            const std::size_t back_or_forth = steps + 1;
            stopped =
                QStringLiteral("The state %1 %2 %3 in %4 cannot be restored any more: the "
                               "history dropped it to stay within its memory budget.")
                    .arg(back_or_forth)
                    .arg(back_or_forth == 1 ? QStringLiteral("step") : QStringLiteral("steps"))
                    .arg(back ? QStringLiteral("back") : QStringLiteral("forward"))
                    .arg(session.name());
        }
    }
    const QPointer<ImageSession> guarded(&session);
    const int id = image->id;
    const auto report = [&call, guarded, id](int done, const QString& message, bool failed,
                                             const QString& reason) {
        const QStringList messages = message.isEmpty() ? QStringList() : QStringList{message};
        QJsonObject moved{{QStringLiteral("image"), id},
                          {QStringLiteral("steps"), done},
                          {QStringLiteral("messages"), QJsonArray::fromStringList(messages)}};
        if (guarded != nullptr) {
            moved.insert(QStringLiteral("history_position"),
                         static_cast<qint64>(guarded->document().history_position()));
        }
        if (failed) {
            McpToolResult result = McpToolResult::failure(
                message.isEmpty() ? reason : message + QLatin1Char(' ') + reason);
            result.structured = moved;
            call.finish(std::move(result));
        } else {
            call.finish(McpToolResult::data(message, moved));
        }
    };
    follow_steps(
        call, session,
        [report, steps, stopped](const StepResult& result) {
            const bool moved = result.kind == StepResult::Kind::undone ||
                               result.kind == StepResult::Kind::redone ||
                               result.kind == StepResult::Kind::moved;
            if (!moved) {
                report(0, {}, true, result.message);
                return;
            }
            report(static_cast<int>(steps), result.message, !stopped.isEmpty(), stopped);
        },
        // A refusal fails the call.
        [report](const QString& reason) { report(0, {}, true, reason); });
    if (steps == 0) {
        // Nothing to move to: the session refuses with its own words, as Edit > Undo would.
        call.step_running = back ? session.undo(&call) : session.redo(&call);
    } else {
        call.step_running = session.move_to(&call, back ? position - steps : position + steps);
    }
    if (!call.step_running && !call.finished()) {
        report(0, {}, true, stopped);
    }
}

// --- Looking at images --------------------------------------------------------------------------

void McpTools::render_view(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "region", "max_size", "display_stretch", "selection"});
    const auto max_size =
        static_cast<int>(arguments.integer("max_size", default_render, 16, largest_render));
    // true, false, or "window": the display stretch of the image's window as it is.
    bool stretch = true;
    bool as_window = false;
    if (arguments.has("display_stretch")) {
        const QJsonValue value = arguments.value("display_stretch");
        if (value.isBool()) {
            stretch = value.toBool();
        } else if (value.isString() && value.toString() == QStringLiteral("window")) {
            as_window = true;
        } else {
            refuse(call, QStringLiteral("display_stretch must be true, false or \"window\"."));
            return;
        }
    }
    const QString selection_name = arguments.string("selection", QStringLiteral("none"));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    SelectionOverlay overlay = SelectionOverlay::hidden;
    if (selection_name == QStringLiteral("tint")) {
        overlay = SelectionOverlay::tint;
    } else if (selection_name == QStringLiteral("only")) {
        overlay = SelectionOverlay::selection_only;
    } else if (selection_name != QStringLiteral("none")) {
        refuse(call, QStringLiteral("selection must be none, tint or only, not \"%1\".")
                         .arg(selection_name));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const std::shared_ptr<const Image> pixels = session.image();
    const SelectionView selection = selection_view(session.document());
    if (overlay != SelectionOverlay::hidden && !selection.weights) {
        refuse(call, QStringLiteral("%1 has no selection to show; make one with "
                                    "make_selection.")
                         .arg(session.name()));
        return;
    }
    const auto width = static_cast<qint64>(pixels->width());
    const auto height = static_cast<qint64>(pixels->height());
    qint64 x = 0;
    qint64 y = 0;
    qint64 region_width = width;
    qint64 region_height = height;
    if (arguments.has("region")) {
        const QJsonValue region = arguments.value("region");
        if (!region.isObject()) {
            refuse(call, QStringLiteral("region must be an object with x, y, width and height."));
            return;
        }
        Arguments area(region.toObject());
        area.only({"x", "y", "width", "height"});
        x = area.integer("x", std::nullopt, 0, width - 1);
        y = area.integer("y", std::nullopt, 0, height - 1);
        region_width = area.integer("width", std::nullopt, 1, width);
        region_height = area.integer("height", std::nullopt, 1, height);
        if (area.ok() && (x + region_width > width || y + region_height > height)) {
            area.error = QStringLiteral("the region %1, %2, %3 x %4 reaches beyond the image "
                                        "(%5 x %6).")
                             .arg(x)
                             .arg(y)
                             .arg(region_width)
                             .arg(region_height)
                             .arg(width)
                             .arg(height);
        }
        if (!area.ok()) {
            refuse(call, QStringLiteral("region: ") + area.error);
            return;
        }
    }
    // Reduced to fit max_size, or enlarged by a whole factor for a small region.
    double scale =
        static_cast<double>(max_size) / static_cast<double>(std::max(region_width, region_height));
    if (scale >= 1.0) {
        scale = std::min(std::floor(scale), largest_enlargement);
    }
    const auto out_width =
        std::max<qint64>(1, std::llround(static_cast<double>(region_width) * scale));
    const auto out_height =
        std::max<qint64>(1, std::llround(static_cast<double>(region_height) * scale));

    // The channels of a colour image are stretched as the image's window takes them.
    std::vector<DisplayTransfer> transfers;
    if (as_window) {
        transfers = image->shown_transfers;
    } else if (stretch && session.statistics()) {
        transfers = suggest_display_transfers(
            *session.statistics(), DisplayStretchSettings{.link_channels = image->link_channels});
        transfers.resize(display_channel_count(*pixels));
    }
    workspace_.log().info(tr("%1 looks at %2 (a picture of %3 × %4 pixels).")
                              .arg(who(call.client), session.name())
                              .arg(out_width)
                              .arg(out_height));
    struct Rendered {
        QByteArray png;
    };
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    const DisplayView view{
        .left = static_cast<double>(x), .top = static_cast<double>(y), .scale = scale};
    QJsonArray transfers_json;
    for (const DisplayTransfer& transfer : transfers) {
        transfers_json.append(QJsonObject{{QStringLiteral("black"), transfer.black},
                                          {QStringLiteral("midtone"), transfer.midtone},
                                          {QStringLiteral("white"), transfer.white}});
    }
    const QJsonObject described{
        {QStringLiteral("image"), image->id},
        {QStringLiteral("region"), QJsonObject{{QStringLiteral("x"), x},
                                               {QStringLiteral("y"), y},
                                               {QStringLiteral("width"), region_width},
                                               {QStringLiteral("height"), region_height}}},
        {QStringLiteral("width"), out_width},
        {QStringLiteral("height"), out_height},
        {QStringLiteral("scale"), scale},
        {QStringLiteral("display_stretch"),
         as_window ? QJsonValue(QStringLiteral("window")) : QJsonValue(stretch)},
        {QStringLiteral("linked_channels"), image->link_channels},
        {QStringLiteral("transfers"), transfers_json},
        {QStringLiteral("selection"), selection_name}};
    run_in_background<Rendered>(
        workspace_.pool(), &call,
        [pixels, view, transfers, out_width, out_height, cancel, overlay,
         selection](const std::function<void(double)>& /*progress*/) {
            QImage frame(static_cast<int>(out_width), static_cast<int>(out_height),
                         QImage::Format_RGB32);
            auto* bits = reinterpret_cast<std::uint32_t*>(frame.bits());
            const auto stride =
                static_cast<std::size_t>(frame.bytesPerLine()) / sizeof(std::uint32_t);
            ExecutionContext context;
            context.cancel = cancel.get();
            render_display(*pixels, view, transfers,
                           DisplayBuffer{.pixels = std::span(
                                             bits, stride * static_cast<std::size_t>(out_height)),
                                         .width = static_cast<std::size_t>(out_width),
                                         .height = static_cast<std::size_t>(out_height),
                                         .stride = stride},
                           0xFF000000U, context);
            if (overlay != SelectionOverlay::hidden) {
                // As an image window shows it (selection_overlay.h), with the first tint.
                QImage samples(frame.size(), QImage::Format_RGB32);
                auto* sample_bits = reinterpret_cast<std::uint32_t*>(samples.bits());
                render_display(
                    *selection.weights, view, {},
                    DisplayBuffer{.pixels = std::span(
                                      sample_bits, stride * static_cast<std::size_t>(out_height)),
                                  .width = static_cast<std::size_t>(out_width),
                                  .height = static_cast<std::size_t>(out_height),
                                  .stride = stride},
                    selection_outside_marker, context);
                compose_selection_overlay(frame, samples, selection.inverted, overlay,
                                          QColor::fromRgb(selection_tint_choices[0].colour));
            }
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (!frame.save(&buffer, "PNG")) {
                throw ProcessError("the picture could not be encoded as PNG");
            }
            return Rendered{std::move(png)};
        },
        [&call, described](Outcome<Rendered> outcome) {
            const SourceTexts english;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(
                    McpToolResult::failure(failure->kind == Failure::Kind::cancelled
                                               ? QStringLiteral("The picture was cancelled.")
                                               : QStringLiteral("The picture could not be made: %1")
                                                     .arg(failure->message)));
                return;
            }
            const QByteArray& png = std::get<Rendered>(outcome).png;
            if (png.size() > largest_png) {
                call.finish(McpToolResult::failure(
                    QStringLiteral("The picture would take %1 MB, more than %2 MB; ask for a "
                                   "smaller max_size or region.")
                        .arg(static_cast<double>(png.size()) / 1e6, 0, 'f', 1)
                        .arg(static_cast<double>(largest_png) / 1e6, 0, 'f', 1)));
                return;
            }
            McpToolResult result;
            result.content.append(
                QJsonObject{{QStringLiteral("type"), QStringLiteral("image")},
                            {QStringLiteral("data"), QString::fromLatin1(png.toBase64())},
                            {QStringLiteral("mimeType"), QStringLiteral("image/png")}});
            QJsonObject structured = described;
            structured.insert(QStringLiteral("png_bytes"), static_cast<qint64>(png.size()));
            result.content.append(QJsonObject{
                {QStringLiteral("type"), QStringLiteral("text")},
                {QStringLiteral("text"),
                 QStringLiteral("PNG of %1 x %2 pixels.\n")
                         .arg(structured.value(QStringLiteral("width")).toInteger())
                         .arg(structured.value(QStringLiteral("height")).toInteger()) +
                     QString::fromUtf8(QJsonDocument(structured).toJson(QJsonDocument::Compact))}});
            result.structured = structured;
            call.finish(std::move(result));
        });
}

namespace {

/// The samples of a profile as rows: [distance, x, y, count, value per channel...].
QJsonArray profile_rows(const LineProfile& profile) {
    QJsonArray rows;
    for (const ProfileSample& sample : profile.samples) {
        QJsonArray row{sample.distance, sample.point.x, sample.point.y,
                       static_cast<qint64>(sample.count)};
        for (const double value : sample.values) {
            row.append(mcp_number(value));
        }
        rows.append(row);
    }
    return rows;
}

/// A profile with the line it was taken along, for the result.
QJsonObject profile_json(const LineProfile& profile, std::span<const ProfilePoint> path) {
    QJsonArray points;
    for (const ProfilePoint& point : path) {
        points.append(QJsonArray{point.x, point.y});
    }
    return QJsonObject{{QStringLiteral("points"), points},
                       {QStringLiteral("length"), profile.length},
                       {QStringLiteral("spacing"), profile.spacing},
                       {QStringLiteral("across"), static_cast<qint64>(profile.across)},
                       {QStringLiteral("count"), static_cast<qint64>(profile.samples.size())},
                       {QStringLiteral("samples"), profile_rows(profile)}};
}

} // namespace

void McpTools::line_profile(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "points", "width", "spacing", "most_samples", "selection", "cross_at",
                    "cross_length"});
    LineProfileOptions options;
    options.width = arguments.number("width", 1.0, smallest_profile_step, profile_width_maximum);
    options.spacing =
        arguments.number("spacing", 1.0, smallest_profile_step, largest_profile_length);
    options.most_samples = static_cast<std::size_t>(arguments.integer(
        "most_samples", default_profile_samples, 2, static_cast<qint64>(profile_samples_maximum)));
    const bool cross = arguments.has("cross_at");
    const double cross_at =
        cross ? arguments.number("cross_at", std::nullopt, 0.0, largest_cross_at) : 0.0;
    const double cross_length = arguments.number("cross_length", default_cross_length,
                                                 smallest_profile_step, largest_profile_length);
    if (arguments.ok() && !cross && arguments.has("cross_length")) {
        arguments.error = QStringLiteral("cross_length belongs to cross_at.");
    }
    std::vector<ProfilePoint> path;
    if (arguments.ok()) {
        const QJsonValue given = arguments.value("points");
        const QJsonArray list = given.toArray();
        if (!given.isArray() || list.size() < 2 ||
            list.size() > static_cast<qsizetype>(profile_points_maximum)) {
            arguments.error = QStringLiteral("points must be a list of 2 to %1 points, each "
                                             "[x, y].")
                                  .arg(profile_points_maximum);
        }
        for (const QJsonValue& each : list) {
            const QJsonArray pair = each.toArray();
            if (!arguments.ok()) {
                break;
            }
            if (!each.isArray() || pair.size() != 2 || !pair.at(0).isDouble() ||
                !pair.at(1).isDouble()) {
                arguments.error =
                    QStringLiteral("points: %1 is no point [x, y].").arg(json_text(each));
                break;
            }
            path.push_back(ProfilePoint{pair.at(0).toDouble(), pair.at(1).toDouble()});
        }
    }
    const bool selection = arguments.boolean("selection", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const Document& document = session.document();
    const std::shared_ptr<const Image> pixels = session.image();
    if (pixels == nullptr || pixels->width() != document.width() ||
        pixels->height() != document.height()) {
        refuse(call, QStringLiteral("%1 is shown reduced; try again once its full image is "
                                    "ready.")
                         .arg(session.name()));
        return;
    }
    // Kept while the profile is taken: options.selection points into it.
    const SelectionView view = selection ? selection_view(document) : SelectionView{};
    QJsonValue selected(QJsonValue::Null);
    if (selection) {
        if (!view.weights) {
            refuse(call, QStringLiteral("the image has no selection."));
            return;
        }
        if (!view.enabled) {
            refuse(call, QStringLiteral("the image's selection is switched off."));
            return;
        }
        options.selection = view.weights.get();
        options.selection_inverted = view.inverted;
        selected = selection_info(session);
    }
    LineProfile along;
    std::optional<LineProfile> across;
    std::array<ProfilePoint, 2> cross_points{};
    try {
        along = starbench::line_profile(*pixels, path, options);
        if (cross) {
            if (cross_at > along.length) {
                refuse(call, QStringLiteral("cross_at %1 lies beyond the end of the path, which "
                                            "is %2 pixels long.")
                                 .arg(cross_at)
                                 .arg(along.length, 0, 'f', 2));
                return;
            }
            cross_points = cross_line(path, cross_at, cross_length);
            across = starbench::line_profile(*pixels, cross_points, options);
        }
    } catch (const std::exception& error) {
        refuse(call, QString::fromStdString(error.what()));
        return;
    }
    workspace_.log().info(tr("%1 reads a profile of %2.").arg(who(call.client), session.name()));
    QJsonObject result = profile_json(along, path);
    result.insert(QStringLiteral("image"), image->id);
    result.insert(QStringLiteral("width"), options.width);
    result.insert(QStringLiteral("channels"), static_cast<qint64>(pixels->channels()));
    result.insert(QStringLiteral("columns"),
                  QJsonArray{QStringLiteral("distance"), QStringLiteral("x"), QStringLiteral("y"),
                             QStringLiteral("count"), QStringLiteral("values")});
    result.insert(QStringLiteral("selection"), selected);
    QString text =
        QStringLiteral("Profile of %1 along %2 points, %3 pixels long: %4 samples %5 pixels "
                       "apart, each the mean of up to %6 point(s) across a width of %7 pixels.")
            .arg(session.name())
            .arg(path.size())
            .arg(along.length, 0, 'f', 2)
            .arg(along.samples.size())
            .arg(along.spacing, 0, 'g', 4)
            .arg(along.across)
            .arg(options.width, 0, 'g', 4);
    if (across) {
        QJsonObject crossing = profile_json(*across, cross_points);
        crossing.insert(QStringLiteral("at"), cross_at);
        result.insert(QStringLiteral("cross"), crossing);
        text += QStringLiteral(" Cross profile at %1 pixels along it: %2 samples over %3 pixels, "
                               "from the left of the path to its right.")
                    .arg(cross_at, 0, 'g', 6)
                    .arg(across->samples.size())
                    .arg(across->length, 0, 'g', 4);
    }
    call.finish(McpToolResult::data(text, result));
}

void McpTools::get_sample_values(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "x", "y", "width", "height"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const std::shared_ptr<const Image> pixels = session.image();
    const auto width = static_cast<qint64>(pixels->width());
    const auto height = static_cast<qint64>(pixels->height());
    const qint64 x = arguments.integer("x", std::nullopt, 0, width - 1);
    const qint64 y = arguments.integer("y", std::nullopt, 0, height - 1);
    const qint64 columns = arguments.integer("width", 1, 1, largest_sample_region);
    const qint64 rows = arguments.integer("height", 1, 1, largest_sample_region);
    if (arguments.ok() && (x + columns > width || y + rows > height)) {
        arguments.error = QStringLiteral("the region %1, %2, %3 x %4 reaches beyond the image "
                                         "(%5 x %6).")
                              .arg(x)
                              .arg(y)
                              .arg(columns)
                              .arg(rows)
                              .arg(width)
                              .arg(height);
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    workspace_.log().info(tr("%1 reads sample values of %2 at %3, %4.")
                              .arg(who(call.client), session.name())
                              .arg(x)
                              .arg(y));
    QJsonArray channels;
    for (std::size_t c = 0; c < pixels->channels(); ++c) {
        QJsonArray channel;
        for (qint64 row = y; row < y + rows; ++row) {
            QJsonArray line;
            for (qint64 column = x; column < x + columns; ++column) {
                line.append(mcp_number(static_cast<double>(pixels->at(
                    static_cast<std::size_t>(column), static_cast<std::size_t>(row), c))));
            }
            channel.append(line);
        }
        channels.append(channel);
    }
    call.finish(
        McpToolResult::data(QStringLiteral("Samples of image %1 from (%2, %3), %4 x %5 pixels.")
                                .arg(image->id)
                                .arg(x)
                                .arg(y)
                                .arg(columns)
                                .arg(rows),
                            QJsonObject{{QStringLiteral("image"), image->id},
                                        {QStringLiteral("x"), x},
                                        {QStringLiteral("y"), y},
                                        {QStringLiteral("width"), columns},
                                        {QStringLiteral("height"), rows},
                                        {QStringLiteral("values"), channels}}));
}

// --- Layers -------------------------------------------------------------------------------------

QJsonObject McpTools::layers_info(int id, const ImageSession& session) {
    const Document& document = session.document();
    const LayerId active = document.active_layer();
    QJsonArray layers;
    for (std::size_t position = document.layer_count(); position-- > 0;) {
        const Layer& layer = document.layer_at(position);
        const bool adjustment = layer.kind() == LayerKind::adjustment;
        const bool group = layer.kind() == LayerKind::group;
        QJsonObject entry{
            {QStringLiteral("id"), static_cast<qint64>(layer.id())},
            {QStringLiteral("name"), to_qstring(layer.name())},
            {QStringLiteral("kind"), adjustment ? QStringLiteral("adjustment")
                                     : group    ? QStringLiteral("group")
                                                : QStringLiteral("pixel")},
            {QStringLiteral("position"), static_cast<qint64>(position)},
            {QStringLiteral("parent"), static_cast<qint64>(layer.parent())},
            {QStringLiteral("depth"), static_cast<qint64>(group_depth(document, layer.id()))},
            {QStringLiteral("index"), static_cast<qint64>(index_in_group(document, layer.id()))},
            {QStringLiteral("visible"), layer.visible()},
            {QStringLiteral("mask_enabled"), layer.mask_enabled()},
            {QStringLiteral("opacity"), layer.opacity()},
            {QStringLiteral("blend_mode"), to_qstring(blend_mode_identifier(layer.blend_mode()))},
            {QStringLiteral("clipped"), layer.clipped()},
            {QStringLiteral("mask"), layer.mask() != nullptr},
            {QStringLiteral("active"), layer.id() == active}};
        if (const std::optional<LayerId> base = document.clip_base(layer.id())) {
            entry.insert(QStringLiteral("base"), static_cast<qint64>(*base));
        }
        if (group) {
            entry.insert(QStringLiteral("layers"),
                         static_cast<qint64>(document.children(layer.id()).size()));
        }
        if (adjustment && layer.process() != nullptr) {
            entry.insert(QStringLiteral("process"),
                         to_qstring(layer.process()->declaration().identifier));
            if (layer.parameters()) {
                entry.insert(QStringLiteral("parameters"),
                             mcp_parameter_values(*layer.parameters()));
            }
        }
        layers.append(entry);
    }
    QJsonObject info{{QStringLiteral("image"), id},
                     {QStringLiteral("layers"), layers},
                     {QStringLiteral("active_layer"), static_cast<qint64>(active)},
                     {QStringLiteral("mask_selected"), document.mask_selected()}};
    if (target_name(document)) {
        const Target target = document.target();
        info.insert(QStringLiteral("target"),
                    QJsonObject{{QStringLiteral("layer"), static_cast<qint64>(target.layer)},
                                {QStringLiteral("part"), target.part == TargetPart::mask
                                                             ? QStringLiteral("mask")
                                                             : QStringLiteral("pixels")}});
    } else {
        info.insert(QStringLiteral("target"), QJsonValue::Null);
        info.insert(QStringLiteral("no_target"), no_target_reason(document));
    }
    return info;
}

void McpTools::follow_layer_step(Call& call, int id, ImageSession& session, const QString& action,
                                 const QJsonObject& extra) {
    follow_steps(
        call, session,
        [&call, id, action, extra,
         guarded = QPointer<ImageSession>(&session)](const StepResult& result) {
            if (result.kind != StepResult::Kind::applied || guarded == nullptr) {
                call.finish(McpToolResult::failure(result.message));
                return;
            }
            QJsonObject changed = layers_info(id, *guarded);
            changed.insert(QStringLiteral("action"), action);
            for (auto it = extra.begin(); it != extra.end(); ++it) {
                changed.insert(it.key(), it.value());
            }
            changed.insert(QStringLiteral("message"), result.message);
            if (result.layer) {
                changed.insert(QStringLiteral("layer"), static_cast<qint64>(*result.layer));
            }
            changed.insert(QStringLiteral("history_position"),
                           static_cast<qint64>(guarded->document().history_position()));
            // A layer of Pixel Math whose result leaves 0 to 1.
            if (const QJsonObject range = sample_range_json(result.findings); !range.isEmpty()) {
                changed.insert(QStringLiteral("sample_range"), range);
            }
            call.finish(McpToolResult::data(result.message, changed));
        });
}

void McpTools::list_layers(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    workspace_.log().info(tr("%1 lists the layers of %2.").arg(who(call.client), session.name()));
    call.finish(McpToolResult::data(QStringLiteral("%1 has %2 layer(s).")
                                        .arg(session.name())
                                        .arg(static_cast<qint64>(session.document().layer_count())),
                                    layers_info(image->id, session)));
}

void McpTools::add_adjustment_layer(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "process", "parameters", "name", "clipped"});
    const QString identifier = arguments.string("process", std::nullopt);
    const QString name = arguments.string("name", QString());
    const bool clipped = arguments.boolean("clipped", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const Process* process = find_process(identifier.toStdString());
    if (process == nullptr) {
        refuse(call, QStringLiteral("There is no process \"%1\"; list_processes lists them.")
                         .arg(identifier));
        return;
    }
    if (!suits_adjustment_layer(process->declaration())) {
        refuse(call, QStringLiteral("%1 cannot be an adjustment layer: only processes that keep "
                                    "the image size, do not make a selection and run in "
                                    "Starbench itself can.")
                         .arg(identifier));
        return;
    }
    auto checked = mcp_parameters_from(*process, arguments.value("parameters"));
    if (const auto* problem = std::get_if<QString>(&checked)) {
        refuse(call, QStringLiteral("The adjustment layer was not added: %1").arg(*problem));
        return;
    }
    const ParameterSet parameters = std::get<ParameterSet>(std::move(checked));
    ImageSession& session = *image->session;
    workspace_.log().info(
        tr("%1 adds an adjustment layer of %2 to %3.")
            .arg(who(call.client), to_qstring(process->declaration().label), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("add_adjustment_layer"));
    call.step_running = session.add_adjustment_layer(&call, *process, parameters, name, clipped);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The adjustment layer was not added.")));
    }
}

void McpTools::add_group(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "name", "layer"});
    const QString name = arguments.string("name", QString());
    // A layer's id is 1 or more, as the schema says; without one, an empty group.
    const qint64 layer_number =
        arguments.has("layer") ? arguments.integer("layer", std::nullopt, 1, (qint64{1} << 53)) : 0;
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const auto layer = static_cast<LayerId>(layer_number);
    if (layer != LayerId{} && !session.document().contains(layer)) {
        refuse(call, QStringLiteral("%1 has no layer %2 (list_layers).")
                         .arg(session.name())
                         .arg(layer_number));
        return;
    }
    workspace_.log().info(tr("%1 adds a group to %2.").arg(who(call.client), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("add_group"));
    call.step_running = layer != LayerId{} ? session.group_layer(&call, layer, name)
                                           : session.add_group(&call, name);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The group was not added.")));
    }
}

void McpTools::add_layer_from_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "source", "name", "blend_mode", "opacity", "clipped"});
    const QString name = arguments.string("name", QString());
    const QString blend_name = arguments.string("blend_mode", QStringLiteral("normal"));
    const double opacity = arguments.number("opacity", 1.0, 0.0, 1.0);
    const bool clipped = arguments.boolean("clipped", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<BlendMode> blend = find_blend_mode(blend_name.toStdString());
    if (!blend) {
        refuse(call, QStringLiteral("blend_mode must be one of %1, not \"%2\".")
                         .arg(blend_modes().join(QStringLiteral(", ")), blend_name));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    auto source =
        find_image(call.arguments.value(QStringLiteral("source")), "source", workspace_.images());
    if (auto* why = std::get_if<QString>(&source)) {
        refuse(call, QStringLiteral("No layer can be taken from it: %1").arg(*why));
        return;
    }
    const ImageSession& from = *std::get<McpImage>(source).session;
    ImageSession& session = *image->session;
    workspace_.log().info(
        tr("%1 adds a layer from %2 to %3.").arg(who(call.client), from.name(), session.name()));
    // The source has the image's size or is refused, so there is no placement to report; only
    // the conversion of colour into grey changes what the layer holds.
    QJsonObject extra;
    if (const std::shared_ptr<const Image>& picture = from.image()) {
        extra.insert(QStringLiteral("as_grey"),
                     !layer_from_image_conversion(session.document(), *picture).isEmpty());
    }
    follow_layer_step(call, image->id, session, QStringLiteral("add_layer_from_image"), extra);
    call.step_running =
        session.add_layer_from_image(&call, from.image(), from.document().metadata(), from.name(),
                                     name, *blend, opacity, clipped);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The layer was not added.")));
    }
}

void McpTools::set_mask_from_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "source", "layer"});
    const std::optional<qint64> layer_number =
        arguments.has("layer")
            ? std::optional<qint64>(arguments.integer("layer", std::nullopt, 1, (qint64{1} << 53)))
            : std::nullopt;
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    auto source =
        find_image(call.arguments.value(QStringLiteral("source")), "source", workspace_.images());
    if (auto* why = std::get_if<QString>(&source)) {
        refuse(call, QStringLiteral("No mask can be taken from it: %1").arg(*why));
        return;
    }
    const ImageSession& from = *std::get<McpImage>(source).session;
    ImageSession& session = *image->session;
    const LayerId layer =
        layer_number ? static_cast<LayerId>(*layer_number) : session.document().active_layer();
    if (!session.document().contains(layer)) {
        refuse(call, QStringLiteral("%1 has no layer %2 (list_layers).")
                         .arg(session.name())
                         .arg(static_cast<qint64>(layer)));
        return;
    }
    workspace_.log().info(
        tr("%1 makes a mask from %2 in %3.").arg(who(call.client), from.name(), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("set_mask_from_image"));
    call.step_running = session.set_mask_from_image(&call, layer, from.image(), from.name());
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The mask was not set.")));
    }
}

void McpTools::change_layer(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "layer", "action", "mask", "opacity", "blend_mode", "name", "index",
                    "parent", "parameters"});
    const qint64 layer_number = arguments.integer("layer", std::nullopt, 1, (qint64{1} << 53));
    const QString action = arguments.string("action", std::nullopt);
    if (arguments.ok() && !layer_actions().contains(action)) {
        refuse(call, QStringLiteral("action must be one of %1, not \"%2\".")
                         .arg(layer_actions().join(QStringLiteral(", ")), action));
        return;
    }
    // Each argument belongs to one action.
    const std::array<std::pair<const char*, const char*>, 7> owners{
        {{"mask", "set_active"},
         {"opacity", "set_opacity"},
         {"blend_mode", "set_blend_mode"},
         {"name", "rename"},
         {"index", "move"},
         {"parent", "move"},
         {"parameters", "set_parameters"}}};
    for (const auto& [argument, owner] : owners) {
        if (arguments.ok() && arguments.has(argument) && action != QLatin1String(owner)) {
            refuse(call, QStringLiteral("%1 belongs to the action %2.")
                             .arg(QLatin1String(argument), QLatin1String(owner)));
            return;
        }
    }
    const bool mask = arguments.boolean("mask", false);
    const double opacity = action == QStringLiteral("set_opacity")
                               ? arguments.number("opacity", std::nullopt, 0.0, 1.0)
                               : 0.0;
    const QString blend_name = action == QStringLiteral("set_blend_mode")
                                   ? arguments.string("blend_mode", std::nullopt)
                                   : QString();
    const std::optional<BlendMode> blend = find_blend_mode(blend_name.toStdString());
    if (arguments.ok() && action == QStringLiteral("set_blend_mode") && !blend) {
        refuse(call, QStringLiteral("blend_mode must be one of %1, not \"%2\".")
                         .arg(blend_modes().join(QStringLiteral(", ")), blend_name));
        return;
    }
    const QString name =
        action == QStringLiteral("rename") ? arguments.string("name", std::nullopt) : QString();
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    const auto layer = static_cast<LayerId>(layer_number);
    if (!document.contains(layer)) {
        QStringList ids;
        for (const LayerId id : document.layer_ids()) {
            ids << QString::number(static_cast<qint64>(id));
        }
        refuse(call, QStringLiteral("%1 has no layer %2; its layers are %3 (list_layers).")
                         .arg(session.name())
                         .arg(layer_number)
                         .arg(ids.join(QStringLiteral(", "))));
        return;
    }
    std::size_t index = 0;
    LayerId parent = document.layer(layer).parent();
    if (action == QStringLiteral("move")) {
        parent = static_cast<LayerId>(
            arguments.integer("parent", static_cast<qint64>(parent), 0, (qint64{1} << 53)));
        if (arguments.ok() && parent != LayerId{} &&
            (!document.contains(parent) || document.layer(parent).kind() != LayerKind::group)) {
            refuse(call, QStringLiteral("parent must be the id of a group of %1 (list_layers), "
                                        "or 0 for the top level.")
                             .arg(session.name()));
            return;
        }
        index = static_cast<std::size_t>(arguments.integer(
            "index", std::nullopt, 0, static_cast<qint64>(document.layer_count())));
    }
    std::optional<ParameterSet> parameters;
    if (action == QStringLiteral("set_parameters")) {
        const Layer& adjustment = document.layer(layer);
        if (adjustment.kind() != LayerKind::adjustment || adjustment.process() == nullptr) {
            refuse(call, QStringLiteral("Layer %1 is a pixel layer; only adjustment layers have "
                                        "parameters.")
                             .arg(layer_number));
            return;
        }
        // The values given over those stored in the layer.
        QJsonObject values = adjustment.parameters()
                                 ? mcp_parameter_values(*adjustment.parameters())
                                 : QJsonObject();
        const QJsonValue given = arguments.value("parameters");
        if (!given.isObject()) {
            refuse(call, QStringLiteral("parameters must be an object of values by parameter "
                                        "identifier."));
            return;
        }
        const QJsonObject object = given.toObject();
        for (auto entry = object.begin(); entry != object.end(); ++entry) {
            values.insert(entry.key(), entry.value());
        }
        auto checked = mcp_parameters_from(*adjustment.process(), values);
        if (const auto* problem = std::get_if<QString>(&checked)) {
            refuse(call, QStringLiteral("The parameters were not changed: %1").arg(*problem));
            return;
        }
        parameters = std::get<ParameterSet>(std::move(checked));
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    workspace_.log().info(tr("%1 changes the layer “%2” of %3: %4.")
                              .arg(who(call.client), to_qstring(document.layer(layer).name()),
                                   session.name(), action));
    const int id = image->id;
    follow_layer_step(call, id, session, action);
    bool started = false;
    if (action == QStringLiteral("set_active")) {
        // Not a step: the call ends at once.
        if (session.set_active_layer(&call, layer, mask) && !call.finished()) {
            QJsonObject chosen = layers_info(id, session);
            chosen.insert(QStringLiteral("action"), action);
            chosen.insert(QStringLiteral("layer"), layer_number);
            call.finish(McpToolResult::data(
                mask
                    ? QStringLiteral("Processes act on the mask of layer %1 now.").arg(layer_number)
                    : QStringLiteral("Layer %1 is the active layer now.").arg(layer_number),
                chosen));
        }
        return;
    }
    if (action == QStringLiteral("show") || action == QStringLiteral("hide")) {
        started = session.set_layer_visible(&call, layer, action == QStringLiteral("show"));
    } else if (action == QStringLiteral("disable_mask") ||
               action == QStringLiteral("enable_mask")) {
        started =
            session.set_layer_mask_enabled(&call, layer, action == QStringLiteral("enable_mask"));
    } else if (action == QStringLiteral("set_opacity")) {
        started = session.set_layer_opacity(&call, layer, opacity);
    } else if (action == QStringLiteral("set_blend_mode")) {
        started = session.set_layer_blend_mode(&call, layer, *blend);
    } else if (action == QStringLiteral("rename")) {
        started = session.rename_layer(&call, layer, name);
    } else if (action == QStringLiteral("move")) {
        started = session.move_layer(&call, layer, parent, index);
    } else if (action == QStringLiteral("remove")) {
        started = session.remove_layer(&call, layer);
    } else if (action == QStringLiteral("duplicate")) {
        started = session.duplicate_layer(&call, layer);
    } else if (action == QStringLiteral("add_mask_from_selection") ||
               action == QStringLiteral("add_mask_showing_all")) {
        started = session.add_layer_mask(&call, layer,
                                         action == QStringLiteral("add_mask_from_selection"));
    } else if (action == QStringLiteral("invert_mask")) {
        started = session.invert_layer_mask(&call, layer);
    } else if (action == QStringLiteral("remove_mask")) {
        started = session.remove_layer_mask(&call, layer);
    } else if (action == QStringLiteral("flatten")) {
        started = session.flatten_adjustment_layer(&call, layer);
    } else if (action == QStringLiteral("merge_down")) {
        started = session.merge_down(&call, layer);
    } else if (action == QStringLiteral("ungroup")) {
        started = session.ungroup(&call, layer);
    } else if (action == QStringLiteral("merge_group")) {
        started = session.merge_group(&call, layer);
    } else if (action == QStringLiteral("clip") || action == QStringLiteral("release")) {
        started = session.set_layer_clipped(&call, layer, action == QStringLiteral("clip"));
    } else if (parameters) {
        started = session.set_adjustment_parameters(&call, layer, *parameters);
    }
    call.step_running = started;
    if (!started && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The layer was not changed.")));
    }
}

void McpTools::flatten_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    workspace_.log().info(tr("%1 flattens %2.").arg(who(call.client), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("flatten_image"));
    call.step_running = session.flatten_image(&call);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The image was not flattened.")));
    }
}

void McpTools::selection_as_image(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    if (!image->session->document().selection()) {
        refuse(call, QStringLiteral("%1 has no selection to open as an image; make one first "
                                    "(make_selection, select_shape).")
                         .arg(image->session->name()));
        return;
    }
    make_mask_image(call, *image, nullptr, nullptr);
}

void McpTools::make_mask_image(Call& call, const McpImage& image, const Process* process,
                               const ParameterSet* parameters) {
    const QString source = image.session->name();
    workspace_.log().info(
        process != nullptr
            ? tr("%1 makes a mask image of %2 with %3.")
                  .arg(who(call.client), source, to_qstring(process->declaration().label))
            : tr("%1 opens the selection of %2 as an image.").arg(who(call.client), source));
    const QPointer<Call> guarded(&call);
    workspace_.new_mask_image(
        image.id, process, parameters,
        [this, guarded, source](std::optional<int> made, const QString& problem) {
            const SourceTexts english;
            if (guarded == nullptr || guarded->finished()) {
                return;
            }
            for (const McpImage& open : workspace_.images()) {
                if (made && open.id == *made) {
                    guarded->finish(McpToolResult::data(
                        with_opened_text(QStringLiteral("Made a mask image of %1.").arg(source),
                                         {open}),
                        with_opened_images(image_info(open), {open})));
                    return;
                }
            }
            guarded->finish(McpToolResult::failure(
                problem.isEmpty() ? QStringLiteral("No mask image was made.") : problem));
        });
}

void McpTools::combine_channels(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"images", "filters", "preset", "weights", "colours", "space", "lightness",
                    "lightness_strength", "name"});
    const QString preset_name = arguments.string("preset", QString());
    const QString space_name = arguments.string("space", QStringLiteral("rgb"));
    const double strength =
        arguments.number("lightness_strength", lightness_strength_default,
                         lightness_strength_minimum, lightness_strength_maximum);
    const QString name = arguments.string("name", QString());
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (arguments.has("name")) {
        if (const QString problem = new_image_name_problem(name); !problem.isEmpty()) {
            refuse(call, problem);
            return;
        }
    }
    const int mixes = static_cast<int>(arguments.has("preset")) +
                      static_cast<int>(arguments.has("weights")) +
                      static_cast<int>(arguments.has("colours"));
    if (mixes > 1) {
        refuse(call, QStringLiteral("Give one of preset, weights and colours: each states the "
                                    "whole mix."));
        return;
    }
    const std::optional<ColourSpace> space = colour_space_from_identifier(space_name.toStdString());
    if (!space) {
        QStringList known;
        for (const ColourSpaceInfo& info : colour_spaces()) {
            known << QString::fromLatin1(info.identifier.data(),
                                         static_cast<qsizetype>(info.identifier.size()));
        }
        refuse(call, QStringLiteral("space must be one of %1, not \"%2\".")
                         .arg(known.join(QStringLiteral(", ")), space_name));
        return;
    }
    if (*space != ColourSpace::rgb && mixes > 0) {
        refuse(call, QStringLiteral("Weights, colours and presets mix in RGB only: in another "
                                    "space each image is one component, in order."));
        return;
    }
    const QJsonValue given = arguments.value("images");
    if (!given.isArray() || given.toArray().isEmpty()) {
        refuse(call, QStringLiteral("\"images\" must be a list of one or more open one-channel "
                                    "images."));
        return;
    }
    // The images as the window takes them: the composite with the document's header.
    ChannelCombination combination;
    std::vector<ChannelFilter> filters;
    const std::vector<McpImage> open = workspace_.images();
    const auto source_of = [&](const QJsonValue& value, const char* argument,
                               const McpImage*& found_image) -> QString {
        auto found = find_image(value, argument, open);
        if (auto* why = std::get_if<QString>(&found)) {
            return *why;
        }
        const McpImage& image = std::get<McpImage>(found);
        for (const McpImage& candidate : open) {
            if (candidate.id == image.id) {
                found_image = &candidate;
            }
        }
        const std::shared_ptr<const Image> pixels = image.session->image();
        const Document& document = image.session->document();
        if (pixels == nullptr || pixels->width() != document.width() ||
            pixels->height() != document.height()) {
            return QStringLiteral("%1 is shown reduced; try again once its full image is ready.")
                .arg(image.session->name());
        }
        if (pixels->channels() != 1) {
            return QStringLiteral("%1 has %2 channels; combine_channels combines one-channel "
                                  "images.")
                .arg(image.session->name())
                .arg(pixels->channels());
        }
        return {};
    };
    for (const QJsonValue& each : given.toArray()) {
        const McpImage* image = nullptr;
        if (const QString why = source_of(each, "images", image); !why.isEmpty()) {
            refuse(call, why);
            return;
        }
        if (combination.names.contains(image->session->name())) {
            refuse(call,
                   QStringLiteral("%1 is named twice in \"images\".").arg(image->session->name()));
            return;
        }
        combination.images.push_back(image->session->image());
        const ImageMetadata& metadata = image->session->document().metadata();
        combination.headers.push_back(std::make_shared<const ImageMetadata>(metadata));
        combination.names << image->session->name();
        // As the window guesses it: from the header, else from the name.
        filters.push_back(header_channel_filter(metadata).value_or(
            filter_in_name(image->session->name()).value_or(ChannelFilter::other)));
    }
    const std::size_t count = combination.images.size();
    if (arguments.has("filters")) {
        const QJsonValue list = arguments.value("filters");
        if (!list.isArray() || static_cast<std::size_t>(list.toArray().size()) != count) {
            refuse(call,
                   QStringLiteral("\"filters\" must hold one filter per image (%1).").arg(count));
            return;
        }
        QStringList known;
        for (const ChannelFilterInfo& info : channel_filters()) {
            known << QString::fromLatin1(info.identifier.data(),
                                         static_cast<qsizetype>(info.identifier.size()));
        }
        for (std::size_t i = 0; i < count; ++i) {
            const QString text = list.toArray().at(static_cast<qsizetype>(i)).toString();
            const auto filter = channel_filter_from_identifier(text.toStdString());
            if (!filter) {
                refuse(call, QStringLiteral("filters: \"%1\" is no filter; the filters are %2.")
                                 .arg(text, known.join(QStringLiteral(", "))));
                return;
            }
            filters[i] = *filter;
        }
    }
    combination.filters = filters;
    combination.space = *space;
    try {
        if (arguments.has("preset")) {
            const ChannelPreset* preset = find_channel_preset(preset_name.toStdString());
            if (preset == nullptr) {
                QStringList known;
                for (const ChannelPreset& each : channel_presets()) {
                    known << QString::fromLatin1(each.identifier.data(),
                                                 static_cast<qsizetype>(each.identifier.size()));
                }
                refuse(call, QStringLiteral("preset must be one of %1, not \"%2\".")
                                 .arg(known.join(QStringLiteral(", ")), preset_name));
                return;
            }
            combination.mix = preset_channel_mix(*preset, filters);
        } else if (arguments.has("weights")) {
            const QJsonValue weights = arguments.value("weights");
            if (!weights.isArray() || weights.toArray().size() != 3) {
                refuse(call, QStringLiteral("\"weights\" must hold three lists, for red, green "
                                            "and blue, each with one weight per image."));
                return;
            }
            for (std::size_t c = 0; c < colour_channel_count; ++c) {
                const QJsonValue row = weights.toArray().at(static_cast<qsizetype>(c));
                if (!row.isArray() || static_cast<std::size_t>(row.toArray().size()) != count) {
                    refuse(call, QStringLiteral("\"weights\" must hold three lists, for red, "
                                                "green and blue, each with one weight per image "
                                                "(%1).")
                                     .arg(count));
                    return;
                }
                for (const QJsonValue& weight : row.toArray()) {
                    if (!weight.isDouble()) {
                        refuse(call,
                               QStringLiteral("weights: %1 is no number.").arg(json_text(weight)));
                        return;
                    }
                    combination.mix.weights[c].push_back(weight.toDouble());
                }
            }
        } else if (arguments.has("colours")) {
            const QJsonValue colours = arguments.value("colours");
            if (!colours.isArray() || static_cast<std::size_t>(colours.toArray().size()) != count) {
                refuse(
                    call,
                    QStringLiteral("\"colours\" must hold one colour per image (%1).").arg(count));
                return;
            }
            std::vector<ChannelColour> list;
            for (const QJsonValue& each : colours.toArray()) {
                const QJsonObject object = each.toObject();
                const auto number = [&object](const char* key, double fallback) {
                    const QJsonValue value = object.value(QLatin1String(key));
                    return value.isDouble() ? value.toDouble() : fallback;
                };
                const auto number_or_absent = [&object](const char* key) {
                    const QJsonValue value = object.value(QLatin1String(key));
                    return value.isUndefined() || value.isDouble();
                };
                const QStringList keys = object.keys();
                const bool known = std::all_of(keys.begin(), keys.end(), [](const QString& key) {
                    return key == QStringLiteral("hue") || key == QStringLiteral("strength") ||
                           key == QStringLiteral("saturation");
                });
                if (!each.isObject() || !known || !object.value(QStringLiteral("hue")).isDouble() ||
                    !number_or_absent("strength") || !number_or_absent("saturation")) {
                    refuse(call, QStringLiteral("colours: each colour is an object with hue "
                                                "(degrees) and, if not 1, strength and "
                                                "saturation; not %1.")
                                     .arg(json_text(each)));
                    return;
                }
                list.push_back(ChannelColour{number("hue", 0.0), number("strength", 1.0),
                                             number("saturation", 1.0)});
            }
            combination.mix = colour_channel_mix(list);
        } else if (count == colour_channel_count) {
            combination.mix = plain_channel_mix();
        } else {
            refuse(call, QStringLiteral("Without preset, weights or colours the images are red, "
                                        "green and blue in their order, which takes three "
                                        "images, not %1.")
                             .arg(count));
            return;
        }
    } catch (const std::exception& error) {
        refuse(call, QString::fromStdString(error.what()));
        return;
    }
    std::vector<ChannelSource> sources;
    for (std::size_t i = 0; i < count; ++i) {
        sources.push_back({combination.images[i].get(),
                           combination.names[static_cast<qsizetype>(i)].toStdString(), filters[i],
                           combination.headers[i].get()});
    }
    if (const std::string problem =
            channel_combination_problem(sources, combination.mix, combination.space);
        !problem.empty()) {
        refuse(call, QString::fromStdString(problem));
        return;
    }
    if (arguments.has("lightness")) {
        const McpImage* image = nullptr;
        if (const QString why = source_of(arguments.value("lightness"), "lightness", image);
            !why.isEmpty()) {
            refuse(call, why);
            return;
        }
        const std::optional<std::size_t> own = colour_space_info(*space).lightness_component;
        if (own) {
            refuse(call, QStringLiteral("In %1 one of the images is the lightness itself; "
                                        "lightness belongs to rgb, hsv and hsi.")
                             .arg(space_name));
            return;
        }
        combination.lightness = image->session->image();
        combination.lightness_header =
            std::make_shared<const ImageMetadata>(image->session->document().metadata());
        combination.lightness_name = image->session->name();
        combination.strength = strength;
    } else if (arguments.has("lightness_strength") && strength != lightness_strength_default) {
        // Its default, given explicitly, changes nothing.
        refuse(call, QStringLiteral("lightness_strength belongs to lightness."));
        return;
    }
    workspace_.log().info(tr("%1 combines %2 into a colour image.")
                              .arg(who(call.client), combination.names.join(QStringLiteral(", "))));
    const QPointer<Call> guarded(&call);
    workspace_.combine_channels(
        std::move(combination), name,
        [this, guarded](const std::vector<int>& ids, const QString& text,
                        const QStringList& report) {
            const SourceTexts english;
            if (guarded == nullptr || guarded->finished()) {
                return;
            }
            if (ids.empty()) {
                guarded->finish(McpToolResult::failure(text));
                return;
            }
            const std::vector<McpImage> opened = images_with_ids(workspace_.images(), ids);
            QJsonArray made;
            for (const McpImage& image : opened) {
                made.append(image_info(image));
            }
            guarded->finish(McpToolResult::data(
                with_opened_text(text, opened),
                with_opened_images(
                    QJsonObject{{QStringLiteral("images"), made},
                                {QStringLiteral("messages"), QJsonArray::fromStringList(report)}},
                    opened)));
        });
}

void McpTools::join_fields(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"images", "feather", "noise_weights", "seam", "maps"});
    const double feather = arguments.number("feather", 200.0, 0.0, 5000.0);
    const bool noise_weights = arguments.boolean("noise_weights", true);
    const QString seam = arguments.string("seam", QStringLiteral("mean"));
    const bool maps = arguments.boolean("maps", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (seam != QStringLiteral("mean") && seam != QStringLiteral("line")) {
        refuse(call, QStringLiteral("seam must be mean or line, not \"%1\".").arg(seam));
        return;
    }
    const QJsonValue given = arguments.value("images");
    if (!given.isArray() || given.toArray().isEmpty()) {
        refuse(call, QStringLiteral("\"images\" must be a list of one or more open images."));
        return;
    }
    QStringList names;
    for (const QJsonValue& each : given.toArray()) {
        auto found = find_image(each, "images", workspace_.images());
        if (auto* why = std::get_if<QString>(&found)) {
            refuse(call, *why);
            return;
        }
        const QString name = std::get<McpImage>(found).session->name();
        if (names.contains(name)) {
            refuse(call, QStringLiteral("%1 is named twice in \"images\".").arg(name));
            return;
        }
        names << name;
    }
    const Process& process = *find_process(join_fields_identifier);
    ParameterSet parameters = process.default_parameters();
    const std::vector<std::pair<std::string_view, ParameterValue>> values{
        {fields_parameter, names.join(QLatin1Char('\n')).toStdString()},
        {"feather", feather},
        {"noise_weights", noise_weights},
        {"seam", std::string(seam == QStringLiteral("line") ? "seam_line" : "mean")},
        {"maps", maps}};
    for (const auto& [identifier, value] : values) {
        if (const auto problem = set_parameter(parameters, identifier, value)) {
            refuse(call, QStringLiteral("Join Fields was not applied: %1").arg(*problem));
            return;
        }
    }
    workspace_.log().info(
        tr("%1 joins %2 into a mosaic.").arg(who(call.client), names.join(QStringLiteral(", "))));
    const QPointer<Call> guarded(&call);
    workspace_.join_fields(parameters, [this, guarded](const std::vector<int>& ids,
                                                       const QString& text,
                                                       const QStringList& report) {
        const SourceTexts english;
        if (guarded == nullptr || guarded->finished()) {
            return;
        }
        if (ids.empty()) {
            guarded->finish(McpToolResult::failure(text));
            return;
        }
        const std::vector<McpImage> opened = images_with_ids(workspace_.images(), ids);
        QJsonArray made;
        for (const McpImage& open : opened) {
            made.append(image_info(open));
        }
        const QJsonArray messages = QJsonArray::fromStringList(report);
        guarded->finish(McpToolResult::data(
            with_opened_text(text, opened),
            with_opened_images(QJsonObject{{QStringLiteral("images"), made},
                                           {QStringLiteral("messages"), messages}},
                               opened)));
    });
}

void McpTools::match_fields(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"images", "gains", "background", "reference"});
    const bool gains = arguments.boolean("gains", true);
    const QString background = arguments.string("background", QStringLiteral("plane"));
    const QString reference = arguments.string("reference", QString());
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (background != QStringLiteral("constant") && background != QStringLiteral("plane") &&
        background != QStringLiteral("curved")) {
        refuse(call, QStringLiteral("background must be constant, plane or curved, not \"%1\".")
                         .arg(background));
        return;
    }
    const QJsonValue given = arguments.value("images");
    if (!given.isArray() || given.toArray().size() < 2) {
        refuse(call, QStringLiteral("\"images\" must be a list of two or more open images."));
        return;
    }
    std::vector<McpImage> fields;
    QStringList names;
    for (const QJsonValue& each : given.toArray()) {
        auto found = find_image(each, "images", workspace_.images());
        if (auto* why = std::get_if<QString>(&found)) {
            refuse(call, *why);
            return;
        }
        const McpImage& image = std::get<McpImage>(found);
        if (names.contains(image.session->name())) {
            refuse(call,
                   QStringLiteral("%1 is named twice in \"images\".").arg(image.session->name()));
            return;
        }
        names << image.session->name();
        fields.push_back(image);
    }
    const Process& process = *find_process(match_fields_identifier);
    ParameterSet parameters = process.default_parameters();
    std::vector<std::pair<std::string_view, ParameterValue>> values{
        {fields_parameter, names.join(QLatin1Char('\n')).toStdString()},
        {"gains", gains},
        {"background", background.toStdString()}};
    if (reference == QStringLiteral("mean") || reference == QStringLiteral("catalogue")) {
        values.emplace_back("reference", reference.toStdString());
    } else if (!reference.isEmpty()) {
        values.emplace_back("reference", std::string("field"));
        values.emplace_back("reference_field", reference.toStdString());
    }
    for (const auto& [identifier, value] : values) {
        if (const auto problem = set_parameter(parameters, identifier, value)) {
            refuse(call, QStringLiteral("Match Fields was not applied: %1").arg(*problem));
            return;
        }
    }
    if (const auto problem = process.check(parameters)) {
        refuse(call, QStringLiteral("Match Fields was not applied: %1").arg(to_qstring(*problem)));
        return;
    }
    for (const McpImage& field : fields) {
        if (field.session->busy()) {
            refuse(call, QStringLiteral("Match Fields was not applied: %1 is busy with another "
                                        "step; try again when it has ended.")
                             .arg(field.session->name()));
            return;
        }
    }
    workspace_.log().info(tr("%1 matches %2 as the fields of a mosaic.")
                              .arg(who(call.client), names.join(QStringLiteral(", "))));

    // All at once, as Apply to All Fields: each step is settled against the fields as they are
    // before any of them changes. Every field is counted before the first step starts, and each
    // is settled once: finished, refused, not started, or closed. The call ends when all are.
    struct Field {
        int id = 0;
        /// The name the field has in the parameters, which the report of the step uses.
        QString name;
        QPointer<ImageSession> session;
        bool settled = false;
    };
    struct Outcome {
        std::vector<Field> fields;
        std::size_t waiting = 0;
        bool started = false;
        QJsonArray applied;
        QStringList failures;
        std::shared_ptr<const MatchReport> report;
    };
    auto outcome = std::make_shared<Outcome>();
    for (const McpImage& field : fields) {
        outcome->fields.push_back(Field{field.id, field.session->name(), field.session, false});
    }
    outcome->waiting = outcome->fields.size();
    const auto end = [&call, outcome] {
        if (outcome->waiting > 0 || !outcome->started || call.finished()) {
            return;
        }
        call.step_running = false;
        if (outcome->applied.isEmpty()) {
            call.finish(McpToolResult::failure(outcome->failures.join(QLatin1Char(' '))));
            return;
        }
        QJsonObject data{{QStringLiteral("fields"), outcome->applied}};
        if (outcome->report != nullptr) {
            QStringList messages;
            for (const std::string& line : match_report_lines(*outcome->report)) {
                messages << to_qstring(line);
            }
            QStringList warnings;
            for (const std::string& caution : outcome->report->cautions) {
                warnings << to_qstring(caution);
            }
            data.insert(QStringLiteral("messages"), QJsonArray::fromStringList(messages));
            data.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(warnings));
        }
        if (!outcome->failures.isEmpty()) {
            data.insert(QStringLiteral("failures"), QJsonArray::fromStringList(outcome->failures));
        }
        call.finish(
            McpToolResult::data(QStringLiteral("Match Fields corrected %1 of %2 fields.")
                                    .arg(outcome->applied.size())
                                    .arg(outcome->applied.size() + outcome->failures.size()),
                                data));
    };
    // Settles field index with a failure; nothing if it has settled before.
    const auto failed = [outcome, end](std::size_t index, const QString& reason) {
        Field& field = outcome->fields[index];
        if (field.settled) {
            return;
        }
        field.settled = true;
        --outcome->waiting;
        outcome->failures << reason;
        end();
    };
    const auto finished = [outcome, end, failed](std::size_t index, const StepResult& result) {
        Field& field = outcome->fields[index];
        if (field.settled) {
            return;
        }
        if (result.kind != StepResult::Kind::applied || field.session == nullptr) {
            failed(index, result.message);
            return;
        }
        field.settled = true;
        --outcome->waiting;
        QJsonObject entry{{QStringLiteral("image"), field.id},
                          {QStringLiteral("name"), field.session->name()},
                          {QStringLiteral("message"), result.message},
                          {QStringLiteral("history_position"),
                           static_cast<qint64>(field.session->document().history_position())}};
        if (const auto* found = std::any_cast<std::shared_ptr<const MatchReport>>(&result.findings);
            found != nullptr && *found != nullptr) {
            outcome->report = *found;
            for (const MatchedField& matched : (*found)->fields) {
                // By the name the step was given, whatever the field is called now.
                if (to_qstring(matched.name) != field.name) {
                    continue;
                }
                QJsonArray channels;
                for (std::size_t c = 0; c < matched.gain.size(); ++c) {
                    QJsonArray terms;
                    for (const double term : matched.background[c]) {
                        terms.append(term);
                    }
                    channels.append(QJsonObject{
                        {QStringLiteral("gain"), matched.gain[c]},
                        {QStringLiteral("gain_held"), static_cast<bool>(matched.gain_held[c])},
                        {QStringLiteral("background"), terms}});
                }
                entry.insert(QStringLiteral("channels"), channels);
                entry.insert(QStringLiteral("reference"), matched.reference);
            }
        }
        outcome->applied.append(entry);
        end();
    };
    for (std::size_t index = 0; index < outcome->fields.size(); ++index) {
        ImageSession& session = *outcome->fields[index].session;
        connect(&session, &ImageSession::step_refused, &call,
                [&call, failed, index](QObject* owner, const QString& reason) {
                    if (owner == &call) {
                        const SourceTexts english;
                        contain(call, [&] { failed(index, reason); });
                    }
                });
        connect(&session, &ImageSession::step_finished, &call,
                [&call, finished, index](QObject* owner, const StepResult& result) {
                    if (owner == &call) {
                        const SourceTexts english;
                        contain(call, [&] { finished(index, result); });
                    }
                });
        connect(&session, &QObject::destroyed, &call,
                [&call, failed, index, name = session.name()] {
                    contain(call, [&] {
                        failed(index, QStringLiteral("%1 was closed while Match Fields ran; "
                                                     "nothing of its step was kept.")
                                          .arg(name));
                    });
                });
    }
    // Only the steps of this call are cancelled: a field that has finished may run another.
    call.on_cancel = [outcome, &call] {
        for (const Field& field : outcome->fields) {
            if (!field.settled && field.session != nullptr &&
                field.session->step_owner() == &call) {
                field.session->cancel_step();
            }
        }
    };
    const ComputeChoice device = workspace_.devices().current();
    for (std::size_t index = 0; index < outcome->fields.size(); ++index) {
        const QPointer<ImageSession> session = outcome->fields[index].session;
        if (session == nullptr || outcome->fields[index].settled) {
            continue;
        }
        if (session->apply(&call, process, parameters, device, SelectionCombination::replace,
                           RemovedPart::discarded, ModelKept::none)) {
            call.step_running = true;
        } else if (session != nullptr) {
            // Not started, and no refusal said why.
            failed(index,
                   QStringLiteral("Match Fields was not applied to %1.").arg(session->name()));
        }
    }
    outcome->started = true;
    end();
}

void McpTools::new_image_from_layer(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "layer"});
    const std::optional<qint64> layer_number =
        arguments.has("layer")
            ? std::optional<qint64>(arguments.integer("layer", std::nullopt, 1, (qint64{1} << 53)))
            : std::nullopt;
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const ImageSession& session = *image->session;
    const LayerId layer =
        layer_number ? static_cast<LayerId>(*layer_number) : session.document().active_layer();
    if (!session.document().contains(layer)) {
        refuse(call, QStringLiteral("%1 has no layer %2 (list_layers).")
                         .arg(session.name())
                         .arg(static_cast<qint64>(layer)));
        return;
    }
    if (const QString problem = layer_image_problem(session.document(), layer);
        !problem.isEmpty()) {
        refuse(call, QStringLiteral("No image was made: %1").arg(problem));
        return;
    }
    const QString source = session.name();
    const QString layer_name = to_qstring(session.document().layer(layer).name());
    workspace_.log().info(
        tr("%1 makes a new image of '%2' of %3.").arg(who(call.client), layer_name, source));
    const QPointer<Call> guarded(&call);
    workspace_.new_image_from_layer(
        image->id, layer,
        [this, guarded, source, layer_name](std::optional<int> made, const QString& problem) {
            const SourceTexts english;
            if (guarded == nullptr || guarded->finished()) {
                return;
            }
            for (const McpImage& open : workspace_.images()) {
                if (made && open.id == *made) {
                    guarded->finish(McpToolResult::data(
                        with_opened_text(QStringLiteral("Made an image of the pixels of '%1' of "
                                                        "%2.")
                                             .arg(layer_name, source),
                                         {open}),
                        with_opened_images(image_info(open), {open})));
                    return;
                }
            }
            guarded->finish(McpToolResult::failure(
                problem.isEmpty() ? QStringLiteral("No image was made.") : problem));
        });
}

// --- Painting -----------------------------------------------------------------------------------

namespace {

/// The brush of a stroke from the arguments diameter, hardness, opacity and flow.
Brush brush_argument(Arguments& arguments) {
    Brush brush;
    brush.diameter = arguments.number("diameter", brush.diameter, smallest_brush_diameter,
                                      largest_brush_diameter);
    brush.hardness = arguments.number("hardness", brush.hardness, 0.0, 1.0);
    brush.opacity = arguments.number("opacity", 1.0, 0.0, 1.0);
    brush.flow = arguments.number("flow", 1.0, 0.0, 1.0);
    return brush;
}

/// The path of a stroke from the argument "points", or nothing with the problem.
std::optional<std::vector<ShapePoint>> points_argument(const Arguments& arguments,
                                                       QString& problem) {
    const QJsonValue path = arguments.value("points");
    const QJsonArray list = path.toArray();
    if (!path.isArray() || list.isEmpty() || list.size() > McpTools::most_stroke_points) {
        problem = QStringLiteral("points must be an array of 1 to %1 [x, y] pairs.")
                      .arg(McpTools::most_stroke_points);
        return std::nullopt;
    }
    std::vector<ShapePoint> points;
    points.reserve(static_cast<std::size_t>(list.size()));
    for (qsizetype i = 0; i < list.size(); ++i) {
        const QJsonArray pair = list[i].toArray();
        const bool numbers =
            list[i].isArray() && pair.size() == 2 && pair[0].isDouble() && pair[1].isDouble();
        const double x = numbers ? pair[0].toDouble() : 0.0;
        const double y = numbers ? pair[1].toDouble() : 0.0;
        if (!numbers || !std::isfinite(x) || !std::isfinite(y) ||
            std::abs(x) > largest_shape_coordinate || std::abs(y) > largest_shape_coordinate) {
            problem = QStringLiteral("point %1 must be a pair [x, y] of numbers from -1e9 to 1e9, "
                                     "not %2.")
                          .arg(i + 1)
                          .arg(json_text(list[i]));
            return std::nullopt;
        }
        points.push_back(ShapePoint{x, y});
    }
    return points;
}

} // namespace

void McpTools::paint_stroke(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only(
        {"image", "points", "diameter", "hardness", "opacity", "flow", "value", "erase"});
    const Brush brush = brush_argument(arguments);
    const bool erase = arguments.boolean("erase", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (brush.opacity <= 0.0 || brush.flow <= 0.0) {
        refuse(call, QStringLiteral("opacity and flow must be above 0: with 0 the stroke paints "
                                    "nothing."));
        return;
    }
    if (erase == arguments.has("value")) {
        refuse(call, erase ? QStringLiteral("value belongs to the brush; the eraser paints 0.")
                           : QStringLiteral("the argument \"value\" is missing: the paint, a "
                                            "number or one per channel (pixels), a grey from 0 "
                                            "to 1 (mask)."));
        return;
    }
    std::vector<double> values;
    if (!erase) {
        const QJsonValue value = arguments.value("value");
        const QJsonArray list = value.isArray() ? value.toArray() : QJsonArray{value};
        for (const QJsonValue& entry : list) {
            if (!entry.isDouble() || !std::isfinite(entry.toDouble())) {
                refuse(call, QStringLiteral("value must be a number or an array of numbers, not "
                                            "%1.")
                                 .arg(json_text(value)));
                return;
            }
            values.push_back(entry.toDouble());
        }
    }
    QString points_problem;
    std::optional<std::vector<ShapePoint>> points = points_argument(arguments, points_problem);
    if (!points) {
        refuse(call, points_problem);
        return;
    }
    const BrushStroke stroke{.points = std::move(*points), .brush = brush};
    if (const auto problem = brush_stroke_problem(stroke)) {
        refuse(call, QString::fromStdString(*problem));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    const Target target = paint_target(document);
    const QString layer = to_qstring(document.layer(target.layer).name());
    if (!erase) {
        const std::size_t channels =
            target.part == TargetPart::mask ? std::size_t{1} : document.channels();
        if (values.size() == 1) {
            values.resize(channels, values.front());
        }
        if (values.size() != channels) {
            refuse(call, target.part == TargetPart::mask
                             ? QStringLiteral("value must be one grey from 0 to 1 for the mask "
                                              "of '%1'.")
                                   .arg(layer)
                             : QStringLiteral("value must be a number or %1 numbers, one per "
                                              "channel of the image, not %2.")
                                   .arg(channels)
                                   .arg(values.size()));
            return;
        }
    }
    workspace_.log().info(tr("%1 paints a stroke of %n point(s) with the %2 on %3 in %4.", nullptr,
                             static_cast<int>(stroke.points.size()))
                              .arg(who(call.client), erase ? tr("eraser") : tr("brush"),
                                   target.part == TargetPart::mask
                                       ? tr("the mask of '%1'").arg(layer)
                                       : tr("'%1'").arg(layer),
                                   session.name()));
    follow_layer_step(call, image->id, session,
                      erase ? QStringLiteral("erase") : QStringLiteral("paint"));
    call.step_running = session.paint_stroke(&call, stroke, erase, std::move(values));
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("Nothing was painted.")));
    }
}

void McpTools::clone_stroke(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "points", "diameter", "hardness", "opacity", "flow", "offset",
                    "source_point", "source"});
    const Brush brush = brush_argument(arguments);
    const QString source_name = arguments.string("source", QStringLiteral("layer"));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (source_name != QStringLiteral("layer") && source_name != QStringLiteral("image")) {
        refuse(
            call,
            QStringLiteral("source must be \"layer\" or \"image\", not \"%1\".").arg(source_name));
        return;
    }
    const CloneSource source =
        source_name == QStringLiteral("image") ? CloneSource::image : CloneSource::layer;
    if (brush.opacity <= 0.0 || brush.flow <= 0.0) {
        refuse(call, QStringLiteral("opacity and flow must be above 0: with 0 the stroke paints "
                                    "nothing."));
        return;
    }
    if (arguments.has("offset") == arguments.has("source_point")) {
        refuse(call, QStringLiteral("give either offset, [dx, dy] in whole pixels, or "
                                    "source_point, [x, y]: where the stroke takes its pixels "
                                    "from."));
        return;
    }
    QString points_problem;
    std::optional<std::vector<ShapePoint>> points = points_argument(arguments, points_problem);
    if (!points) {
        refuse(call, points_problem);
        return;
    }
    PixelOffset offset;
    const bool by_offset = arguments.has("offset");
    const QJsonValue given = arguments.value(by_offset ? "offset" : "source_point");
    const QJsonArray pair = given.toArray();
    const bool numbers =
        given.isArray() && pair.size() == 2 && pair[0].isDouble() && pair[1].isDouble();
    const double x = numbers ? pair[0].toDouble() : 0.0;
    const double y = numbers ? pair[1].toDouble() : 0.0;
    if (by_offset) {
        const auto whole = [](double value) {
            return std::isfinite(value) && std::floor(value) == value &&
                   std::abs(value) <= static_cast<double>(largest_clone_offset);
        };
        if (!numbers || !whole(x) || !whole(y)) {
            refuse(call, QStringLiteral("offset must be a pair [dx, dy] of whole numbers of "
                                        "pixels from -1e9 to 1e9, not %1.")
                             .arg(json_text(given)));
            return;
        }
        offset = PixelOffset{static_cast<std::int64_t>(x), static_cast<std::int64_t>(y)};
    } else {
        if (!numbers || !std::isfinite(x) || !std::isfinite(y) ||
            std::abs(x) > largest_shape_coordinate || std::abs(y) > largest_shape_coordinate) {
            refuse(call, QStringLiteral("source_point must be a pair [x, y] of numbers from -1e9 "
                                        "to 1e9, not %1.")
                             .arg(json_text(given)));
            return;
        }
        // From the pixel under the first point to the pixel under the source point.
        const ShapePoint start = points->front();
        const double dx = std::floor(x) - std::floor(start.x);
        const double dy = std::floor(y) - std::floor(start.y);
        if (std::abs(dx) > static_cast<double>(largest_clone_offset) ||
            std::abs(dy) > static_cast<double>(largest_clone_offset)) {
            refuse(call, QStringLiteral("source_point lies more than 1e9 pixels from the first "
                                        "point."));
            return;
        }
        offset = PixelOffset{static_cast<std::int64_t>(dx), static_cast<std::int64_t>(dy)};
    }
    const BrushStroke stroke{.points = std::move(*points), .brush = brush};
    if (const auto problem = brush_stroke_problem(stroke)) {
        refuse(call, QString::fromStdString(*problem));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    const QString layer = to_qstring(document.layer(paint_target(document).layer).name());
    workspace_.log().info(
        tr("%1 paints a clone stroke of %n point(s) on '%2' in %3, from %4 at an offset of %5, "
           "%6 pixels.",
           nullptr, static_cast<int>(stroke.points.size()))
            .arg(who(call.client), layer, session.name(),
                 source == CloneSource::image ? tr("the image") : tr("the layer"))
            .arg(static_cast<qlonglong>(offset.x))
            .arg(static_cast<qlonglong>(offset.y)));
    follow_layer_step(call, image->id, session, QStringLiteral("clone"));
    call.step_running = session.clone_stroke(&call, stroke, offset, source);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("Nothing was cloned.")));
    }
}

// --- Gradients, fills and similar pixels --------------------------------------------------------

namespace {

/// Reads the paint of paint_gradient and fill from value into values, fitted to the paint target
/// of document: one per channel for pixels (a single number goes into every channel), one grey
/// for a mask. Returns why it cannot, or an empty text.
QString paint_values(const QJsonValue& value, const char* name, const Document& document,
                     std::vector<double>& values) {
    const QJsonArray list = value.isArray() ? value.toArray() : QJsonArray{value};
    values.clear();
    for (const QJsonValue& entry : list) {
        if (!entry.isDouble() || !std::isfinite(entry.toDouble())) {
            return QStringLiteral("%1 must be a number or an array of numbers, not %2.")
                .arg(QLatin1String(name), json_text(value));
        }
        values.push_back(entry.toDouble());
    }
    const Target target = paint_target(document);
    const std::size_t channels =
        target.part == TargetPart::mask ? std::size_t{1} : document.channels();
    if (values.size() == 1) {
        values.resize(channels, values.front());
    }
    if (values.size() != channels) {
        return target.part == TargetPart::mask
                   ? QStringLiteral("%1 must be one grey from 0 to 1 for the mask of '%2'.")
                         .arg(QLatin1String(name), to_qstring(document.layer(target.layer).name()))
                   : QStringLiteral("%1 must be a number or %2 numbers, one per channel of the "
                                    "image, not %3.")
                         .arg(QLatin1String(name))
                         .arg(channels)
                         .arg(values.size());
    }
    return {};
}

/// A pair [x, y] of coordinates, or nothing.
std::optional<ShapePoint> point_value(const QJsonValue& value) {
    const QJsonArray pair = value.toArray();
    if (!value.isArray() || pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble()) {
        return std::nullopt;
    }
    const ShapePoint point{pair[0].toDouble(), pair[1].toDouble()};
    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
        std::abs(point.x) > largest_shape_coordinate ||
        std::abs(point.y) > largest_shape_coordinate) {
        return std::nullopt;
    }
    return point;
}

/// "the mask of 'Stars'" or "'Stars'", for the log.
QString target_words(const Document& document) {
    const Target target = paint_target(document);
    const QString layer = to_qstring(document.layer(target.layer).name());
    return target.part == TargetPart::mask ? McpTools::tr("the mask of '%1'").arg(layer)
                                           : McpTools::tr("'%1'").arg(layer);
}

} // namespace

void McpTools::paint_gradient(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only(
        {"image", "shape", "start", "end", "start_value", "end_value", "opacity", "smooth"});
    const QString shape = arguments.string("shape", QStringLiteral("linear"));
    Gradient gradient;
    gradient.opacity = arguments.number("opacity", 1.0, 0.0, 1.0);
    gradient.smooth = arguments.boolean("smooth", false);
    for (const char* name : {"start", "end", "start_value", "end_value"}) {
        if (arguments.ok() && !arguments.has(name)) {
            refuse(call,
                   QStringLiteral("the argument \"%1\" is missing.").arg(QLatin1String(name)));
            return;
        }
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (shape != QStringLiteral("linear") && shape != QStringLiteral("radial")) {
        refuse(call, QStringLiteral("shape must be linear or radial, not \"%1\".").arg(shape));
        return;
    }
    gradient.shape =
        shape == QStringLiteral("radial") ? GradientShape::radial : GradientShape::linear;
    for (const char* name : {"start", "end"}) {
        const std::optional<ShapePoint> point = point_value(arguments.value(name));
        if (!point) {
            refuse(call, QStringLiteral("%1 must be a pair [x, y] of numbers from -1e9 to 1e9, "
                                        "not %2.")
                             .arg(QLatin1String(name), json_text(arguments.value(name))));
            return;
        }
        (QLatin1String(name) == QLatin1String("start") ? gradient.start : gradient.end) = *point;
    }
    if (gradient.opacity <= 0.0) {
        refuse(call, QStringLiteral("opacity must be above 0: with 0 the gradient paints "
                                    "nothing."));
        return;
    }
    if (const auto problem = gradient_problem(gradient)) {
        refuse(call, QString::fromStdString(*problem));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    std::vector<double> start;
    std::vector<double> end;
    for (const auto& [name, values] :
         {std::pair<const char*, std::vector<double>*>{"start_value", &start},
          std::pair<const char*, std::vector<double>*>{"end_value", &end}}) {
        if (const QString problem = paint_values(arguments.value(name), name, document, *values);
            !problem.isEmpty()) {
            refuse(call, problem);
            return;
        }
    }
    workspace_.log().info(
        tr("%1 paints a %2 gradient on %3 in %4.")
            .arg(who(call.client), shape, target_words(document), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("gradient"));
    call.step_running = session.paint_gradient(&call, gradient, std::move(start), std::move(end));
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("Nothing was painted.")));
    }
}

void McpTools::fill(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "value", "opacity"});
    const double opacity = arguments.number("opacity", 1.0, 0.0, 1.0);
    if (arguments.ok() && !arguments.has("value")) {
        refuse(call, QStringLiteral("the argument \"value\" is missing: a number or one per "
                                    "channel (pixels), a grey from 0 to 1 (mask)."));
        return;
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (opacity <= 0.0) {
        refuse(call, QStringLiteral("opacity must be above 0: with 0 the fill paints nothing."));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    std::vector<double> values;
    if (const QString problem = paint_values(arguments.value("value"), "value", document, values);
        !problem.isEmpty()) {
        refuse(call, problem);
        return;
    }
    workspace_.log().info(
        tr("%1 fills %2 in %3.").arg(who(call.client), target_words(document), session.name()));
    follow_layer_step(call, image->id, session, QStringLiteral("fill"));
    call.step_running = session.fill(&call, std::move(values), opacity);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("Nothing was filled.")));
    }
}

void McpTools::select_similar(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"image", "x", "y", "tolerance", "softness", "contiguous", "measure",
                    "smoothing", "feather", "combination"});
    const double limit = largest_shape_coordinate;
    SimilarPixels similar;
    similar.seed.x = arguments.number("x", std::nullopt, -limit, limit);
    similar.seed.y = arguments.number("y", std::nullopt, -limit, limit);
    similar.tolerance =
        arguments.number("tolerance", similar.tolerance, 0.0, largest_similarity_tolerance);
    similar.softness = arguments.number("softness", 0.0, 0.0, largest_similarity_tolerance);
    similar.contiguous = arguments.boolean("contiguous", true);
    similar.smoothing =
        arguments.number("smoothing", similar.smoothing, 0.0, largest_similarity_smoothing);
    const QString measure = arguments.string("measure", QStringLiteral("as_shown"));
    const double feather = arguments.number("feather", 0.0, 0.0, 5000.0);
    const QString combination_name = arguments.string("combination", QStringLiteral("replace"));
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (measure != QStringLiteral("as_shown") && measure != QStringLiteral("samples")) {
        refuse(call,
               QStringLiteral("measure must be as_shown or samples, not \"%1\".").arg(measure));
        return;
    }
    similar.measure = measure == QStringLiteral("samples") ? SimilarityMeasure::samples
                                                           : SimilarityMeasure::stretched;
    const auto found =
        std::find_if(combinations.begin(), combinations.end(), [&](const auto& entry) {
            return combination_name == QLatin1String(entry.first);
        });
    if (found == combinations.end()) {
        refuse(call, QStringLiteral("combination must be replace, add, subtract or intersect, "
                                    "not \"%1\".")
                         .arg(combination_name));
        return;
    }
    if (feather > 0.0 && feather < 0.3) {
        refuse(call, QStringLiteral("feather must be 0 (sharp edges) or from 0.3 to 5000, not %1.")
                         .arg(feather));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    workspace_.log().info(tr("%1 selects the pixels similar to (%2, %3) in %4 (%5).")
                              .arg(who(call.client))
                              .arg(similar.seed.x)
                              .arg(similar.seed.y)
                              .arg(session.name(), combination_name));
    const int id = image->id;
    follow_steps(call, session,
                 [&call, id, guarded = QPointer<ImageSession>(&session)](const StepResult& result) {
                     if (result.kind != StepResult::Kind::applied || guarded == nullptr) {
                         call.finish(McpToolResult::failure(result.message));
                         return;
                     }
                     call.finish(McpToolResult::data(
                         result.message,
                         QJsonObject{{QStringLiteral("image"), id},
                                     {QStringLiteral("message"), result.message},
                                     {QStringLiteral("history_position"),
                                      static_cast<qint64>(guarded->document().history_position())},
                                     {QStringLiteral("selection"), selection_info(*guarded)}}));
                 });
    call.step_running = session.select_similar(&call, similar, feather, found->second);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The selection was not changed.")));
    }
}

void McpTools::transform_layer(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only(
        {"image", "layer", "dx", "dy", "scale_x", "scale_y", "rotation", "pivot", "interpolation"});
    LayerTransform transform;
    transform.dx = arguments.number("dx", 0.0, -largest_shape_coordinate, largest_shape_coordinate);
    transform.dy = arguments.number("dy", 0.0, -largest_shape_coordinate, largest_shape_coordinate);
    transform.scale_x = arguments.number("scale_x", 1.0, -largest_layer_scale, largest_layer_scale);
    transform.scale_y = arguments.number("scale_y", 1.0, -largest_layer_scale, largest_layer_scale);
    transform.rotation = arguments.number("rotation", 0.0, -360.0, 360.0);
    const QString interpolation_name = arguments.string(
        "interpolation", to_qstring(interpolation_identifier(default_interpolation)));
    const std::optional<qint64> layer_number =
        arguments.has("layer")
            ? std::optional<qint64>(arguments.integer("layer", std::nullopt, 1, qint64{1} << 53))
            : std::nullopt;
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (arguments.has("pivot")) {
        transform.pivot = point_value(arguments.value("pivot"));
        if (!transform.pivot) {
            refuse(call, QStringLiteral("pivot must be a pair [x, y] of numbers from -1e9 to 1e9, "
                                        "not %1.")
                             .arg(json_text(arguments.value("pivot"))));
            return;
        }
    }
    const std::optional<Interpolation> interpolation =
        find_interpolation(interpolation_name.toStdString());
    if (!interpolation) {
        refuse(call, QStringLiteral("interpolation must be nearest, bilinear, bicubic or lanczos3, "
                                    "not \"%1\".")
                         .arg(interpolation_name));
        return;
    }
    if (const auto problem = layer_transform_problem(transform)) {
        refuse(call, QString::fromStdString(*problem));
        return;
    }
    if (is_identity(transform)) {
        refuse(call, QStringLiteral("The transform leaves the layer as it is: give dx, dy, "
                                    "scale_x, scale_y or rotation."));
        return;
    }
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    ImageSession& session = *image->session;
    const Document& document = session.document();
    const LayerId layer =
        layer_number ? static_cast<LayerId>(*layer_number) : document.active_layer();
    if (!document.contains(layer)) {
        QStringList ids;
        for (const LayerId id : document.layer_ids()) {
            ids << QString::number(static_cast<qint64>(id));
        }
        refuse(call, QStringLiteral("%1 has no layer %2; its layers are %3 (list_layers).")
                         .arg(session.name())
                         .arg(layer_number.value_or(0))
                         .arg(ids.join(QStringLiteral(", "))));
        return;
    }
    const std::string label = "'" + document.layer(layer).name() + "'";
    workspace_.log().info(tr("%1 asks for a step on %2: %3.")
                              .arg(who(call.client), session.name(),
                                   to_qstring(layer_transform_description(transform, label))));
    follow_layer_step(call, image->id, session, QStringLiteral("transform_layer"));
    call.step_running = session.transform_layer(&call, layer, transform, *interpolation);
    if (!call.step_running && !call.finished()) {
        call.finish(McpToolResult::failure(QStringLiteral("The layer was not transformed.")));
    }
}

// --- Integration --------------------------------------------------------------------------------

namespace {

QJsonArray numbers_json(const std::vector<double>& values) {
    QJsonArray list;
    for (const double value : values) {
        list.append(std::isfinite(value) ? QJsonValue(value) : QJsonValue());
    }
    return list;
}

QJsonArray counts_json(const std::vector<std::uint64_t>& values) {
    QJsonArray list;
    for (const std::uint64_t value : values) {
        list.append(static_cast<qint64>(value));
    }
    return list;
}

QString noise_source_name(NoiseSource source) {
    switch (source) {
    case NoiseSource::keyword:
        return QStringLiteral("keyword");
    case NoiseSource::measured:
        return QStringLiteral("measured");
    case NoiseSource::none:
        break;
    }
    return QStringLiteral("none");
}

QJsonObject integration_info(const IntegrationReport& report, double seconds) {
    QJsonArray frames;
    for (const IntegratedFrame& frame : report.frames) {
        frames.append(QJsonObject{
            {QStringLiteral("path"), QString::fromStdString(frame.path.string())},
            {QStringLiteral("included"), frame.included},
            {QStringLiteral("location"), numbers_json(frame.location)},
            {QStringLiteral("scale"), numbers_json(frame.scale)},
            {QStringLiteral("noise"), numbers_json(frame.noise)},
            {QStringLiteral("noise_source"), noise_source_name(frame.noise_source)},
            {QStringLiteral("weight"), numbers_json(frame.weight)},
            {QStringLiteral("weight_overshoot"), frame.weight_overshoot},
            {QStringLiteral("psf_signal_source"), noise_source_name(frame.psf_signal_source)},
            {QStringLiteral("psf_signal_weight"), numbers_json(frame.psf_signal_weight)},
            {QStringLiteral("psf_snr"), numbers_json(frame.psf_snr)},
            {QStringLiteral("sensor_excess"), numbers_json(frame.sensor_excess)},
            {QStringLiteral("rejected_low"), counts_json(frame.rejected_low)},
            {QStringLiteral("rejected_high"), counts_json(frame.rejected_high)}});
    }
    QJsonArray warnings;
    for (const std::string& warning : report.warnings) {
        warnings.append(to_qstring(warning));
    }
    const IntegrationOptions& options = report.options;
    return QJsonObject{
        {QStringLiteral("combination"), to_qstring(identifier(options.combination))},
        {QStringLiteral("rejection"), to_qstring(identifier(options.rejection))},
        {QStringLiteral("sensor_gain"), options.sensor_gain},
        {QStringLiteral("sensor_gain_from_header"), options.sensor_gain_from_header},
        {QStringLiteral("sensor_read_noise"), options.sensor_read_noise},
        {QStringLiteral("weights"), to_qstring(identifier(options.weighting))},
        {QStringLiteral("weight_overshoot"), to_qstring(identifier(options.weight_overshoot))},
        {QStringLiteral("normalisation"), to_qstring(identifier(options.output_normalisation))},
        {QStringLiteral("reference"), static_cast<qint64>(report.reference)},
        {QStringLiteral("included"), static_cast<qint64>(report.included)},
        {QStringLiteral("region"),
         QJsonObject{{QStringLiteral("x"), static_cast<qint64>(report.region.x)},
                     {QStringLiteral("y"), static_cast<qint64>(report.region.y)},
                     {QStringLiteral("width"), static_cast<qint64>(report.region.width)},
                     {QStringLiteral("height"), static_cast<qint64>(report.region.height)}}},
        {QStringLiteral("frames"), frames},
        {QStringLiteral("rejected_low"), counts_json(report.rejected_low)},
        {QStringLiteral("rejected_high"), counts_json(report.rejected_high)},
        {QStringLiteral("all_rejected_pixels"), counts_json(report.all_rejected_pixels)},
        {QStringLiteral("noise"), numbers_json(report.noise)},
        {QStringLiteral("measured_noise"), numbers_json(report.measured_noise)},
        {QStringLiteral("noise_reduction"), numbers_json(report.noise_reduction)},
        {QStringLiteral("device"), to_qstring(report.device)},
        {QStringLiteral("device_rows"), static_cast<qint64>(report.device_rows)},
        {QStringLiteral("device_note"), to_qstring(report.device_note)},
        {QStringLiteral("common_area"),
         common_area_json(report.common_area, report.cropped_to_common_area)},
        {QStringLiteral("warnings"), warnings},
        {QStringLiteral("seconds"), seconds}};
}

} // namespace

void McpTools::integrate_frames(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"frames",
                    "combination",
                    "normalisation",
                    "rejection_normalisation",
                    "scale_estimator",
                    "weights",
                    "weight_keyword",
                    "weight_formula",
                    "minimum_weight",
                    "weight_overshoot",
                    "weight_overshoot_limit",
                    "reference",
                    "rejection",
                    "sigma_low",
                    "sigma_high",
                    "min_max_low",
                    "min_max_high",
                    "percentile_low",
                    "percentile_high",
                    "clip_low",
                    "clip_high",
                    "sensor_gain",
                    "sensor_gain_from_header",
                    "sensor_read_noise",
                    "sensor_scale_noise",
                    "sensor_full_scale",
                    "winsorisation_cutoff",
                    "linear_fit_low",
                    "linear_fit_high",
                    "esd_outliers",
                    "esd_significance",
                    "esd_low_relaxation",
                    "large_scale",
                    "large_scale_low_layers",
                    "large_scale_low_growth",
                    "large_scale_high_layers",
                    "large_scale_high_growth",
                    "range_low",
                    "range_high",
                    "rejection_maps",
                    "map_range_rejection",
                    "evaluate_noise",
                    "common_area_share",
                    "crop_to_common_area",
                    "region",
                    "local_normalisation",
                    "local_rejection",
                    "local_output",
                    "local_fallback"});
    IntegrationOptions options;
    const auto pick = [&](const char* name, const QString& fallback, auto parse,
                          const std::vector<std::string_view>& allowed) {
        const QString text = arguments.string(name, fallback);
        const auto value = parse(text.toStdString());
        if (!value && arguments.ok()) {
            QStringList list;
            for (const std::string_view entry : allowed) {
                list << to_qstring(entry);
            }
            arguments.error = QStringLiteral("\"%1\" must be one of %2, not \"%3\".")
                                  .arg(QLatin1String(name), list.join(QStringLiteral(", ")), text);
        }
        return value;
    };
    if (const auto value =
            pick("combination", QStringLiteral("average"), &integration_combination_from,
                 integration_combination_identifiers())) {
        options.combination = *value;
    }
    if (const auto value =
            pick("normalisation", QStringLiteral("additive_with_scaling"),
                 &integration_normalisation_from, integration_normalisation_identifiers())) {
        options.output_normalisation = *value;
    }
    if (const auto value =
            pick("rejection_normalisation", QStringLiteral("additive_with_scaling"),
                 &integration_normalisation_from, integration_normalisation_identifiers())) {
        options.rejection_normalisation = *value;
    }
    if (const auto value = pick("scale_estimator", QStringLiteral("biweight_midvariance"),
                                &scale_estimator_from, scale_estimator_identifiers())) {
        options.scale_estimator = *value;
    }
    if (const auto value = pick("weights", QStringLiteral("noise"), &integration_weighting_from,
                                integration_weighting_identifiers())) {
        options.weighting = *value;
    }
    if (const auto value = pick("rejection", QStringLiteral("winsorised_sigma_clipping"),
                                &integration_rejection_from, integration_rejection_identifiers())) {
        options.rejection = *value;
    }
    options.weight_formula =
        arguments.string("weight_formula", to_qstring(options.weight_formula)).toStdString();
    options.weight_keyword = arguments.string("weight_keyword", QString()).toStdString();
    options.minimum_weight = arguments.number("minimum_weight", options.minimum_weight, 0.0, 0.99);
    if (const auto value = pick("weight_overshoot", QStringLiteral("none"), &weight_overshoot_from,
                                weight_overshoot_identifiers())) {
        options.weight_overshoot = *value;
    }
    options.weight_overshoot_limit =
        arguments.number("weight_overshoot_limit", options.weight_overshoot_limit, 2.0, 1000.0);
    options.sigma_low = arguments.number("sigma_low", options.sigma_low, 0.1, 10.0);
    options.sigma_high = arguments.number("sigma_high", options.sigma_high, 0.1, 10.0);
    options.min_max_low = static_cast<std::size_t>(arguments.integer("min_max_low", 1, 0, 100));
    options.min_max_high = static_cast<std::size_t>(arguments.integer("min_max_high", 1, 0, 100));
    options.percentile_low = arguments.number("percentile_low", options.percentile_low, 0.0, 1.0);
    options.percentile_high =
        arguments.number("percentile_high", options.percentile_high, 0.0, 1.0);
    options.clip_low = arguments.boolean("clip_low", true);
    options.clip_high = arguments.boolean("clip_high", true);
    options.sensor_gain = arguments.number("sensor_gain", options.sensor_gain, 0.001, 1000.0);
    options.sensor_gain_from_header = arguments.boolean("sensor_gain_from_header", false);
    options.sensor_read_noise =
        arguments.number("sensor_read_noise", options.sensor_read_noise, 0.0, 1000.0);
    options.sensor_scale_noise =
        arguments.number("sensor_scale_noise", options.sensor_scale_noise, 0.0, 1.0);
    options.sensor_full_scale =
        arguments.number("sensor_full_scale", options.sensor_full_scale, 1.0, 4294967295.0);
    const auto& cutoff = std::get<RealParameter>(
        starbench::integration_declaration().find_parameter("winsorisation_cutoff")->kind);
    options.winsorisation_cutoff =
        arguments.number("winsorisation_cutoff", cutoff.default_value, cutoff.minimum,
                         cutoff.maximum, cutoff.minimum_positive);
    options.linear_fit_low = arguments.number("linear_fit_low", options.linear_fit_low, 0.1, 20.0);
    options.linear_fit_high =
        arguments.number("linear_fit_high", options.linear_fit_high, 0.1, 20.0);
    options.esd_outliers = arguments.number("esd_outliers", options.esd_outliers, 0.01, 1.0);
    options.esd_significance =
        arguments.number("esd_significance", options.esd_significance, 0.001, 0.5);
    options.esd_low_relaxation =
        arguments.number("esd_low_relaxation", options.esd_low_relaxation, 1.0, 10.0);
    {
        const QString sides = arguments.string("large_scale", QStringLiteral("none"));
        if (sides != QStringLiteral("none") && sides != QStringLiteral("low") &&
            sides != QStringLiteral("high") && sides != QStringLiteral("both") && arguments.ok()) {
            arguments.error = QStringLiteral("\"large_scale\" must be none, low, high or both, "
                                             "not \"%1\".")
                                  .arg(sides);
        }
        options.large_scale_low = sides == QStringLiteral("low") || sides == QStringLiteral("both");
        options.large_scale_high =
            sides == QStringLiteral("high") || sides == QStringLiteral("both");
        const auto count = [&](const char* name, std::size_t fallback, qint64 least, qint64 most) {
            return static_cast<std::size_t>(
                arguments.integer(name, static_cast<qint64>(fallback), least, most));
        };
        options.large_scale_low_layers =
            count("large_scale_low_layers", options.large_scale_low_layers, 1, 6);
        options.large_scale_low_growth =
            count("large_scale_low_growth", options.large_scale_low_growth, 0, 8);
        options.large_scale_high_layers =
            count("large_scale_high_layers", options.large_scale_high_layers, 1, 6);
        options.large_scale_high_growth =
            count("large_scale_high_growth", options.large_scale_high_growth, 0, 8);
    }
    // An absent range_low keeps the default limit at 0; null switches it off.
    const QJsonValue low = arguments.value("range_low");
    if (low.isNull()) {
        options.range_low = false;
    } else if (!low.isUndefined()) {
        options.range_low = true;
        options.range_low_limit = arguments.number("range_low", std::nullopt, -1e30, 1e30);
    }
    // Null, as for range_low, switches it off.
    if (const QJsonValue high = arguments.value("range_high");
        !high.isUndefined() && !high.isNull()) {
        options.range_high = true;
        options.range_high_limit = arguments.number("range_high", std::nullopt, -1e30, 1e30);
    }
    options.rejection_maps = arguments.boolean("rejection_maps", true);
    options.map_range_rejection = arguments.boolean("map_range_rejection", true);
    options.evaluate_noise = arguments.boolean("evaluate_noise", true);
    options.common_area_share =
        arguments.number("common_area_share", options.common_area_share, 1e-9, 1.0);
    options.crop_to_common_area = arguments.boolean("crop_to_common_area", false);
    options.local_rejection = arguments.boolean("local_rejection", true);
    options.local_output = arguments.boolean("local_output", true);
    options.local_fallback = arguments.boolean("local_fallback", false);
    const QString local_folder = arguments.has("local_normalisation")
                                     ? arguments.string("local_normalisation", std::nullopt)
                                     : QString();
    if (!local_folder.isEmpty() && local_folder != QStringLiteral("beside") &&
        !QDir::isAbsolutePath(local_folder) && arguments.ok()) {
        arguments.error = QStringLiteral("\"local_normalisation\" must be \"beside\" or an "
                                         "absolute folder, not \"%1\".")
                              .arg(local_folder);
    }
    const QJsonValue reference = arguments.value("reference");
    if (reference.isString()) {
        if (reference.toString() != QStringLiteral("best")) {
            arguments.error = QStringLiteral("\"reference\" must be the index of a frame or "
                                             "\"best\", not %1.")
                                  .arg(json_text(reference));
        }
        options.reference_highest_weight = true;
    } else {
        options.reference_frame =
            static_cast<std::size_t>(arguments.integer("reference", 0, 0, 1000000));
    }
    if (arguments.has("region")) {
        Arguments region(arguments.value("region").toObject());
        if (!arguments.value("region").isObject()) {
            arguments.error = QStringLiteral("\"region\" must be an object with x, y, width and "
                                             "height.");
        }
        region.only({"x", "y", "width", "height"});
        const qint64 x = region.integer("x", std::nullopt, 0, 1000000);
        const qint64 y = region.integer("y", std::nullopt, 0, 1000000);
        const qint64 width = region.integer("width", std::nullopt, 1, 1000000);
        const qint64 height = region.integer("height", std::nullopt, 1, 1000000);
        if (!region.ok() && arguments.ok()) {
            arguments.error = QStringLiteral("region: %1").arg(region.error);
        }
        options.region =
            IntegrationRegion{static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                              static_cast<std::size_t>(width), static_cast<std::size_t>(height)};
    }
    std::vector<std::filesystem::path> frames;
    const QJsonValue listed = arguments.value("frames");
    if (!listed.isArray() || listed.toArray().isEmpty()) {
        if (arguments.ok()) {
            arguments.error = QStringLiteral("\"frames\" must be a list of the absolute paths of "
                                             "the frames.");
        }
    } else {
        for (const QJsonValue& entry : listed.toArray()) {
            const QString path = entry.toString();
            if (!entry.isString() || !QDir::isAbsolutePath(path)) {
                if (arguments.ok()) {
                    arguments.error = QStringLiteral("Each frame must be an absolute path; %1 is "
                                                     "not.")
                                          .arg(json_text(entry));
                }
                break;
            }
            if (!QFileInfo(path).isFile()) {
                if (arguments.ok()) {
                    arguments.error =
                        QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(path));
                }
                break;
            }
            frames.push_back(to_path(QDir::cleanPath(path)));
        }
    }
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    // Local chosen as a normalisation without a folder: the data beside the frames.
    const bool local_chosen = options.output_normalisation == IntegrationNormalisation::local ||
                              options.rejection_normalisation == IntegrationNormalisation::local;
    if (!local_folder.isEmpty() || local_chosen) {
        try {
            options.local_normalisation = find_local_normalisation(
                frames, local_folder.isEmpty() || local_folder == QStringLiteral("beside")
                            ? std::filesystem::path()
                            : to_path(QDir::cleanPath(local_folder)));
        } catch (const std::exception& failure) {
            refuse(call, QString::fromStdString(failure.what()));
            return;
        }
    }
    workspace_.log().info(
        tr("%1 asks for the integration of %n frame(s).", nullptr, static_cast<int>(frames.size()))
            .arg(who(call.client)));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    const QPointer<Call> guarded(&call);
    workspace_.integrate(
        std::move(frames), options, cancel,
        [this, self = QPointer<McpTools>(this), guarded, client = call.client](McpIntegrated done) {
            // The tools (and their workspace) may be gone before the integration ends.
            if (self == nullptr) {
                return;
            }
            const SourceTexts english;
            if (done.failure) {
                const QString text =
                    done.failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The integration was cancelled; nothing was opened.")
                        : QStringLiteral("The integration failed: %1").arg(done.failure->message);
                workspace_.log().warning(tr("Integration for %1: %2").arg(who(client), text));
                if (guarded != nullptr && !guarded->finished()) {
                    guarded->finish(McpToolResult::failure(text));
                }
                return;
            }
            const QString summary = integration_summary(*done.report, done.seconds);
            workspace_.log().info(tr("Integration for %1: %2").arg(who(client), summary));
            for (const QString& line : integration_report_lines(*done.report)) {
                workspace_.log().info(line);
            }
            if (guarded == nullptr || guarded->finished()) {
                return;
            }
            QJsonArray ids;
            for (const int id : done.ids) {
                ids.append(id);
            }
            QJsonObject result = integration_info(*done.report, done.seconds);
            result.insert(QStringLiteral("images"), ids);
            const std::vector<McpImage> opened = images_with_ids(workspace_.images(), done.ids);
            guarded->finish(McpToolResult::data(with_opened_text(summary, opened),
                                                with_opened_images(std::move(result), opened)));
        });
}

// --- Drizzle Integration ------------------------------------------------------------------------

void McpTools::drizzle_frames(Call& call) {
    // The window's options, by their identifiers; the rest are the tool's own.
    QJsonObject options;
    for (auto entry = call.arguments.begin(); entry != call.arguments.end(); ++entry) {
        const QByteArray key = entry.key().toUtf8();
        if (key == "open_result") {
            refuse(call, QStringLiteral("drizzle_frames has no argument \"open_result\": it "
                                        "opens nothing; open the output with open_image."));
            return;
        }
        if (std::none_of(drizzle_arguments.begin(), drizzle_arguments.end(),
                         [&](const char* name) { return key == name; })) {
            options.insert(entry.key(), entry.value());
        }
    }
    auto parsed = mcp_parameters_from(drizzle_declaration(), options);
    if (const auto* problem = std::get_if<QString>(&parsed)) {
        refuse(call, *problem);
        return;
    }
    const ParameterSet parameters = std::get<ParameterSet>(std::move(parsed));
    Arguments arguments(call.arguments);
    const QString record_file = arguments.string("record", std::nullopt);
    const QString output = arguments.string("output", std::nullopt);
    const QString keyword = arguments.string("weight_keyword", QString());
    QString weight_map = arguments.string("weight_map_file", QString());
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (!QDir::isAbsolutePath(record_file) || !QFileInfo(record_file).isFile()) {
        refuse(call, QStringLiteral("record must be the absolute path of a file; there is no "
                                    "file \"%1\".")
                         .arg(QDir::toNativeSeparators(record_file)));
        return;
    }
    if (parameters.choice("weights") == "keyword" && keyword.trimmed().isEmpty()) {
        refuse(call, QStringLiteral("weights keyword needs weight_keyword."));
        return;
    }
    if (keyword.size() > 8) {
        refuse(call, QStringLiteral("weight_keyword is a header keyword of at most 8 characters, "
                                    "not \"%1\".")
                         .arg(keyword));
        return;
    }
    const bool overwrite = parameters.boolean("overwrite");
    if (const QString why = drizzle_output_problem(output, overwrite); !why.isEmpty()) {
        refuse(call, QStringLiteral("output: %1").arg(why));
        return;
    }
    DrizzleJob job;
    job.options = drizzle_options_from(parameters, keyword);
    if (job.options.weight_map) {
        if (weight_map.isEmpty()) {
            weight_map = drizzle_weight_map_path(output);
        }
        if (const QString why = drizzle_output_problem(weight_map, overwrite); !why.isEmpty()) {
            refuse(call, QStringLiteral("weight_map_file: %1").arg(why));
            return;
        }
        if (QDir::cleanPath(weight_map) == QDir::cleanPath(output)) {
            refuse(call, QStringLiteral("The weight map and the output must be different files."));
            return;
        }
        job.weight_map = to_path(QDir::cleanPath(weight_map));
    }
    try {
        job.record = read_registration_record(to_path(QDir::cleanPath(record_file)));
    } catch (const std::exception& error) {
        refuse(call, QStringLiteral("The record cannot be read: %1").arg(to_qstring(error.what())));
        return;
    }
    if (const QString why = drizzle_input_problem(output, record_file, job.record);
        !why.isEmpty()) {
        refuse(call, QStringLiteral("output: %1").arg(why));
        return;
    }
    if (job.options.weight_map) {
        if (const QString why = drizzle_input_problem(weight_map, record_file, job.record);
            !why.isEmpty()) {
            refuse(call, QStringLiteral("weight_map_file: %1").arg(why));
            return;
        }
    }
    job.record_folder = to_path(QDir::cleanPath(record_file)).parent_path();
    job.output = to_path(QDir::cleanPath(output));
    job.overwrite = overwrite;

    const QString shown = QDir::toNativeSeparators(QDir::cleanPath(output));
    workspace_.log().info(
        tr("%1 drizzles %n frame(s) into %2.", nullptr, static_cast<int>(job.record.frames.size()))
            .arg(who(call.client), shown));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_drizzle(
        workspace_.pool(), &call, std::move(job), cancel,
        [this, &call](DrizzleOutcome outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The drizzle was cancelled; no file was written.")
                        : QStringLiteral("The drizzle could not run: %1").arg(failure->message);
                workspace_.log().warning(
                    tr("Drizzle Integration for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const DrizzleResult& made = std::get<DrizzleResult>(outcome);
            const QString summary = drizzle_summary(made.report, made.seconds);
            workspace_.log().info(
                tr("Drizzle Integration for %1: %2").arg(who(call.client), summary));
            for (const QString& line : drizzle_report_lines(made.report)) {
                workspace_.log().info(line);
            }
            call.finish(McpToolResult::data(summary, drizzle_report_json(made)));
        },
        {}, IntegrationDevice{workspace_.devices().current(), workspace_.devices().pool()});
}

// --- Astrometry ---------------------------------------------------------------------------------

void McpTools::plate_solve(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only(
        {"image", "ra", "dec", "pixel_scale", "search_radius", "distortion_order", "blind"});
    PlateSolveJob job;
    const QString blind = arguments.string("blind", QStringLiteral("when_needed"));
    if (const auto mode = blind_solve_mode_from(blind.toStdString())) {
        job.blind = *mode;
    } else if (arguments.ok()) {
        refuse(call, QStringLiteral("blind must be \"when_needed\", \"always\" or \"off\", not "
                                    "\"%1\".")
                         .arg(blind));
        return;
    }
    job.search_radius = arguments.number("search_radius", 2.0, 0.0, 90.0);
    const qint64 order = arguments.integer("distortion_order", 2, 0, 5);
    const std::optional<double> scale =
        arguments.has("pixel_scale")
            ? std::optional<double>(arguments.number("pixel_scale", std::nullopt, 0.01, 3600.0))
            : std::nullopt;
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (order == 1) {
        refuse(call, QStringLiteral("distortion_order must be 0 (none) or 2 to 5, not 1."));
        return;
    }
    job.distortion_order = static_cast<int>(order);
    const std::optional<McpImage> image = image_argument(call);
    if (!image) {
        return;
    }
    const Document& document = image->session->document();
    job.hint = hint_from_metadata(document.metadata());
    if (const auto solution = read_world_coordinates(document.metadata()).solution) {
        job.hint.centre = solution->field_centre(document.width(), document.height());
        job.hint.pixel_scale = solution->pixel_scale();
        job.hint.scale_factors.clear();
    }
    if (arguments.has("ra") || arguments.has("dec")) {
        const auto text = [&](const char* name) {
            const QJsonValue value = arguments.value(name);
            return value.isDouble() ? QString::number(value.toDouble(), 'g', 17) : value.toString();
        };
        const auto centre = parse_sky_position(text("ra"), text("dec"));
        if (!centre) {
            refuse(call, QStringLiteral("ra and dec go together: the right ascension in degrees "
                                        "(a number) or hours (\"10 00 00\"), the declination in "
                                        "degrees (a number or \"+30 00 00\")."));
            return;
        }
        job.hint.centre = centre;
    }
    if (scale) {
        job.hint.pixel_scale = scale;
        job.hint.scale_factors.clear();
    }
    if (!job.hint.centre && job.blind == BlindSolveMode::off) {
        refuse(call, QStringLiteral("%1 has no centre in its header keywords; give ra and dec, "
                                    "or a blind solve.")
                         .arg(image->session->name()));
        return;
    }
    workspace_.log().info(
        tr("%1 asks for the plate solve of %2.").arg(who(call.client), image->session->name()));
    const QPointer<Call> guarded(&call);
    call.on_cancel = [this] { workspace_.cancel_plate_solve(); };
    const int id = image->id;
    workspace_.plate_solve(id, job, [this, guarded, id](const PlateSolveOutcome& outcome) {
        const SourceTexts english;
        if (guarded == nullptr || guarded->finished()) {
            return;
        }
        if (!outcome.applied || !outcome.result || !outcome.result->solution) {
            guarded->finish(McpToolResult::failure(outcome.message));
            return;
        }
        const PlateSolution& solution = *outcome.result->solution;
        QJsonObject result{
            {QStringLiteral("image"), id},
            {QStringLiteral("stars_matched"), static_cast<qint64>(solution.matches.size())},
            {QStringLiteral("stars_found"), static_cast<qint64>(outcome.result->detected_stars)},
            {QStringLiteral("rms_arcsec"), solution.rms_arcsec},
            {QStringLiteral("rms_pixels"), solution.rms_pixels},
            {QStringLiteral("catalogue_depth"), solution.fit_stars.depth},
            {QStringLiteral("search_depth"), solution.fit_stars.search_depth},
            {QStringLiteral("catalogue_source"),
             QString::fromStdString(plate_fit_source_text(solution.fit_stars))},
            {QStringLiteral("hint_offset"), finite_json(solution.hint_offset)}};
        if (const auto& position = outcome.result->blind) {
            result.insert(QStringLiteral("blind_solver"), QString::fromStdString(position->solver));
        }
        for (const McpImage& open : workspace_.images()) {
            if (open.id == id) {
                if (const auto info = solution_info(open.session->document())) {
                    result.insert(QStringLiteral("solution"), *info);
                }
            }
        }
        guarded->finish(McpToolResult::data(outcome.message, result));
    });
}

// --- Star Alignment -----------------------------------------------------------------------------

void McpTools::register_frames(Call& call) {
    // The reference is a file here: an open image as the reference is the window's choice.
    if (call.arguments.contains(QStringLiteral("reference_image"))) {
        refuse(call, QStringLiteral("register_frames has no argument reference_image: give the "
                                    "reference as a file with reference."));
        return;
    }
    // The window's options, by their identifiers; the rest are the tool's own.
    QJsonObject options;
    for (auto entry = call.arguments.begin(); entry != call.arguments.end(); ++entry) {
        const QByteArray key = entry.key().toUtf8();
        if (std::none_of(alignment_arguments.begin(), alignment_arguments.end(),
                         [&](const char* name) { return key == name; })) {
            options.insert(entry.key(), entry.value());
        }
    }
    auto parsed = mcp_parameters_from(star_alignment_source_declaration(), options);
    if (const auto* problem = std::get_if<QString>(&parsed)) {
        refuse(call, *problem);
        return;
    }
    ParameterSet parameters = std::get<ParameterSet>(std::move(parsed));
    Arguments arguments(call.arguments);
    const QString folder = arguments.string("folder", std::nullopt);
    const QString suffix = arguments.string("suffix", QStringLiteral("_registered"));
    const bool stop_on_error = arguments.boolean("stop_on_error", false);
    const QJsonValue listed = arguments.value("frames");
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const auto input_problem = [](const QString& path) -> std::optional<QString> {
        if (!QDir::isAbsolutePath(path)) {
            return QStringLiteral("The path must be absolute; \"%1\" is not.").arg(path);
        }
        const QFileInfo info(QDir::cleanPath(path));
        if (!info.isFile() || !info.isReadable()) {
            return QStringLiteral("There is no file %1 that can be read.")
                .arg(QDir::toNativeSeparators(path));
        }
        return std::nullopt;
    };
    if (!listed.isArray() || listed.toArray().isEmpty() || listed.toArray().size() > most_frames) {
        refuse(call, QStringLiteral("\"frames\" must be a list of 1 to %1 absolute paths.")
                         .arg(most_frames));
        return;
    }
    std::vector<std::filesystem::path> frames;
    for (const QJsonValue& value : listed.toArray()) {
        if (!value.isString()) {
            refuse(call, QStringLiteral("Each frame must be an absolute path; %1 is not.")
                             .arg(json_text(value)));
            return;
        }
        if (const auto why = input_problem(value.toString())) {
            refuse(call, *why);
            return;
        }
        frames.push_back(to_path(QDir::cleanPath(value.toString())));
    }
    std::optional<std::filesystem::path> reference;
    if (arguments.has("reference")) {
        const QString path = arguments.string("reference", std::nullopt);
        if (const auto why = input_problem(path)) {
            refuse(call, QStringLiteral("reference: %1").arg(*why));
            return;
        }
        reference = to_path(QDir::cleanPath(path));
        parameters.set("reference", std::string("marked"));
    }
    if (!QDir::isAbsolutePath(folder)) {
        refuse(call,
               QStringLiteral("The folder must be an absolute path; \"%1\" is not.").arg(folder));
        return;
    }
    const QFileInfo folder_info(QDir::cleanPath(folder));
    if (folder_info.exists() && !folder_info.isDir()) {
        refuse(
            call,
            QStringLiteral("%1 exists and is not a folder.").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    if (suffix.trimmed().isEmpty() || suffix.contains(QLatin1Char('/')) ||
        suffix.contains(QLatin1Char('\\'))) {
        refuse(call, QStringLiteral("The suffix must not be empty or contain a folder "
                                    "separator."));
        return;
    }
    const RegistrationOptions options_made = star_alignment_options_from(parameters, reference);
    RegistrationOutput output =
        star_alignment_output_from(parameters, to_path(QDir::cleanPath(folder)), suffix.trimmed());
    output.stop_on_error = stop_on_error;

    const QString shown_folder = QDir::toNativeSeparators(QDir::cleanPath(folder));
    workspace_.log().info(
        tr("%1 aligns %n frame(s) into %2.", nullptr, static_cast<int>(frames.size()))
            .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_star_alignment(
        workspace_.pool(), &call, std::move(frames), options_made, output, cancel,
        [this, &call, shown_folder](StarAlignmentOutcome outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The alignment was cancelled. Results finished before "
                                         "stay in %1; none is left half written.")
                              .arg(shown_folder)
                        : QStringLiteral("The alignment could not run: %1").arg(failure->message);
                workspace_.log().warning(
                    tr("Star Alignment for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const StarAlignmentResult& made = std::get<StarAlignmentResult>(outcome);
            const QString summary = star_alignment_summary(made.report, made.seconds);
            workspace_.log().info(tr("Star Alignment for %1: %2").arg(who(call.client), summary));
            for (const QString& line : star_alignment_report_lines(made.report)) {
                workspace_.log().info(line);
            }
            call.finish(frame_result(summary, alignment_report_json(made.report),
                                     made.report.registered, made.report.failed));
        },
        {}, IntegrationDevice{workspace_.devices().current(), workspace_.devices().pool()});
}

// --- Calibration --------------------------------------------------------------------------------

namespace {

/// Reads calibrate_frames' cosmetic_correction into options; the reason to refuse, or nothing.
/// The settings of line_pattern of cosmetic_correct_frames into options; why they are wrong.
std::optional<QString> read_line_pattern(const QJsonObject& settings, LinePatternOptions& options) {
    Arguments arguments(settings);
    arguments.only({"lines", "partial", "partial_limit", "pieces", "protection", "background_scale",
                    "per_colour"});
    const QString lines =
        arguments.string("lines", to_qstring(pattern_lines_identifier(options.lines)));
    options.partial = arguments.boolean("partial", options.partial);
    options.partial_limit = arguments.number("partial_limit", options.partial_limit, 4.0, 50.0);
    options.pieces = static_cast<std::size_t>(
        arguments.integer("pieces", static_cast<qint64>(options.pieces), 1, 16));
    options.protection = arguments.number("protection", options.protection, 1.5, 10.0);
    options.background_scale =
        arguments.number("background_scale", options.background_scale, 16.0, 1024.0);
    options.per_cfa_place = arguments.boolean("per_colour", options.per_cfa_place);
    if (!arguments.ok()) {
        return arguments.error;
    }
    const auto found = pattern_lines_from_identifier(lines.toStdString());
    if (!found) {
        return QStringLiteral("lines must be both, rows or columns, not \"%1\".").arg(lines);
    }
    options.lines = *found;
    return std::nullopt;
}

/// dark is the calibration's master dark; problem says why a path is no input file.
std::optional<QString>
read_calibration_cosmetic(const QJsonObject& settings,
                          const std::optional<std::filesystem::path>& dark,
                          const std::function<std::optional<QString>(const QString&)>& problem,
                          CosmeticCorrectionOptions& options) {
    Arguments arguments(settings);
    arguments.only({"from_master_dark", "dark_hot_sigma", "dark_cold_sigma", "dark_hot_level",
                    "dark_column_sigma", "defect_map", "defect_list", "detect", "series",
                    "hot_sigma", "cold_sigma", "star_fwhm", "cfa_star_test", "neighbours"});
    const bool from_dark = arguments.boolean("from_master_dark", false);
    options.dark.hot_sigma =
        arguments.number("dark_hot_sigma", options.dark.hot_sigma, 0.0, 1000.0);
    options.dark.cold_sigma =
        arguments.number("dark_cold_sigma", options.dark.cold_sigma, 0.0, 1000.0);
    options.dark.column_sigma =
        arguments.number("dark_column_sigma", options.dark.column_sigma, 0.0, 1000.0);
    if (arguments.has("dark_hot_level")) {
        options.dark_hot_level = arguments.number("dark_hot_level", std::nullopt, 0.0, 1e9);
    }
    options.detect = arguments.boolean("detect", true);
    options.series = arguments.boolean("series", true);
    auto& detection = options.detection;
    detection.hot_sigma = arguments.number("hot_sigma", detection.hot_sigma, 0.0, 1000.0);
    detection.cold_sigma = arguments.number("cold_sigma", detection.cold_sigma, 0.0, 1000.0);
    detection.star_fwhm = arguments.star_fwhm("star_fwhm", detection.star_fwhm);
    detection.cfa_star_test = arguments.boolean("cfa_star_test", true);
    const QString neighbours = arguments.string(
        "neighbours", to_qstring(defect_neighbours_identifier(options.neighbours)));
    if (!arguments.ok()) {
        return arguments.error;
    }
    const auto neighbours_found = defect_neighbours_from_identifier(neighbours.toStdString());
    if (!neighbours_found) {
        return QStringLiteral("neighbours must be automatic, adjacent or cfa, not \"%1\".")
            .arg(neighbours);
    }
    options.neighbours = *neighbours_found;
    if (from_dark) {
        if (!dark) {
            return QStringLiteral("from_master_dark needs master_dark.");
        }
        options.master_dark = dark;
    }
    for (const auto& [name, source] : {std::pair{"defect_map", &options.defect_map},
                                       std::pair{"defect_list", &options.defect_list}}) {
        if (!arguments.has(name)) {
            continue;
        }
        const QString path = arguments.string(name, std::nullopt);
        if (!arguments.ok()) {
            return arguments.error;
        }
        if (const auto why = problem(path)) {
            return QStringLiteral("%1: %2").arg(QLatin1String(name), *why);
        }
        *source = to_path(QDir::cleanPath(path));
    }
    if (!options.master_dark && arguments.has("dark_hot_level")) {
        return QStringLiteral("dark_hot_level needs from_master_dark.");
    }
    try {
        check_cosmetic_correction(options);
    } catch (const std::exception& error) {
        return to_qstring(error.what());
    }
    return std::nullopt;
}

} // namespace

void McpTools::combine_frames(Call& call) {
    Arguments arguments(call.arguments);
    const QString output = arguments.string("output", std::nullopt);
    const QString subtract = arguments.string("subtract", QString());
    const QString normalisation = arguments.string("normalisation", QStringLiteral("none"));
    const QString overscan = arguments.string("overscan", QString());
    const bool overwrite = arguments.boolean("overwrite", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    QJsonObject parameters = call.arguments;
    for (const auto* key :
         {"frames", "output", "subtract", "normalisation", "overscan", "overwrite"})
        parameters.remove(QLatin1String(key));
    auto parsed = mcp_parameters_from(masters_declaration(), parameters);
    if (const auto* problem = std::get_if<QString>(&parsed)) {
        refuse(call, *problem);
        return;
    }
    auto options = masters_options(std::get<ParameterSet>(parsed));
    const auto mode = frame_normalisation_from_identifier(normalisation.toStdString());
    if (!mode) {
        refuse(call, QStringLiteral("Unknown frame normalisation."));
        return;
    }
    options.normalisation = *mode;
    options.overscan = overscan.toStdString();
    try {
        static_cast<void>(parse_overscan(options.overscan));
    } catch (const std::exception& error) {
        refuse(call, to_qstring(error.what()));
        return;
    }
    std::vector<std::filesystem::path> inputs;
    if (auto why = read_frame_paths(arguments, inputs)) {
        refuse(call, *why);
        return;
    }
    if (!subtract.isEmpty()) {
        if (auto why = input_file_problem(subtract)) {
            refuse(call, *why);
            return;
        }
        options.subtract = to_path(QDir::cleanPath(subtract));
    }
    const auto path = to_path(QDir::cleanPath(output));
    const auto format = format_from_extension(path);
    if (!QDir::isAbsolutePath(output) ||
        (format != FileFormat::fits && format != FileFormat::xisf)) {
        refuse(call, QStringLiteral("output must be an absolute FITS or XISF path."));
        return;
    }
    const auto same = [&](const std::filesystem::path& input) {
        std::error_code error;
        return input == path || std::filesystem::equivalent(path, input, error);
    };
    if (std::ranges::any_of(inputs, same) || (options.subtract && same(*options.subtract))) {
        refuse(call, QStringLiteral("The output must differ from every input."));
        return;
    }
    if (!overwrite && QFileInfo::exists(output)) {
        refuse(call,
               QStringLiteral("The output already exists. Choose another path or set overwrite."));
        return;
    }
    IntegrationDevice device{workspace_.devices().current(), workspace_.devices().pool()};
    workspace_.log().info(
        tr("%1 combines %n frame(s) into %2.", nullptr, static_cast<int>(inputs.size()))
            .arg(who(call.client), QDir::toNativeSeparators(output)));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<FrameCombinationReport>(
        workspace_.pool(), &call,
        [inputs = std::move(inputs), options, device, path, overwrite,
         cancel](const auto& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.cancel = cancel.get();
            const auto opened = open_integration_device(device);
            context.gpu.device = opened.gpu.get();
            auto combined = starbench::combine_frames(inputs, options, context.part(0.0, 0.9));
            if (context.cancel_requested())
                throw ProcessCancelled();
            SaveOptions save;
            save.sample_format = SampleFormat::float32;
            save.replace_existing = overwrite;
            starbench::save_image(combined.image, path, save, context.part(0.9, 1.0));
            if (!opened.unopened.isEmpty())
                combined.report.device_note = opened.unopened.toStdString();
            return std::move(combined.report);
        },
        [this, &call, output](Outcome<FrameCombinationReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const auto message = failure->kind == Failure::Kind::cancelled
                                         ? QStringLiteral("The frame combination was cancelled.")
                                         : failure->message;
                workspace_.log().warning(
                    tr("Frame combination for %1: %2").arg(who(call.client), message));
                call.finish(McpToolResult::failure(message));
                return;
            }
            const auto& report = std::get<FrameCombinationReport>(outcome);
            const auto summary =
                QStringLiteral("Combined %1 frames into %2.").arg(report.frames.size()).arg(output);
            workspace_.log().info(
                tr("Frame combination for %1: %2").arg(who(call.client), summary));
            call.finish(McpToolResult::data(
                summary, {{QStringLiteral("output"), output},
                          {QStringLiteral("combined"), static_cast<qint64>(report.frames.size())},
                          {QStringLiteral("rejection"),
                           to_qstring(frame_rejection_identifier(report.rejection))},
                          {QStringLiteral("normalisation"),
                           to_qstring(frame_normalisation_identifier(report.normalisation))},
                          {QStringLiteral("rejected_low"), counts_json(report.rejected_low)},
                          {QStringLiteral("rejected_high"), counts_json(report.rejected_high)},
                          {QStringLiteral("device_note"), to_qstring(report.device_note)},
                          {QStringLiteral("warnings"), report_strings(report.warnings)}}));
        });
}

void McpTools::make_superbias(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"master_bias", "output", "columns", "rows", "transform", "layers",
                    "exclude_large_scale", "trim", "overwrite"});
    SuperbiasOptions options;
    const QString bias = arguments.string("master_bias", std::nullopt);
    const QString output = arguments.string("output", std::nullopt);
    options.columns = arguments.boolean("columns", options.columns);
    options.rows = arguments.boolean("rows", options.rows);
    const QString transform = arguments.string(
        "transform", to_qstring(superbias_transform_identifier(options.transform)));
    options.layers =
        static_cast<std::size_t>(arguments.integer("layers", static_cast<qint64>(options.layers), 1,
                                                   static_cast<qint64>(max_superbias_layers)));
    options.exclude_large_scale =
        arguments.boolean("exclude_large_scale", options.exclude_large_scale);
    options.trim = arguments.number("trim", options.trim, 0.0, 0.4);
    const bool overwrite = arguments.boolean("overwrite", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const auto transform_found = superbias_transform_from_identifier(transform.toStdString());
    if (!transform_found) {
        refuse(call,
               QStringLiteral("transform must be median or starlet, not \"%1\".").arg(transform));
        return;
    }
    options.transform = *transform_found;
    try {
        check_superbias(options);
    } catch (const std::exception& error) {
        refuse(call, to_qstring(error.what()));
        return;
    }
    if (const auto why = input_file_problem(bias)) {
        refuse(call, QStringLiteral("master_bias: %1").arg(*why));
        return;
    }
    if (!QDir::isAbsolutePath(output)) {
        refuse(call,
               QStringLiteral("The output must be an absolute path; \"%1\" is not.").arg(output));
        return;
    }
    const std::filesystem::path bias_path = to_path(QDir::cleanPath(bias));
    const std::filesystem::path output_path = to_path(QDir::cleanPath(output));
    const QString shown = QDir::toNativeSeparators(QDir::cleanPath(output));
    workspace_.log().info(tr("%1 makes the superbias %2.").arg(who(call.client), shown));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<SuperbiasReport>(
        workspace_.pool(), &call,
        [bias_path, output_path, options, overwrite,
         cancel](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return write_superbias(bias_path, output_path, options, overwrite, context);
        },
        [this, &call, shown](Outcome<SuperbiasReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The superbias was cancelled; nothing was written.")
                        : QStringLiteral("The superbias could not be made: %1")
                              .arg(failure->message);
                workspace_.log().warning(tr("Superbias for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const SuperbiasReport& report = std::get<SuperbiasReport>(outcome);
            const auto numbers = [](const std::vector<double>& values) {
                QJsonArray array;
                for (const double value : values) {
                    array.append(finite_json(value));
                }
                return array;
            };
            const QString summary = QStringLiteral("Wrote the superbias %1.").arg(shown);
            workspace_.log().info(tr("Superbias for %1: %2").arg(who(call.client), summary));
            QJsonArray warnings;
            for (const std::string& warning : report.warnings) {
                warnings.append(to_qstring(warning));
                workspace_.log().warning(
                    tr("Superbias for %1: %2").arg(who(call.client), to_qstring(warning)));
            }
            call.finish(McpToolResult::data(
                summary,
                QJsonObject{{QStringLiteral("output"), shown},
                            {QStringLiteral("residual_noise"), numbers(report.residual_noise)},
                            {QStringLiteral("column_spread"), numbers(report.column_spread)},
                            {QStringLiteral("row_spread"), numbers(report.row_spread)},
                            {QStringLiteral("warnings"), warnings}}));
        });
}

void McpTools::calibrate_frames(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"lights",
                    "folder",
                    "master_bias",
                    "master_dark",
                    "master_flat",
                    "master_flat_dark",
                    "defect_map",
                    "dark_includes_bias",
                    "detect_dark_bias",
                    "dark_scaling",
                    "scale_dark",
                    "dark_optimisation_threshold",
                    "dark_optimisation_window",
                    "overscan",
                    "flat_normalisation",
                    "flat_trim",
                    "minimum_flat",
                    "input_pedestal",
                    "input_pedestal_keyword",
                    "input_pedestal_value",
                    "output_pedestal_mode",
                    "output_pedestal",
                    "automatic_pedestal_limit",
                    "clip",
                    "detect_data_numbers",
                    "skip_empty_frames",
                    "measure_noise",
                    "detect_defects",
                    "series_defects",
                    "cosmetic_correction",
                    "suffix",
                    "format",
                    "sample_format",
                    "existing",
                    "overwrite",
                    "stop_on_error"});
    CalibrationOptions options;
    CalibrationOutput output;
    const QString folder = arguments.string("folder", std::nullopt);
    options.dark_includes_bias = arguments.boolean("dark_includes_bias", true);
    options.detect_dark_bias = arguments.boolean("detect_dark_bias", false);
    const bool scale_dark = arguments.boolean("scale_dark", false);
    const QString dark_scaling = arguments.string(
        "dark_scaling", arguments.has("scale_dark") ? (scale_dark ? QStringLiteral("exposure_time")
                                                                  : QStringLiteral("none"))
                                                    : QStringLiteral("automatic"));
    options.dark_optimisation_threshold = arguments.number(
        "dark_optimisation_threshold", options.dark_optimisation_threshold, 0.0, 10.0);
    options.dark_optimisation_window =
        static_cast<std::size_t>(arguments.integer("dark_optimisation_window", 0, 0, 65536));
    const QString overscan = arguments.string("overscan", QString());
    const QString normalisation =
        arguments.string("flat_normalisation",
                         to_qstring(flat_normalisation_identifier(options.flat_normalisation)));
    options.flat_trim = arguments.number("flat_trim", options.flat_trim, 0.0, 0.5);
    options.minimum_flat = arguments.number("minimum_flat", options.minimum_flat, 0.0, 1.0);
    const QString input = arguments.string(
        "input_pedestal", to_qstring(input_pedestal_identifier(options.input_pedestal)));
    options.input_pedestal_keyword =
        arguments.string("input_pedestal_keyword", QStringLiteral("PEDESTAL")).toStdString();
    options.input_pedestal_value =
        arguments.number("input_pedestal_value", 0.0, 0.0, pedestal_data_numbers);
    const QString output_mode =
        arguments.string("output_pedestal_mode",
                         to_qstring(output_pedestal_identifier(options.output_pedestal_mode)));
    options.output_pedestal = arguments.number("output_pedestal", 0.0, 0.0, pedestal_data_numbers);
    options.automatic_pedestal_limit =
        arguments.number("automatic_pedestal_limit", options.automatic_pedestal_limit, 0.0, 0.05);
    options.clip = arguments.boolean("clip", true);
    options.detect_data_numbers = arguments.boolean("detect_data_numbers", true);
    options.skip_empty_frames = arguments.boolean("skip_empty_frames", true);
    options.measure_noise = arguments.boolean("measure_noise", true);
    options.detect_defects = arguments.boolean("detect_defects", false);
    options.series_defects = arguments.boolean("series_defects", false);
    output.suffix = arguments.string("suffix", QStringLiteral("_calibrated")).toStdString();
    const QString format = arguments.string("format", QStringLiteral("input"));
    const QString samples = arguments.string("sample_format", QStringLiteral("float32"));
    const bool overwrite = arguments.boolean("overwrite", false);
    const QString existing = arguments.string("existing", overwrite ? QStringLiteral("replace")
                                                                    : QStringLiteral("fail"));
    output.stop_on_error = arguments.boolean("stop_on_error", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    if (arguments.has("existing") && arguments.has("overwrite")) {
        refuse(call, QStringLiteral("Give existing or overwrite, not both."));
        return;
    }
    if (const auto found = existing_results_from_identifier(existing.toStdString())) {
        output.existing = *found;
    } else {
        refuse(call,
               QStringLiteral("existing must be fail, replace or skip, not \"%1\".").arg(existing));
        return;
    }
    const auto normalisation_found =
        flat_normalisation_from_identifier(normalisation.toStdString());
    const auto input_found = input_pedestal_from_identifier(input.toStdString());
    const auto output_found = output_pedestal_from_identifier(output_mode.toStdString());
    if (!normalisation_found) {
        refuse(call, QStringLiteral("flat_normalisation must be automatic, per_channel, "
                                    "per_cfa_colour or per_cfa_site, not \"%1\".")
                         .arg(normalisation));
        return;
    }
    if (!input_found || !output_found) {
        refuse(call, QStringLiteral("input_pedestal must be none, keyword or literal, and "
                                    "output_pedestal_mode literal or automatic."));
        return;
    }
    if (options.flat_trim >= 0.5 || options.minimum_flat <= 0.0) {
        refuse(call, QStringLiteral("flat_trim must be below 0.5 and minimum_flat above 0."));
        return;
    }
    const auto scaling_found = dark_scaling_from_identifier(dark_scaling.toStdString());
    if (!scaling_found) {
        refuse(call, QStringLiteral("dark_scaling must be automatic, optimise, exposure_time or "
                                    "none, not "
                                    "\"%1\".")
                         .arg(dark_scaling));
        return;
    }
    options.dark_scaling = *scaling_found;
    try {
        options.overscan = parse_overscan(overscan.toStdString());
    } catch (const ParameterError& error) {
        refuse(call, to_qstring(error.what()));
        return;
    }
    options.flat_normalisation = *normalisation_found;
    options.input_pedestal = *input_found;
    options.output_pedestal_mode = *output_found;
    if (format == QStringLiteral("fits")) {
        output.format = FileFormat::fits;
    } else if (format == QStringLiteral("xisf")) {
        output.format = FileFormat::xisf;
    } else if (format != QStringLiteral("input")) {
        refuse(call, QStringLiteral("format must be input, fits or xisf, not \"%1\".").arg(format));
        return;
    }
    if (samples == QStringLiteral("uint16")) {
        output.sample_format = SampleFormat::uint16;
    } else if (samples == QStringLiteral("uint32")) {
        output.sample_format = SampleFormat::uint32;
    } else if (samples != QStringLiteral("float32")) {
        refuse(call, QStringLiteral("sample_format must be float32, uint16 or uint32, not \"%1\".")
                         .arg(samples));
        return;
    }

    // Paths: absolute, and the inputs files that can be read.
    // Why a path is no input file that can be read, or nothing.
    const auto input_problem = [](const QString& path) -> std::optional<QString> {
        if (!QDir::isAbsolutePath(path)) {
            return QStringLiteral("The path must be absolute; \"%1\" is not.").arg(path);
        }
        const QFileInfo info(QDir::cleanPath(path));
        if (!info.exists()) {
            return QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(path));
        }
        if (!info.isFile() || !info.isReadable()) {
            return QStringLiteral("%1 is not a file that can be read.")
                .arg(QDir::toNativeSeparators(path));
        }
        return std::nullopt;
    };
    const QJsonValue lights_value = arguments.value("lights");
    if (!lights_value.isArray() || lights_value.toArray().isEmpty() ||
        lights_value.toArray().size() > most_lights) {
        refuse(
            call,
            QStringLiteral("lights must be an array of 1 to %1 absolute paths.").arg(most_lights));
        return;
    }
    std::vector<std::filesystem::path> lights;
    for (const QJsonValue& value : lights_value.toArray()) {
        if (!value.isString()) {
            refuse(
                call,
                QStringLiteral("lights must hold paths (strings), not %1.").arg(json_text(value)));
            return;
        }
        if (const auto why = input_problem(value.toString())) {
            refuse(call, *why);
            return;
        }
        lights.push_back(to_path(QDir::cleanPath(value.toString())));
    }
    for (const auto& [name, master] : {std::pair{"master_bias", &options.master_bias},
                                       std::pair{"master_dark", &options.master_dark},
                                       std::pair{"master_flat", &options.master_flat},
                                       std::pair{"master_flat_dark", &options.master_flat_dark},
                                       std::pair{"defect_map", &options.defect_map}}) {
        if (!arguments.has(name)) {
            continue;
        }
        const QString path = arguments.string(name, std::nullopt);
        if (!arguments.ok()) {
            refuse(call, arguments.error);
            return;
        }
        if (const auto why = input_problem(path)) {
            refuse(call, QStringLiteral("%1: %2").arg(QLatin1String(name), *why));
            return;
        }
        *master = to_path(QDir::cleanPath(path));
    }
    if (arguments.has("cosmetic_correction")) {
        const QJsonValue value = arguments.value("cosmetic_correction");
        if (!value.isObject()) {
            refuse(call, QStringLiteral("cosmetic_correction must be an object, not %1.")
                             .arg(json_text(value)));
            return;
        }
        if (options.defect_map || options.detect_defects || options.series_defects) {
            refuse(call, QStringLiteral("cosmetic_correction takes the place of defect_map and "
                                        "detect_defects, and of series_defects; give one or the "
                                        "other."));
            return;
        }
        CosmeticCorrectionOptions cosmetic;
        if (const auto why = read_calibration_cosmetic(value.toObject(), options.master_dark,
                                                       input_problem, cosmetic)) {
            refuse(call, QStringLiteral("cosmetic_correction: %1").arg(*why));
            return;
        }
        options.cosmetic_correction = std::move(cosmetic);
    }
    if (!QDir::isAbsolutePath(folder)) {
        refuse(call,
               QStringLiteral("The folder must be an absolute path; \"%1\" is not.").arg(folder));
        return;
    }
    const QFileInfo folder_info(QDir::cleanPath(folder));
    if (folder_info.exists() && !folder_info.isDir()) {
        refuse(
            call,
            QStringLiteral("%1 exists and is not a folder.").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    output.directory = to_path(QDir::cleanPath(folder));

    const QString shown_folder = QDir::toNativeSeparators(QDir::cleanPath(folder));
    workspace_.log().info(
        tr("%1 calibrates %n light(s) into %2.", nullptr, static_cast<int>(lights.size()))
            .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<CalibrationReport>(
        workspace_.pool(), &call,
        [lights = std::move(lights), options, output,
         cancel](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return starbench::calibrate_frames(lights, options, output, context);
        },
        [this, &call, shown_folder,
         sample_format = output.sample_format](Outcome<CalibrationReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The calibration was cancelled. Results finished before "
                                         "stay in %1; none is left half written.")
                              .arg(shown_folder)
                        : QStringLiteral("The calibration could not run: %1").arg(failure->message);
                workspace_.log().warning(tr("Calibration for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const CalibrationReport& report = std::get<CalibrationReport>(outcome);
            const QString summary =
                report.kept == 0
                    ? QStringLiteral("Calibrated %1, failed %2, skipped %3 of %4 light(s) into %5.")
                          .arg(report.calibrated)
                          .arg(report.failed)
                          .arg(report.skipped)
                          .arg(report.frames.size())
                          .arg(shown_folder)
                    : QStringLiteral("Calibrated %1, failed %2, skipped %3, kept the existing "
                                     "results of %4 of %5 light(s) in %6.")
                          .arg(report.calibrated)
                          .arg(report.failed)
                          .arg(report.skipped)
                          .arg(report.kept)
                          .arg(report.frames.size())
                          .arg(shown_folder);
            workspace_.log().info(tr("Calibration for %1: %2").arg(who(call.client), summary));
            call.finish(frame_result(summary, calibration_report_json(report, sample_format),
                                     report.calibrated, report.failed));
        });
}

void McpTools::normalise_frames(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"frames",
                    "folder",
                    "scale",
                    "samples_per_scale",
                    "match_brightness",
                    "outlier_rejection",
                    "frame_threshold",
                    "reference_threshold",
                    "lowest_usable",
                    "highest_usable",
                    "hot_pixel_radius",
                    "fill_spacing",
                    "faintest_star_snr",
                    "rejection_limit",
                    "growth",
                    "most_stars",
                    "saturation_level",
                    "least_stars",
                    "unmeasured_scale",
                    "reference",
                    "reference_frames",
                    "reference_criterion",
                    "reference_output",
                    "normalised_frames",
                    "normalised_suffix",
                    "truncate",
                    "overwrite"});
    LocalNormalisationOptions options;
    const QString folder = arguments.string("folder", std::nullopt);
    options.scale = arguments.number("scale", options.scale, 32.0, 8192.0);
    options.samples_per_scale = static_cast<std::size_t>(arguments.integer(
        "samples_per_scale", static_cast<qint64>(options.samples_per_scale), 1, 32));
    options.match_brightness = arguments.boolean("match_brightness", true);
    options.outlier_rejection = arguments.boolean("outlier_rejection", true);
    options.frame_threshold =
        arguments.number("frame_threshold", options.frame_threshold, 0.5, 50.0);
    options.reference_threshold =
        arguments.number("reference_threshold", options.reference_threshold, 0.5, 50.0);
    options.lowest_usable = arguments.number("lowest_usable", options.lowest_usable, 0.0, 1.0);
    options.highest_usable = arguments.number("highest_usable", options.highest_usable, 0.0, 1.0);
    options.hot_pixel_radius = static_cast<std::size_t>(
        arguments.integer("hot_pixel_radius", static_cast<qint64>(options.hot_pixel_radius), 0, 4));
    options.fill_spacing = static_cast<std::size_t>(
        arguments.integer("fill_spacing", static_cast<qint64>(options.fill_spacing), 8, 64));
    options.faintest_star_snr =
        arguments.number("faintest_star_snr", options.faintest_star_snr, 1.0, 1000.0);
    options.rejection_limit =
        arguments.number("rejection_limit", options.rejection_limit, 0.01, 1.0);
    options.stars.growth = arguments.number("growth", options.stars.growth, 0.55, 2.7);
    options.stars.most_stars = static_cast<std::size_t>(
        arguments.integer("most_stars", static_cast<qint64>(options.stars.most_stars), 1, 1000000));
    options.stars.saturation_level =
        arguments.number("saturation_level", options.stars.saturation_level, 0.01, 1.0);
    options.least_stars = static_cast<std::size_t>(
        arguments.integer("least_stars", static_cast<qint64>(options.least_stars), 3, 1000));
    const QString unmeasured = arguments.string("unmeasured_scale", QStringLiteral("skip"));
    const QString reference = arguments.string("reference", QStringLiteral("best_frames"));
    options.reference_frames = static_cast<std::size_t>(arguments.integer(
        "reference_frames", static_cast<qint64>(options.reference_frames), 3, 1000));
    const QString criterion =
        arguments.string("reference_criterion", QStringLiteral("star_signal"));
    const QString reference_output = arguments.has("reference_output")
                                         ? arguments.string("reference_output", std::nullopt)
                                         : QString();
    options.write_normalised_frames = arguments.boolean("normalised_frames", false);
    options.normalised_suffix =
        arguments.string("normalised_suffix", QStringLiteral("_n")).toStdString();
    options.truncate = arguments.boolean("truncate", true);
    options.overwrite = arguments.boolean("overwrite", false);
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    const auto unmeasured_found = unmeasured_scale_from(unmeasured.toStdString());
    if (!unmeasured_found) {
        refuse(call, QStringLiteral("unmeasured_scale must be skip, mark_invalid or offsets_only, "
                                    "not \"%1\".")
                         .arg(unmeasured));
        return;
    }
    options.unmeasured_scale = *unmeasured_found;
    const auto criterion_found = reference_criterion_from(criterion.toStdString());
    if (!criterion_found) {
        refuse(call, QStringLiteral("reference_criterion must be star_signal, psf_signal_weight "
                                    "or stars, not \"%1\".")
                         .arg(criterion));
        return;
    }
    options.reference_criterion = *criterion_found;
    if (!(options.lowest_usable < options.highest_usable)) {
        refuse(call, QStringLiteral("lowest_usable must lie below highest_usable."));
        return;
    }
    const auto reference_found = normalisation_reference_from(reference.toStdString());
    if (reference_found && *reference_found != NormalisationReference::file) {
        options.reference = *reference_found;
    } else if (QDir::isAbsolutePath(reference) && QFileInfo(reference).isFile()) {
        options.reference = NormalisationReference::file;
        options.reference_file = to_path(QDir::cleanPath(reference));
    } else {
        refuse(call, QStringLiteral("reference must be best_frames, best_frame or the absolute "
                                    "path of an image file, not \"%1\".")
                         .arg(reference));
        return;
    }
    if (!reference_output.isEmpty()) {
        const auto format = format_from_extension(to_path(reference_output));
        if (!QDir::isAbsolutePath(reference_output) || !format || !format_keeps_header(*format)) {
            refuse(call, QStringLiteral("reference_output must be an absolute path ending in "
                                        ".fits, .fit, .fts or .xisf, not \"%1\".")
                             .arg(reference_output));
            return;
        }
        options.reference_output = to_path(QDir::cleanPath(reference_output));
    }

    const QJsonValue listed = arguments.value("frames");
    if (!listed.isArray() || listed.toArray().isEmpty() ||
        listed.toArray().size() > most_normalised_frames) {
        refuse(call, QStringLiteral("frames must be an array of 1 to %1 absolute paths.")
                         .arg(most_normalised_frames));
        return;
    }
    std::vector<std::filesystem::path> frames;
    for (const QJsonValue& value : listed.toArray()) {
        const QString path = value.toString();
        if (!value.isString() || !QDir::isAbsolutePath(path)) {
            refuse(call, QStringLiteral("Each frame must be an absolute path; %1 is not.")
                             .arg(json_text(value)));
            return;
        }
        if (!QFileInfo(path).isFile()) {
            refuse(call,
                   QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(path)));
            return;
        }
        frames.push_back(to_path(QDir::cleanPath(path)));
    }
    if (!QDir::isAbsolutePath(folder)) {
        refuse(call,
               QStringLiteral("The folder must be an absolute path; \"%1\" is not.").arg(folder));
        return;
    }
    const QFileInfo folder_info(QDir::cleanPath(folder));
    if (folder_info.exists() && !folder_info.isDir()) {
        refuse(
            call,
            QStringLiteral("%1 exists and is not a folder.").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    options.output_directory = to_path(QDir::cleanPath(folder));

    const QString shown_folder = QDir::toNativeSeparators(QDir::cleanPath(folder));
    workspace_.log().info(
        tr("%1 normalises %n frame(s) locally into %2.", nullptr, static_cast<int>(frames.size()))
            .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<LocalNormalisationReport>(
        workspace_.pool(), &call,
        [frames = std::move(frames), options, cancel,
         device = IntegrationDevice{workspace_.devices().current(), workspace_.devices().pool()}](
            const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return normalise_on_device(frames, options, context, device);
        },
        [this, &call, shown_folder](Outcome<LocalNormalisationReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The local normalisation was cancelled. Data files "
                                         "finished before stay in %1; none is left half "
                                         "written.")
                              .arg(shown_folder)
                        : QStringLiteral("The local normalisation could not run: %1")
                              .arg(failure->message);
                workspace_.log().warning(
                    tr("Local normalisation for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const LocalNormalisationReport& report = std::get<LocalNormalisationReport>(outcome);
            const QString summary =
                QStringLiteral("Normalised %1, invalid %2, failed %3 of %4 frame(s) into %5; "
                               "reference: %6.")
                    .arg(report.normalised)
                    .arg(report.invalid)
                    .arg(report.failed)
                    .arg(report.frames.size())
                    .arg(shown_folder, to_qstring(report.reference));
            workspace_.log().info(
                tr("Local normalisation for %1: %2").arg(who(call.client), summary));
            call.finish(frame_result(summary, normalisation_report_json(report), report.normalised,
                                     report.failed));
        });
}

void McpTools::cosmetic_correct_frames(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"frames",
                    "folder",
                    "master_dark",
                    "dark_hot_sigma",
                    "dark_cold_sigma",
                    "dark_hot_level",
                    "dark_column_sigma",
                    "defect_map",
                    "defect_list",
                    "detect",
                    "series",
                    "hot_sigma",
                    "cold_sigma",
                    "star_fwhm",
                    "cfa_star_test",
                    "neighbours",
                    "line_pattern",
                    "suffix",
                    "format",
                    "sample_format",
                    "overwrite",
                    "stop_on_error"});
    CosmeticCorrectionOptions options;
    options.dark.hot_sigma =
        arguments.number("dark_hot_sigma", options.dark.hot_sigma, 0.0, 1000.0);
    options.dark.cold_sigma =
        arguments.number("dark_cold_sigma", options.dark.cold_sigma, 0.0, 1000.0);
    options.dark.column_sigma =
        arguments.number("dark_column_sigma", options.dark.column_sigma, 0.0, 1000.0);
    if (arguments.has("dark_hot_level")) {
        options.dark_hot_level = arguments.number("dark_hot_level", std::nullopt, 0.0, 1e9);
    }
    options.detect = arguments.boolean("detect", true);
    options.series = arguments.boolean("series", true);
    auto& detection = options.detection;
    detection.hot_sigma = arguments.number("hot_sigma", detection.hot_sigma, 0.0, 1000.0);
    detection.cold_sigma = arguments.number("cold_sigma", detection.cold_sigma, 0.0, 1000.0);
    detection.star_fwhm = arguments.star_fwhm("star_fwhm", detection.star_fwhm);
    detection.cfa_star_test = arguments.boolean("cfa_star_test", true);
    const QString neighbours = arguments.string(
        "neighbours", to_qstring(defect_neighbours_identifier(options.neighbours)));
    FrameBatch batch;
    if (const auto why = read_frame_batch(arguments, QStringLiteral("_cc"), batch)) {
        refuse(call, *why);
        return;
    }
    const auto neighbours_found = defect_neighbours_from_identifier(neighbours.toStdString());
    if (!neighbours_found) {
        refuse(call, QStringLiteral("neighbours must be automatic, adjacent or cfa, not \"%1\".")
                         .arg(neighbours));
        return;
    }
    options.neighbours = *neighbours_found;
    for (const auto& [name, source] : {std::pair{"master_dark", &options.master_dark},
                                       std::pair{"defect_map", &options.defect_map},
                                       std::pair{"defect_list", &options.defect_list}}) {
        if (!arguments.has(name)) {
            continue;
        }
        const QString path = arguments.string(name, std::nullopt);
        if (!arguments.ok()) {
            refuse(call, arguments.error);
            return;
        }
        if (const auto why = input_file_problem(path)) {
            refuse(call, QStringLiteral("%1: %2").arg(QLatin1String(name), *why));
            return;
        }
        *source = to_path(QDir::cleanPath(path));
    }
    if (!options.master_dark && arguments.has("dark_hot_level")) {
        refuse(call, QStringLiteral("dark_hot_level needs master_dark."));
        return;
    }
    if (arguments.has("line_pattern")) {
        const QJsonValue value = call.arguments.value(QStringLiteral("line_pattern"));
        if (!value.isObject()) {
            refuse(call, QStringLiteral("line_pattern must be an object."));
            return;
        }
        LinePatternOptions lines;
        if (const auto why = read_line_pattern(value.toObject(), lines)) {
            refuse(call, QStringLiteral("line_pattern: %1").arg(*why));
            return;
        }
        options.line_pattern = lines;
    }
    try {
        check_cosmetic_correction(options);
        check_cosmetic_sources(options);
    } catch (const std::exception& error) {
        refuse(call, to_qstring(error.what()));
        return;
    }
    CosmeticOutput output;
    output.directory = batch.directory;
    output.suffix = batch.suffix;
    output.format = batch.format;
    output.sample_format = batch.sample_format;
    output.overwrite = batch.overwrite;
    output.stop_on_error = batch.stop_on_error;

    const QString shown_folder = batch.shown_folder;
    workspace_.log().info(tr("%1 corrects the defective pixels of %n frame(s) into %2.", nullptr,
                             static_cast<int>(batch.frames.size()))
                              .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<CosmeticReport>(
        workspace_.pool(), &call,
        [frames = std::move(batch.frames), options, output,
         cancel](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return starbench::cosmetic_correct_frames(frames, options, output, context);
        },
        [this, &call, shown_folder,
         sample_format = output.sample_format](Outcome<CosmeticReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("The cosmetic correction was cancelled. Results finished "
                                         "before stay in %1; none is left half written.")
                              .arg(shown_folder)
                        : QStringLiteral("The cosmetic correction could not run: %1")
                              .arg(failure->message);
                workspace_.log().warning(
                    tr("Cosmetic correction for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const CosmeticReport& report = std::get<CosmeticReport>(outcome);
            const QString summary =
                QStringLiteral("Corrected %1, failed %2 of %3 frame(s) into %4.")
                    .arg(report.corrected)
                    .arg(report.failed)
                    .arg(report.frames.size())
                    .arg(shown_folder);
            workspace_.log().info(
                tr("Cosmetic correction for %1: %2").arg(who(call.client), summary));
            call.finish(frame_result(summary, cosmetic_report_json(report, sample_format),
                                     report.corrected, report.failed));
        });
}

void McpTools::debayer_frames(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"frames", "folder", "method", "pattern", "output", "measure_noise", "suffix",
                    "format", "sample_format", "overwrite", "stop_on_error"});
    DebayerOptions options;
    DebayerOutput output;
    const QString method =
        arguments.string("method", to_qstring(debayer_method_identifier(options.method)));
    const QString pattern = arguments.string("pattern", QStringLiteral("auto"));
    const QString kind =
        arguments.string("output", to_qstring(debayer_output_identifier(output.kind)));
    options.measure_noise = arguments.boolean("measure_noise", true);
    FrameBatch batch;
    if (const auto why = read_frame_batch(arguments, QStringLiteral("_debayered"), batch)) {
        refuse(call, *why);
        return;
    }
    const auto method_found = debayer_method_from_identifier(method.toStdString());
    if (!method_found) {
        refuse(call, QStringLiteral("method must be rcd, vng, bilinear or superpixel, not "
                                    "\"%1\".")
                         .arg(method));
        return;
    }
    options.method = *method_found;
    if (pattern != QStringLiteral("auto")) {
        options.pattern = parse_cfa_pattern(pattern.toStdString());
        if (!options.pattern) {
            refuse(call, QStringLiteral("pattern must be auto, RGGB, BGGR, GRBG or GBRG, not "
                                        "\"%1\".")
                             .arg(pattern));
            return;
        }
    }
    const auto kind_found = debayer_output_from_identifier(kind.toStdString());
    if (!kind_found) {
        refuse(call,
               QStringLiteral("output must be colour, channels or both, not \"%1\".").arg(kind));
        return;
    }
    output.kind = *kind_found;
    output.directory = batch.directory;
    output.suffix = batch.suffix;
    output.format = batch.format;
    output.sample_format = batch.sample_format;
    output.overwrite = batch.overwrite;
    output.stop_on_error = batch.stop_on_error;

    const QString shown_folder = batch.shown_folder;
    workspace_.log().info(
        tr("%1 debayers %n frame(s) into %2.", nullptr, static_cast<int>(batch.frames.size()))
            .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<DebayerReport>(
        workspace_.pool(), &call,
        [frames = std::move(batch.frames), options, output,
         cancel](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return starbench::debayer_frames(frames, options, output, context);
        },
        [this, &call, shown_folder,
         sample_format = output.sample_format](Outcome<DebayerReport> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? QStringLiteral("Debayering was cancelled. Results finished before stay "
                                         "in %1; none is left half written.")
                              .arg(shown_folder)
                        : QStringLiteral("Debayering could not run: %1").arg(failure->message);
                workspace_.log().warning(tr("Debayer for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const DebayerReport& report = std::get<DebayerReport>(outcome);
            const QString summary =
                QStringLiteral("Debayered %1, failed %2 of %3 frame(s) into %4.")
                    .arg(report.debayered)
                    .arg(report.failed)
                    .arg(report.frames.size())
                    .arg(shown_folder);
            workspace_.log().info(tr("Debayer for %1: %2").arg(who(call.client), summary));
            call.finish(frame_result(summary, debayer_report_json(report, sample_format),
                                     report.debayered, report.failed));
        });
}

void McpTools::preprocessing_arrangement(Call& call) {
    const QJsonObject& given = call.arguments;
    for (auto entry = given.begin(); entry != given.end(); ++entry) {
        static const QStringList known{
            QStringLiteral("arrangement"),     QStringLiteral("frames"),
            QStringLiteral("output_folder"),   QStringLiteral("preset"),
            QStringLiteral("settings"),        QStringLiteral("switches"),
            QStringLiteral("existing"),        QStringLiteral("intermediate"),
            QStringLiteral("memory"),          QStringLiteral("format"),
            QStringLiteral("compare_content"), QStringLiteral("file"),
            QStringLiteral("replace_file"),    QStringLiteral("left_out"),
            QStringLiteral("taken_back")};
        if (!known.contains(entry.key())) {
            refuse(call, QStringLiteral("unknown argument \"%1\"; this tool takes %2.")
                             .arg(entry.key(), known.join(QStringLiteral(", "))));
            return;
        }
    }
    pre::Arrangement arrangement;
    std::vector<std::string> remarks;
    if (given.contains(QStringLiteral("arrangement"))) {
        if (const auto why = read_arrangement_argument(given.value(QStringLiteral("arrangement")),
                                                       arrangement, remarks)) {
            refuse(call, *why);
            return;
        }
    }
    if (const auto why = change_arrangement(given, arrangement)) {
        refuse(call, *why);
        return;
    }
    if (const auto why = left_out_arguments(given, arrangement)) {
        refuse(call, *why);
        return;
    }
    QString file;
    if (given.contains(QStringLiteral("file"))) {
        const QJsonValue value = given.value(QStringLiteral("file"));
        const QJsonValue replace = given.value(QStringLiteral("replace_file"));
        if (!value.isString() || !QDir::isAbsolutePath(value.toString())) {
            refuse(call,
                   QStringLiteral("file must be an absolute path, not %1.").arg(json_text(value)));
            return;
        }
        if (!replace.isUndefined() && !replace.isBool()) {
            refuse(call, QStringLiteral("replace_file must be true or false, not %1.")
                             .arg(json_text(replace)));
            return;
        }
        file = QDir::cleanPath(value.toString());
        if (QFileInfo::exists(file) && !replace.toBool(false)) {
            refuse(call, QStringLiteral("%1 exists; pass replace_file true to replace it.")
                             .arg(QDir::toNativeSeparators(file)));
            return;
        }
    } else if (given.contains(QStringLiteral("replace_file"))) {
        refuse(call, QStringLiteral("replace_file goes with file."));
        return;
    }
    if (!file.isEmpty()) {
        try {
            pre::write_arrangement(arrangement, to_path(file));
        } catch (const std::exception& error) {
            refuse(call, to_qstring(error.what()));
            return;
        }
        workspace_.log().info(tr("%1 wrote an arrangement of Preprocessing to %2.")
                                  .arg(who(call.client), QDir::toNativeSeparators(file)));
    } else {
        workspace_.log().info(tr("%1 plans an arrangement of Preprocessing with %n frame(s).",
                                 nullptr, static_cast<int>(arrangement.frames.size()))
                                  .arg(who(call.client)));
    }
    run_in_background<pre::Plan>(
        workspace_.pool(), &call,
        [arrangement](const std::function<void(double)>& /*progress*/) {
            return checked_plan(arrangement);
        },
        [&call, arrangement, file, remarks](Outcome<pre::Plan> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(McpToolResult::failure(
                    QStringLiteral("The arrangement could not be planned: %1")
                        .arg(failure_message(*failure))));
                return;
            }
            const pre::Plan& plan = std::get<pre::Plan>(outcome);
            const QJsonObject planned = plan_object(plan);
            QJsonArray remark_texts;
            for (const std::string& remark : remarks) {
                remark_texts.append(to_qstring(remark));
            }
            const QJsonObject result{
                {QStringLiteral("arrangement"),
                 QJsonDocument::fromJson(
                     QByteArray::fromStdString(pre::arrangement_json(arrangement)))
                     .object()},
                {QStringLiteral("file"), file.isEmpty()
                                             ? QJsonValue(QJsonValue::Null)
                                             : QJsonValue(QDir::toNativeSeparators(file))},
                {QStringLiteral("remarks"), remark_texts},
                {QStringLiteral("plan"), planned}};
            call.finish(McpToolResult::data(QStringLiteral("An arrangement of %1 frame(s): %2")
                                                .arg(arrangement.frames.size())
                                                .arg(findings_summary(plan)),
                                            result));
        });
}

void McpTools::preprocessing_check(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"arrangement", "resume", "left_out", "taken_back"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    pre::Arrangement arrangement;
    std::vector<std::string> remarks;
    if (const auto why = checked_arrangement_argument(call.arguments, arrangement, remarks)) {
        refuse(call, *why);
        return;
    }
    workspace_.log().info(tr("%1 checks an arrangement of Preprocessing with %n frame(s).", nullptr,
                             static_cast<int>(arrangement.frames.size()))
                              .arg(who(call.client)));
    run_in_background<pre::Plan>(
        workspace_.pool(), &call,
        [arrangement](const std::function<void(double)>& /*progress*/) {
            return checked_plan(arrangement);
        },
        [&call, remarks](Outcome<pre::Plan> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                call.finish(McpToolResult::failure(
                    QStringLiteral("The arrangement could not be planned: %1")
                        .arg(failure_message(*failure))));
                return;
            }
            const pre::Plan& plan = std::get<pre::Plan>(outcome);
            QJsonObject result = plan_object(plan);
            QJsonArray remark_texts;
            for (const std::string& remark : remarks) {
                remark_texts.append(to_qstring(remark));
            }
            result.insert(QStringLiteral("remarks"), remark_texts);
            call.finish(McpToolResult::data((plan.runnable()
                                                 ? QStringLiteral("The arrangement can run: %1")
                                                 : QStringLiteral("The arrangement cannot run: %1"))
                                                .arg(findings_summary(plan)),
                                            result));
        });
}

void McpTools::preprocessing_run(Call& call) {
    Arguments arguments(call.arguments);
    arguments.only({"arrangement", "resume", "left_out", "taken_back"});
    if (!arguments.ok()) {
        refuse(call, arguments.error);
        return;
    }
    pre::Arrangement arrangement;
    std::vector<std::string> remarks;
    if (const auto why = checked_arrangement_argument(call.arguments, arrangement, remarks)) {
        refuse(call, *why);
        return;
    }
    // The star catalogue of Plate Solve, opened here as Plate Solve opens it; where it cannot be
    // opened, the steps that solve are not run, and the report says why.
    PreprocessingCatalogue catalogue;
    try {
        catalogue.catalogue = workspace_.star_catalogue();
    } catch (const std::exception& error) {
        catalogue.problem =
            QStringLiteral("The star catalogue cannot be used: %1").arg(to_qstring(error.what()));
    }
    // On the device of the Device menu, as the windows run their steps.
    const ComputeChoice choice = workspace_.devices().current();
    std::shared_ptr<GpuDevicePool> devices = workspace_.devices().pool();
    const QString shown_folder =
        QDir::toNativeSeparators(QString::fromStdString(arrangement.output_folder));
    workspace_.log().info(tr("%1 runs Preprocessing of %n frame(s) into %2.", nullptr,
                             static_cast<int>(arrangement.frames.size()))
                              .arg(who(call.client), shown_folder));
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    call.on_cancel = [cancel] { cancel->store(true); };
    run_in_background<PreprocessingOutcome>(
        workspace_.pool(), &call,
        [arrangement, cancel, choice, devices,
         catalogue](const std::function<void(double)>& progress) {
            PreprocessingOutcome outcome;
            outcome.plan = checked_plan(arrangement);
            if (!outcome.plan.runnable()) {
                return outcome;
            }
            ExecutionContext context;
            context.cancel = cancel.get();
            std::shared_ptr<GpuDevice> device;
            if (choice.gpu_index) {
                try {
                    device = devices->device(*choice.gpu_index);
                    context.gpu.device = device.get();
                } catch (const GpuError& error) {
                    outcome.device_note =
                        QStringLiteral("The GPU device could not be used, so the run took the "
                                       "CPU: %1")
                            .arg(to_qstring(error.what()));
                }
            }
            PreprocessingProgress observer(outcome.plan.steps.size(), progress);
            outcome.report =
                pre::run_plan(outcome.plan, context, &observer, catalogue.catalogue.get());
            return outcome;
        },
        [this, &call, shown_folder, catalogue](Outcome<PreprocessingOutcome> outcome) {
            const SourceTexts english;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text = QStringLiteral("Preprocessing could not run: %1")
                                         .arg(failure_message(*failure));
                workspace_.log().warning(
                    tr("Preprocessing for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const PreprocessingOutcome& ended = std::get<PreprocessingOutcome>(outcome);
            if (!ended.report) {
                const QString text =
                    QStringLiteral("Preprocessing did not start; nothing was written. %1\n%2")
                        .arg(findings_summary(ended.plan),
                             to_qstring(pre::findings_text(ended.plan.findings)));
                workspace_.log().warning(
                    tr("Preprocessing for %1: %2").arg(who(call.client), text));
                call.finish(McpToolResult::failure(text));
                return;
            }
            const pre::RunReport& report = *ended.report;
            QJsonObject result =
                QJsonDocument::fromJson(
                    QByteArray::fromStdString(pre::run_report_json(ended.plan, report)))
                    .object();
            result.insert(QStringLiteral("device_note"), ended.device_note);
            result.insert(QStringLiteral("catalogue_note"), catalogue.problem);
            if (!report.record_error.empty()) {
                const QString text =
                    QStringLiteral("The final state of the run could not be saved. %1")
                        .arg(to_qstring(report.record_error));
                workspace_.log().error(tr("Preprocessing for %1: %2").arg(who(call.client), text));
                McpToolResult answer = McpToolResult::data(text, result);
                answer.error = true;
                call.finish(std::move(answer));
                return;
            }
            std::size_t done = 0;
            std::size_t failed = 0;
            for (const pre::StepReport& step : report.steps) {
                if (step.state == pre::StepState::done) {
                    ++done;
                } else if (step.state == pre::StepState::failed ||
                           step.state == pre::StepState::done_with_failures) {
                    ++failed;
                }
            }
            const QString summary =
                report.cancelled
                    ? QStringLiteral("Preprocessing into %1 was cancelled after %2 of %3 "
                                     "step(s); the results of the steps done stay.")
                          .arg(shown_folder)
                          .arg(done)
                          .arg(report.steps.size())
                    : QStringLiteral("Preprocessing into %1: %2 of %3 step(s) done, %4 with "
                                     "failures or failed.")
                          .arg(shown_folder)
                          .arg(done)
                          .arg(report.steps.size())
                          .arg(failed);
            workspace_.log().info(tr("Preprocessing for %1: %2").arg(who(call.client), summary));
            McpToolResult answer = McpToolResult::data(summary, result);
            answer.error = report.cancelled || (done == 0 && failed > 0);
            call.finish(std::move(answer));
        });
}

} // namespace starbench::app
