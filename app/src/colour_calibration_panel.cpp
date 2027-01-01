// SPDX-License-Identifier: GPL-3.0-or-later

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/broadband_star_colour.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/flux_scale.h>
#include <starbench/spectral_curves.h>

#include "colour_calibration_panel.h"

#include "camera_suggestion_box.h"
#include "catalogue_settings_panel.h"
#include "dual_band_panel.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "histogram_plot.h"
#include "parameter_form.h"
#include "style.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace starbench::app {

namespace {

QString fixed(double value, int decimals) { return QString::number(value, 'f', decimals); }

QString factor_text(const std::array<double, 3>& factors) {
    return ColourCalibrationPanel::tr("Factors: red %1, green %2, blue %3")
        .arg(fixed(factors[0], 4), fixed(factors[1], 4), fixed(factors[2], 4));
}

void set_text_colour(QLabel& label, const QColor& colour) {
    QPalette colours = label.palette();
    colours.setColor(QPalette::WindowText, colour);
    label.setPalette(colours);
}

QLabel* text_label(QWidget* parent, const char* name) {
    auto* label = new QLabel(parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/// Whether the part keeps its room in the layout while it is hidden.
void retain_room(QWidget& part, bool retain) {
    QSizePolicy policy = part.sizePolicy();
    policy.setRetainSizeWhenHidden(retain);
    part.setSizePolicy(policy);
}

QString no_preview_text(std::string_view process) {
    if (process == duo_narrowband_identifier) {
        return ColourCalibrationPanel::tr(
            "Apply uses Gaia photometry or the sensor and filter alone. There is no live preview.");
    }
    const bool star_colour = process == broadband_star_colour_identifier;
    const bool flux = process == flux_calibration_identifier;
    if (flux) {
        return ColourCalibrationPanel::tr("No live preview: Apply asks the star catalogue, "
                                          "measures the stars and records their zero points.");
    }
    return star_colour
               ? ColourCalibrationPanel::tr("No live preview: Apply asks the star "
                                            "catalogue and measures the stars.")
               : ColourCalibrationPanel::tr(
                     "No live preview: Apply asks the star catalogue and fits the factors.");
}

/// The findings of Flux Calibration in the findings of a run; null for anything else.
const FluxCalibration* flux_of(const std::any& findings) {
    const auto* found = std::any_cast<std::shared_ptr<const FluxCalibration>>(&findings);
    return found == nullptr || *found == nullptr || (*found)->refusal ? nullptr : found->get();
}

/// The findings of Broadband Star Colour in the findings of a run; null for anything else.
const BroadbandStarColours* star_colours_of(const std::any& findings) {
    const auto* found = std::any_cast<std::shared_ptr<const BroadbandStarColours>>(&findings);
    return found == nullptr || *found == nullptr || (*found)->refusal ? nullptr : found->get();
}

/// The fit of the measured colours against the catalogue's that anchored them, in the form the
/// plot draws; null when the colours were not anchored on the catalogue.
std::shared_ptr<const CatalogueColourCalibration>
anchor_plot_of(const BroadbandStarColours& found) {
    if (found.anchor != ChannelAnchor::catalogue || found.anchor_fit.stars.empty()) {
        return nullptr;
    }
    auto fit = std::make_shared<CatalogueColourCalibration>();
    fit->report.fit = found.anchor_fit;
    fit->report.expected_from = found.anchor_from;
    for (std::size_t i = 0; i < found.anchor_from.size(); ++i) {
        fit->report.fit_index.push_back(i);
    }
    return fit;
}

/// Curves of a colour sensor that end before this, in nm, miss the near infrared the sensor
/// records behind clear glass.
constexpr double near_infrared = 750.0;

QString infrared_note_text(const QString& sensor, double last) {
    return ColourCalibrationPanel::tr(
               "The curves of %1 end at %2 nm, so the calibration counts no light beyond, as "
               "behind a UV/IR cut. Behind clear glass, red stars can look redder than it "
               "expects.")
        .arg(sensor, QString::number(std::lround(last)));
}

/// A point of the plot: a star's colour, expected and measured, whether the fit used it, and
/// where its expected colour comes from.
struct PlotPoint {
    double expected = 0.0;
    double measured = 0.0;
    bool used = false;
    ExpectedColour from = ExpectedColour::spectrum;
};

/// The points of one colour (0: red over green, 1: blue over green).
std::vector<PlotPoint> points_of(const CatalogueColourCalibration& fit, std::size_t colour) {
    const SpectralColourReport& report = fit.report;
    // Where the expected colours of each star of the fit come from.
    std::vector<ExpectedColour> from(report.fit.stars.size(), ExpectedColour::spectrum);
    for (std::size_t i = 0; i < report.fit_index.size() && i < report.expected_from.size(); ++i) {
        if (report.fit_index[i] < from.size()) {
            from[report.fit_index[i]] = report.expected_from[i];
        }
    }
    std::vector<PlotPoint> points;
    for (std::size_t entry = 0; entry < report.fit.stars.size(); ++entry) {
        const ColourFitStarResult& star = report.fit.stars[entry];
        if (star.usable && std::isfinite(star.expected[colour]) &&
            std::isfinite(star.measured[colour])) {
            points.push_back(
                {star.expected[colour], star.measured[colour], star.used[colour], from[entry]});
        }
    }
    return points;
}

/// A mark of the plot: a circle for a star with a spectrum, a square for a black body of its
/// colour index, a diamond for one through the field's relation.
void draw_mark(QPainter& painter, const QPointF& centre, qreal radius, ExpectedColour from) {
    if (from == ExpectedColour::black_body) {
        const qreal side = radius * 0.9;
        painter.drawRect(QRectF(centre.x() - side, centre.y() - side, 2.0 * side, 2.0 * side));
    } else if (from == ExpectedColour::field_relation) {
        const qreal reach = radius * 1.25;
        const std::array<QPointF, 4> corners{
            QPointF(centre.x(), centre.y() - reach), QPointF(centre.x() + reach, centre.y()),
            QPointF(centre.x(), centre.y() + reach), QPointF(centre.x() - reach, centre.y())};
        painter.drawPolygon(corners.data(), static_cast<int>(corners.size()));
    } else {
        painter.drawEllipse(centre, radius, radius);
    }
}

} // namespace

bool has_colour_calibration_panel(std::string_view identifier) {
    return identifier == colour_calibration_identifier || identifier == duo_narrowband_identifier ||
           identifier == broadband_star_colour_identifier ||
           identifier == flux_calibration_identifier;
}

QString flux_scale_summary(const FluxCalibration& found) {
    const FluxScaleReport& report = found.report;
    const std::size_t channels = report.channels.size();
    const std::array<QString, 3> names{ColourCalibrationPanel::tr("Red"),
                                       ColourCalibrationPanel::tr("Green"),
                                       ColourCalibrationPanel::tr("Blue")};
    QStringList lines;
    for (std::size_t c = 0; c < channels; ++c) {
        const FluxChannel& channel = report.channels[c];
        // The factor in microjanskys, the unit of the faint stars, for a sum of samples of 1.
        const QString text =
            ColourCalibrationPanel::tr("zero point %1 ± %2 mag (AB), %3 µJy per unit, at %4 nm")
                .arg(fixed(channel.zero_point, 3), fixed(channel.zero_point_error, 3),
                     QString::number(channel.factor * 1e6, 'g', 4),
                     QString::number(std::lround(channel.pivot_wavelength)));
        lines << (channels == 1 ? ColourCalibrationPanel::tr("Image: %1").arg(text)
                                : ColourCalibrationPanel::tr("%1: %2").arg(
                                      names[std::min<std::size_t>(c, 2)], text));
    }
    const auto left = static_cast<qint64>(
        std::count_if(report.stars.begin(), report.stars.end(), [](const FluxStar& star) {
            return !star.left_out.empty() && star.left_out != "off the relation";
        }));
    double scatter = 0.0;
    for (const FluxChannel& channel : report.channels) {
        scatter = std::max(scatter, channel.scatter);
    }
    lines << ColourCalibrationPanel::tr("Stars: %1 used (%2 with a spectrum, %3 through G and "
                                        "BP - RP), %4 rejected, %5 left out (G to %6); scatter "
                                        "%7 %")
                 .arg(static_cast<qint64>(report.used))
                 .arg(static_cast<qint64>(report.spectrum_used))
                 .arg(static_cast<qint64>(report.colour_index_used))
                 .arg(static_cast<qint64>(report.rejected))
                 .arg(left)
                 .arg(fixed(found.magnitude_limit, 1), fixed(scatter * 100.0, 1));
    QStringList sky;
    for (std::size_t c = 0; c < channels; ++c) {
        if (std::isfinite(report.channels[c].sky_brightness)) {
            sky << fixed(report.channels[c].sky_brightness, 2);
        }
    }
    if (!sky.isEmpty()) {
        lines << ColourCalibrationPanel::tr("Sky: %1 mag/arcsec² (the median of the image)")
                     .arg(sky.join(QStringLiteral(", ")));
    }
    return lines.join(QLatin1Char('\n'));
}

QJsonObject flux_scale_json(const std::any& findings) {
    const FluxCalibration* found = flux_of(findings);
    if (found == nullptr) {
        return {};
    }
    const FluxScaleReport& report = found->report;
    const auto number = [](double value) {
        return std::isfinite(value) ? QJsonValue(value) : QJsonValue();
    };
    QJsonArray channels;
    for (std::size_t c = 0; c < report.channels.size(); ++c) {
        const FluxChannel& channel = report.channels[c];
        channels.append(QJsonObject{
            {QStringLiteral("zero_point"), channel.zero_point},
            {QStringLiteral("zero_point_error"), channel.zero_point_error},
            {QStringLiteral("jansky_per_unit"), channel.factor},
            {QStringLiteral("pivot_wavelength_nm"), number(channel.pivot_wavelength)},
            {QStringLiteral("passband"), c < found->scale.channels.size()
                                             ? to_qstring(found->scale.channels[c].passband)
                                             : QString()},
            {QStringLiteral("slope"), number(channel.slope)},
            {QStringLiteral("scatter"), channel.scatter},
            {QStringLiteral("aperture_correction"), channel.aperture_correction},
            {QStringLiteral("sky_brightness"), number(channel.sky_brightness)}});
    }
    QJsonArray warnings;
    for (const std::string& warning : found->warnings) {
        warnings.append(to_qstring(warning));
    }
    return QJsonObject{
        {QStringLiteral("system"), QStringLiteral("AB")},
        {QStringLiteral("pixel_scale"), found->scale.pixel_scale},
        {QStringLiteral("channels"), channels},
        {QStringLiteral("stars_used"), static_cast<qint64>(report.used)},
        {QStringLiteral("stars_rejected"), static_cast<qint64>(report.rejected)},
        {QStringLiteral("spectrum_stars_used"), static_cast<qint64>(report.spectrum_used)},
        {QStringLiteral("colour_index_stars_used"), static_cast<qint64>(report.colour_index_used)},
        {QStringLiteral("warnings"), warnings}};
}

QString star_colour_summary(const BroadbandStarColours& found) {
    const auto count = [&found](StarColourSource source) {
        return static_cast<qint64>(found.counts[static_cast<std::size_t>(source)]);
    };
    QStringList lines;
    lines << ColourCalibrationPanel::tr("Stars: %1 found; %2 from spectra, %3 through the "
                                        "field's relation of BP - RP, %4 as black bodies of "
                                        "BP - RP, %5 measured in the image")
                 .arg(static_cast<qint64>(found.stars.size()))
                 .arg(count(StarColourSource::spectrum))
                 .arg(count(StarColourSource::field_relation))
                 .arg(count(StarColourSource::black_body))
                 .arg(count(StarColourSource::measured));
    const qint64 others = count(StarColourSource::median) + count(StarColourSource::white);
    if (others > 0 || count(StarColourSource::unchanged) > 0) {
        lines << ColourCalibrationPanel::tr("Without a colour: %1 took the median or white, %2 "
                                            "were left as they are")
                     .arg(others)
                     .arg(count(StarColourSource::unchanged));
    }
    if (found.catalogue_asked) {
        lines << ColourCalibrationPanel::tr("Catalogue to G %1: %2 stars in the image, %3 "
                                            "matched, %4 with a spectrum")
                     .arg(fixed(found.magnitude_limit, 1))
                     .arg(static_cast<qint64>(found.catalogue_stars))
                     .arg(static_cast<qint64>(found.matched))
                     .arg(static_cast<qint64>(found.spectra));
    }
    if (count(StarColourSource::measured) > 0) {
        switch (found.anchor) {
        case ChannelAnchor::catalogue:
            lines << ColourCalibrationPanel::tr("Measured colours anchored on the catalogue "
                                                "stars of the image");
            break;
        case ChannelAnchor::calibration:
            lines << ColourCalibrationPanel::tr("Measured colours anchored on the image's colour "
                                                "calibration");
            break;
        case ChannelAnchor::typical_star:
            lines << ColourCalibrationPanel::tr("Measured colours anchored on a typical star: "
                                                "the image has no catalogue stars to anchor on "
                                                "and no calibration in its header");
            break;
        case ChannelAnchor::none:
            break;
        }
    }
    if (found.saturated > 0 || found.disagreeing > 0) {
        lines << ColourCalibrationPanel::tr("Saturated: %1; measured colour far from the "
                                            "catalogue's (an emission line or a blend): %2")
                     .arg(static_cast<qint64>(found.saturated))
                     .arg(static_cast<qint64>(found.disagreeing));
    }
    if (found.solved) {
        lines << ColourCalibrationPanel::tr("The image was solved first; its header keywords "
                                            "hold the solution.");
    }
    return lines.join(QLatin1Char('\n'));
}

QJsonObject star_colour_json(const std::any& findings) {
    const BroadbandStarColours* found = star_colours_of(findings);
    if (found == nullptr) {
        return {};
    }
    QJsonObject sources;
    for (std::size_t i = 0; i < star_colour_sources; ++i) {
        sources.insert(to_qstring(std::string(
                           star_colour_source_identifier(static_cast<StarColourSource>(i)))),
                       static_cast<qint64>(found->counts[i]));
    }
    const auto anchor = [found] {
        switch (found->anchor) {
        case ChannelAnchor::catalogue:
            return QStringLiteral("catalogue");
        case ChannelAnchor::calibration:
            return QStringLiteral("calibration");
        case ChannelAnchor::typical_star:
            return QStringLiteral("typical_star");
        case ChannelAnchor::none:
            break;
        }
        return QStringLiteral("none");
    };
    QJsonArray warnings;
    for (const std::string& warning : found->warnings) {
        warnings.append(to_qstring(warning));
    }
    return QJsonObject{
        {QStringLiteral("stars"), static_cast<qint64>(found->stars.size())},
        {QStringLiteral("sources"), sources},
        {QStringLiteral("catalogue_asked"), found->catalogue_asked},
        {QStringLiteral("magnitude_limit"), found->magnitude_limit},
        {QStringLiteral("matched"), static_cast<qint64>(found->matched)},
        {QStringLiteral("spectra"), static_cast<qint64>(found->spectra)},
        {QStringLiteral("saturated"), static_cast<qint64>(found->saturated)},
        {QStringLiteral("disagreeing"), static_cast<qint64>(found->disagreeing)},
        {QStringLiteral("anchor"), anchor()},
        {QStringLiteral("pixels_changed"), static_cast<qint64>(found->pixels_changed)},
        {QStringLiteral("warnings"), warnings}};
}

QString colour_fit_summary(const CatalogueColourCalibration& fit) {
    const ColourFitResult& result = fit.report.fit;
    const auto left_out =
        static_cast<int>(std::count_if(fit.report.left_out.begin(), fit.report.left_out.end(),
                                       [](const std::string& reason) { return !reason.empty(); }));
    const double scatter = std::max(result.lines[0].scatter, result.lines[1].scatter) * 100.0;
    QStringList lines;
    lines << factor_text(fit.factors);
    if (fit.colour_index_stars == 0) {
        lines << ColourCalibrationPanel::tr("Stars: %1 used, %2 rejected, %3 left out of %4 "
                                            "with a spectrum (G to %5)")
                     .arg(result.used)
                     .arg(result.rejected)
                     .arg(left_out)
                     .arg(fit.spectrum_stars)
                     .arg(fixed(fit.magnitude_limit, 1));
    } else {
        lines << ColourCalibrationPanel::tr("Stars: %1 used, %2 rejected, %3 left out of %4 "
                                            "(G to %5)")
                     .arg(result.used)
                     .arg(result.rejected)
                     .arg(left_out)
                     .arg(fit.spectrum_stars + fit.colour_index_stars)
                     .arg(fixed(fit.magnitude_limit, 1));
        const ColourIndexReport& index = fit.report.colour_index;
        const QString used = ColourCalibrationPanel::tr("Of those used, %1 had a spectrum and %2 "
                                                        "did not")
                                 .arg(fit.report.spectrum_used)
                                 .arg(fit.report.colour_index_used);
        lines << (index.relation.fitted
                      ? ColourCalibrationPanel::tr("%1; those count as black bodies of their "
                                                   "colour BP - RP, corrected by the relation "
                                                   "of %2 stars with a spectrum.")
                            .arg(used)
                            .arg(index.relation.used)
                      : ColourCalibrationPanel::tr("%1; those count as black bodies of their "
                                                   "colour BP - RP.")
                            .arg(used));
        if (index.unreliable > 0) {
            lines << ColourCalibrationPanel::tr("%n star(s) left out whose BP and RP disagree "
                                                "with G (a neighbour or nebula in Gaia's window).",
                                                nullptr, static_cast<int>(index.unreliable));
        }
    }
    lines << ColourCalibrationPanel::tr("Scatter: %1 % around the lines").arg(fixed(scatter, 1));
    if (fit.solved) {
        lines << ColourCalibrationPanel::tr("The image was solved first; its header keywords "
                                            "hold the solution.");
    }
    return lines.join(QLatin1Char('\n'));
}

QString colour_fit_sentence(const std::any& findings) {
    if (const BroadbandStarColours* stars = star_colours_of(findings)) {
        const auto count = [stars](StarColourSource source) {
            return static_cast<qint64>(stars->counts[static_cast<std::size_t>(source)]);
        };
        return ColourCalibrationPanel::tr("Star colours: %1 from spectra, %2 from BP - RP, %3 "
                                          "measured in the image.")
            .arg(count(StarColourSource::spectrum))
            .arg(count(StarColourSource::field_relation) + count(StarColourSource::black_body))
            .arg(count(StarColourSource::measured));
    }
    const auto* found = std::any_cast<std::shared_ptr<const CatalogueColourCalibration>>(&findings);
    if (found == nullptr || *found == nullptr || (*found)->refusal) {
        return {};
    }
    const CatalogueColourCalibration& fit = **found;
    const auto spectra = static_cast<int>(fit.report.spectrum_used);
    const auto colours = static_cast<int>(fit.report.colour_index_used);
    if (colours == 0) {
        return ColourCalibrationPanel::tr("The calibration used %n star(s), all with a spectrum.",
                                          nullptr, spectra);
    }
    const QString how = fit.report.colour_index.relation.fitted
                            ? ColourCalibrationPanel::tr("as black bodies of their colour BP - RP "
                                                         "corrected by the relation of the stars "
                                                         "with a spectrum")
                            : ColourCalibrationPanel::tr("as black bodies of their colour BP - RP");
    // At least as many stars as Fewest stars asks for, which is more than one.
    return ColourCalibrationPanel::tr("The calibration used %1 stars: %2 with a spectrum and %3 "
                                      "without, %4.")
        .arg(spectra + colours)
        .arg(spectra)
        .arg(colours)
        .arg(how);
}

QJsonObject colour_fit_json(const std::any& findings) {
    if (const auto* duo = std::any_cast<DuoNarrowbandFactors>(&findings)) {
        const auto& f = duo->factors;
        QJsonArray warnings;
        if (duo->warning) {
            warnings.append(to_qstring(*duo->warning));
        }
        return QJsonObject{{QStringLiteral("factors"), QJsonArray{f[0], f[1], f[2]}},
                           {QStringLiteral("stars_used"), 0},
                           {QStringLiteral("warnings"), warnings}};
    }
    const auto* found = std::any_cast<std::shared_ptr<const CatalogueColourCalibration>>(&findings);
    if (found == nullptr || *found == nullptr || (*found)->refusal) {
        return {};
    }
    const CatalogueColourCalibration& fit = **found;
    const ColourIndexReport& index = fit.report.colour_index;
    const auto count = [](std::size_t value) { return static_cast<qint64>(value); };
    return QJsonObject{
        {QStringLiteral("factors"), QJsonArray{fit.factors[0], fit.factors[1], fit.factors[2]}},
        {QStringLiteral("stars_used"), count(fit.report.fit.used)},
        {QStringLiteral("stars_rejected"), count(fit.report.fit.rejected)},
        {QStringLiteral("spectrum_stars"), count(fit.spectrum_stars)},
        {QStringLiteral("colour_index_stars"), count(fit.colour_index_stars)},
        {QStringLiteral("spectrum_stars_used"), count(fit.report.spectrum_used)},
        {QStringLiteral("colour_index_stars_used"), count(fit.report.colour_index_used)},
        // How the stars without a spectrum were calibrated.
        {QStringLiteral("colour_index_as"), fit.colour_index_stars == 0 ? QStringLiteral("none")
                                            : index.relation.fitted
                                                ? QStringLiteral("field_relation")
                                                : QStringLiteral("black_body")},
        {QStringLiteral("unreliable_colour_index"), count(index.unreliable)},
        {QStringLiteral("warnings"), [&fit] {
             QJsonArray warnings;
             for (const std::string& warning : fit.warnings) {
                 warnings.append(to_qstring(warning));
             }
             return warnings;
         }()}};
}

// --- The plot -----------------------------------------------------------------------------------

ColourFitPlot::ColourFitPlot(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("colour_fit_plot"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(tr("The colours of the stars as the image shows them (up) against the colours "
                  "their spectra give through the curves (across), as natural logarithms: red "
                  "over green and blue over green, each with its fitted line. Circles: stars "
                  "with a spectrum; squares: stars without, as black bodies of their colour "
                  "BP - RP; diamonds: those black bodies corrected by the relation of the stars "
                  "with a spectrum. Hollow: stars the fit rejected."));
}

void ColourFitPlot::set_fit(std::shared_ptr<const CatalogueColourCalibration> fit) {
    fit_ = std::move(fit);
    update();
}

std::size_t ColourFitPlot::points() const {
    return fit_ == nullptr ? 0 : points_of(*fit_, 0).size() + points_of(*fit_, 1).size();
}

QSize ColourFitPlot::sizeHint() const {
    const int line = fontMetrics().height();
    return {line * 18, line * 11};
}

QSize ColourFitPlot::minimumSizeHint() const {
    const int line = fontMetrics().height();
    return {line * 12, line * 11};
}

void ColourFitPlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const int line = fontMetrics().height();
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(border_colour());
    painter.setBrush(field_colour());
    painter.drawRect(frame);
    if (fit_ == nullptr) {
        return;
    }
    const std::array<std::vector<PlotPoint>, 2> colours{points_of(*fit_, 0), points_of(*fit_, 1)};
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    double bottom = low;
    double top = -low;
    for (const auto& points : colours) {
        for (const PlotPoint& point : points) {
            low = std::min(low, point.expected);
            high = std::max(high, point.expected);
            bottom = std::min(bottom, point.measured);
            top = std::max(top, point.measured);
        }
    }
    if (!(low <= high) || !(bottom <= top)) {
        return;
    }
    // A little room around the points, and some range where all lie at one value.
    const auto widen = [](double& from, double& to) {
        const double room = std::max(0.05, (to - from) * 0.06);
        from -= room;
        to += room;
    };
    widen(low, high);
    widen(bottom, top);
    const QRectF area = frame.adjusted(line * 0.6, line * 1.6, -line * 0.6, -line * 1.4);
    const auto place = [&](double expected, double measured) {
        return QPointF(area.left() + (expected - low) / (high - low) * area.width(),
                       area.bottom() - (measured - bottom) / (top - bottom) * area.height());
    };

    painter.setPen(secondary_text_colour());
    painter.drawText(QRectF(area.left(), area.bottom() + line * 0.2, area.width(), line),
                     Qt::AlignHCenter | Qt::AlignTop, tr("expected colour"));
    painter.drawText(QRectF(area.left(), frame.top() + line * 0.2, area.width(), line),
                     Qt::AlignRight | Qt::AlignTop, tr("measured colour"));

    const std::array<QString, 2> names{tr("red/green"), tr("blue/green")};
    const std::array<std::size_t, 2> channel{0, 2};
    qreal legend = area.left();
    painter.save();
    painter.setClipRect(area.adjusted(-line * 0.3, -line * 0.3, line * 0.3, line * 0.3));
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const QColor ink = curve_channel_colour(channel[colour]);
        const ColourLine& fitted = fit_->report.fit.lines[colour];
        if (std::isfinite(fitted.intercept) && std::isfinite(fitted.slope)) {
            painter.setPen(QPen(ink, 1.0, Qt::DashLine));
            painter.drawLine(place(low, fitted.intercept + fitted.slope * low),
                             place(high, fitted.intercept + fitted.slope * high));
        }
        const qreal radius = std::max(2.0, line * 0.18);
        for (const PlotPoint& point : colours[colour]) {
            painter.setPen(QPen(ink, 1.0));
            painter.setBrush(point.used ? QBrush(ink) : QBrush(Qt::NoBrush));
            draw_mark(painter, place(point.expected, point.measured), radius, point.from);
        }
    }
    painter.restore();
    for (std::size_t colour = 0; colour < 2; ++colour) {
        painter.setPen(curve_channel_colour(channel[colour]));
        const QRectF where(legend, frame.top() + line * 0.2, area.width(), line);
        painter.drawText(where, Qt::AlignLeft | Qt::AlignTop, names[colour]);
        legend += fontMetrics().horizontalAdvance(names[colour]) + line;
    }
}

// --- The panel ----------------------------------------------------------------------------------

ColourCalibrationPanel::ColourCalibrationPanel(ParameterForm& form, QWidget* parent)
    : QWidget(parent), form_(form),
      star_colour_(form.declaration().identifier == broadband_star_colour_identifier),
      flux_(form.declaration().identifier == flux_calibration_identifier) {
    setObjectName(QStringLiteral("colour_calibration_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);

    if (!star_colour_) {
        suggestions_ = new CameraSuggestionBox(form_, this);
        layout->addWidget(suggestions_);
    }
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    import_ = new QPushButton(tr("Import Curve..."), this);
    import_->setObjectName(QStringLiteral("import_curve"));
    import_->setToolTip(tr("Reads a curve from a text file of wavelengths and values (CSV or "
                           "columns) and keeps it among the curves to choose from: the "
                           "transmission of a filter or the response of a channel, the quantum "
                           "efficiency of a sensor, or a white reference."));
    auto* menu = new QMenu(import_);
    menu->setObjectName(QStringLiteral("import_curve_menu"));
    menu->addAction(tr("Filter..."), this,
                    [this] { choose_file(CurveKind::filter, CurveResponse::filter); });
    menu->addAction(tr("Colour Sensor Channel..."), this,
                    [this] { choose_file(CurveKind::filter, CurveResponse::colour_sensor); });
    if (form_.declaration().identifier == duo_narrowband_identifier) {
        import_->setToolTip(tr("Import a filter or a colour sensor channel from a text file."));
    } else {
        menu->addAction(tr("Sensor Quantum Efficiency..."), this,
                        [this] { choose_file(CurveKind::sensor); });
        menu->addAction(tr("White Reference..."), this,
                        [this] { choose_file(CurveKind::white_reference); });
    }
    menu->addSeparator();
    menu->addAction(CatalogueSettingsPanel::spcc_download_text(), this, [this] {
        if (CatalogueSettingsPanel::download_spcc(this)) {
            form_.refresh_choices();
        }
    });
    import_->setMenu(menu);
    row->addWidget(import_);
    // The note keeps the room of its longest known text, so that the settings and buttons do not
    // move when it changes.
    note_ = new SteadyText(this);
    note_->setObjectName(QStringLiteral("colour_calibration_note"));
    note_->setTextFormat(Qt::PlainText);
    note_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    note_->set_least_lines(2);
    QStringList notes{no_preview_text(form_.declaration().identifier)};
    notes << infrared_notes(form_.declaration(), star_colour_ ? star_colour_channel_parameters()
                                                              : ColourCameraParameters{});
    note_->set_possible_texts(notes);
    row->addWidget(note_, 1);
    layout->addLayout(row);
    if (form_.declaration().identifier == duo_narrowband_identifier) {
        kept_row_ = new KeptCurvesRow(form_, this);
        connect(kept_row_, &KeptCurvesRow::note, this, &ColourCalibrationPanel::show_note);
        layout->addWidget(kept_row_);
    }
    const QString left_out = left_out_curves_note();
    show_note(left_out, !left_out.isEmpty());

    summary_ = text_label(this, "colour_calibration_summary");
    layout->addWidget(summary_);
    warnings_ = text_label(this, "colour_calibration_warnings");
    set_text_colour(*warnings_, problem_colour());
    layout->addWidget(warnings_);
    plot_ = new ColourFitPlot(this);
    layout->addWidget(plot_);
    // No findings were shown yet, so they keep no room (clear_findings).
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
        part->hide();
    }
    clear_findings();

    connect(&form_, &ParameterForm::changed, this, &ColourCalibrationPanel::update_infrared_note);
    update_infrared_note();
}

void ColourCalibrationPanel::showEvent(QShowEvent* event) {
    if (kept_row_) {
        kept_row_->refresh();
    }
    QWidget::showEvent(event);
}

void ColourCalibrationPanel::set_target(ImageSession* target) {
    if (suggestions_ != nullptr) {
        suggestions_->set_target(target);
    }
}

void ColourCalibrationPanel::update_infrared_note() {
    const QString note =
        infrared_note(form_.parameters(),
                      star_colour_ ? star_colour_channel_parameters() : ColourCameraParameters{});
    if (note == infrared_) {
        return;
    }
    // A note of another kind (an import) stays until the infrared note has news.
    if (!note.isEmpty() || note_->text() == infrared_) {
        show_note(note, false);
    }
    infrared_ = note;
}

ColourCameraParameters star_colour_channel_parameters() {
    return ColourCameraParameters{.camera = "channels",
                                  .colour = "colour",
                                  .sensor = "channel_colour_sensor",
                                  .glass = "channel_glass"};
}

QString infrared_note(const ParameterSet& parameters, const ColourCameraParameters& names) {
    const ParameterDeclaration* camera = parameters.declaration().find_parameter(names.camera);
    if (camera == nullptr || parameters.choice(names.camera) != names.colour ||
        parameters.choice(names.glass) != "none") {
        return {};
    }
    const std::string& sensor = parameters.choice(names.sensor);
    const std::optional<ColourSensorCoverage> coverage = colour_sensor_coverage(sensor);
    if (sensor == "ideal" || !coverage || coverage->last_wavelength >= near_infrared) {
        return {};
    }
    return infrared_note_text(to_qstring(coverage->name), coverage->last_wavelength);
}

QString left_out_curves_note() {
    std::vector<std::string> problems;
    for_each_available_curve([](const Curve&) {}, {}, &problems);
    QStringList lines;
    for (const std::string& problem : problems) {
        lines << ColourCalibrationPanel::tr("Curves were left out: %1").arg(to_qstring(problem));
    }
    return lines.join(QLatin1Char('\n'));
}

QStringList infrared_notes(const ProcessDeclaration& declaration,
                           const ColourCameraParameters& names) {
    QStringList notes;
    const ParameterDeclaration* sensor = declaration.find_parameter(names.sensor);
    const auto* choice = sensor != nullptr ? std::get_if<ChoiceParameter>(&sensor->kind) : nullptr;
    if (choice == nullptr) {
        return notes;
    }
    for (const ChoiceOption& option : choice_options(*choice)) {
        const std::optional<ColourSensorCoverage> coverage =
            colour_sensor_coverage(option.identifier);
        if (coverage && coverage->last_wavelength < near_infrared) {
            notes << infrared_note_text(to_qstring(coverage->name), coverage->last_wavelength);
        }
    }
    return notes;
}

void ColourCalibrationPanel::show_note(const QString& text, bool problem) {
    // Without news, the note says why there is no preview.
    note_->setText(text.isEmpty() ? no_preview_text(form_.declaration().identifier) : text);
    set_text_colour(*note_, problem ? problem_colour() : secondary_text_colour());
}

void ColourCalibrationPanel::show_findings(const std::any& findings) {
    if (const auto* duo = std::any_cast<DuoNarrowbandFactors>(&findings)) {
        for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
            retain_room(*part, false);
        }
        summary_->setText(factor_text(duo->factors));
        summary_->show();
        warnings_->setText(to_qstring(duo->warning.value_or("")));
        warnings_->setVisible(duo->warning.has_value());
        plot_->set_fit(nullptr);
        plot_->hide();
        emit size_changed();
        emit findings_shown(summary_);
        return;
    }
    if (const BroadbandStarColours* stars = star_colours_of(findings)) {
        for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
            retain_room(*part, false);
        }
        summary_->setText(star_colour_summary(*stars));
        summary_->show();
        QStringList warnings;
        for (const std::string& warning : stars->warnings) {
            warnings << to_qstring(warning);
        }
        warnings_->setText(warnings.join(QLatin1Char('\n')));
        warnings_->setVisible(!warnings.isEmpty());
        // The plot shows the anchor: the measured colours of the catalogue stars against their
        // catalogue colours through the image's channels.
        const std::shared_ptr<const CatalogueColourCalibration> anchor = anchor_plot_of(*stars);
        plot_->set_fit(anchor);
        plot_->setVisible(anchor != nullptr);
        emit size_changed();
        emit findings_shown(summary_);
        return;
    }
    if (const FluxCalibration* flux = flux_of(findings)) {
        for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
            retain_room(*part, false);
        }
        summary_->setText(flux_scale_summary(*flux));
        summary_->show();
        QStringList warnings;
        for (const std::string& warning : flux->warnings) {
            warnings << to_qstring(warning);
        }
        warnings_->setText(warnings.join(QLatin1Char('\n')));
        warnings_->setVisible(!warnings.isEmpty());
        plot_->set_fit(nullptr);
        plot_->hide();
        emit size_changed();
        emit findings_shown(summary_);
        return;
    }
    const auto* fit = std::any_cast<std::shared_ptr<const CatalogueColourCalibration>>(&findings);
    if (fit == nullptr || *fit == nullptr) {
        drop_findings();
        return;
    }
    // The room the findings take is theirs again: hidden warnings keep none.
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
        retain_room(*part, false);
    }
    summary_->setText(colour_fit_summary(**fit));
    summary_->show();
    QStringList warnings;
    for (const std::string& warning : (*fit)->warnings) {
        // The engine's sentences are English, as its messages are.
        warnings << to_qstring(warning);
    }
    warnings_->setText(warnings.join(QLatin1Char('\n')));
    warnings_->setVisible(!warnings.isEmpty());
    plot_->set_fit(*fit);
    plot_->show();
    emit size_changed();
    emit findings_shown(summary_);
}

void ColourCalibrationPanel::clear_findings() {
    // Findings shown before keep their room while the next run goes on, so that the window does
    // not shrink and move its buttons under the pointer when Apply starts the run.
    bool shown = false;
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
        // Hidden already, it keeps what room it has: Apply to several images clears for each.
        if (!part->isHidden()) {
            retain_room(*part, true);
            shown = true;
        }
    }
    // Hidden with their texts, whose height is the room they keep.
    summary_->hide();
    warnings_->hide();
    plot_->set_fit(nullptr);
    plot_->hide();
    emit size_changed();
    if (shown) {
        emit findings_cleared();
    }
}

void ColourCalibrationPanel::drop_findings() {
    clear_findings();
    // The run has ended without findings: nothing comes into the room of the last ones.
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, warnings_, plot_}) {
        retain_room(*part, false);
    }
    emit size_changed();
}

const std::shared_ptr<const CatalogueColourCalibration>& ColourCalibrationPanel::findings() const {
    return plot_->fit();
}

void ColourCalibrationPanel::choose_file(CurveKind kind, std::optional<CurveResponse> response) {
    const QString file = file_dialogs::open_file(
        this, tr("Import Curve"), QString(), tr("Curves (*.csv *.txt *.dat *.tsv);;All Files (*)"));
    if (!file.isEmpty()) {
        import_curve(file, kind, response);
    }
}

namespace {

/// The kind of a curve, as the menu of Import Curve names it; for a curve whose import did not
/// say whose response it is, both.
QString curve_kind_label(CurveKind kind, std::optional<CurveResponse> response) {
    switch (kind) {
    case CurveKind::filter:
        if (response == CurveResponse::filter) {
            return QCoreApplication::translate("starbench::app::ColourCalibrationPanel", "Filter");
        }
        if (response == CurveResponse::colour_sensor) {
            return QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                               "Colour Sensor Channel");
        }
        return QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                           "Filter or Channel Response");
    case CurveKind::sensor:
        return QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                           "Sensor Quantum Efficiency");
    case CurveKind::white_reference:
        return QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                           "White Reference");
    }
    return {};
}

} // namespace

std::optional<Curve> import_curve_or_ask(QWidget* parent, const QString& file, CurveKind kind,
                                         std::optional<CurveResponse> response) {
    CurveImportOptions options;
    options.kind = kind;
    options.response = response;
    const std::filesystem::path path = to_path(file);
    const Curve read = read_curve_file(path, options);
    // The identifier of a curve that comes with Starbench is refused without a question, also where
    // a curve of it was imported before.
    const auto same = [&](const Curve& curve) { return curve.identifier() == read.identifier(); };
    if (std::ranges::any_of(builtin_curves(), same) ||
        std::ranges::any_of(collection_curves(), same)) {
        return import_curve_file(path, options);
    }
    const std::vector<Curve> imported = imported_curves();
    const auto old = std::find_if(imported.begin(), imported.end(), same);
    const QString file_name = QFileInfo(file).fileName();
    QString question;
    if (old == imported.end()) {
        // A file of the identifier that is not listed holds no curve that can be used.
        const std::filesystem::path folder = curve_folder();
        std::error_code error;
        if (folder.empty() ||
            !std::filesystem::exists(folder / (read.identifier() + ".csv"), error)) {
            return import_curve_file(path, options);
        }
        question =
            QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                        "The stored file of the imported curve %1 is damaged and "
                                        "cannot be used. The curve in %2 has the same "
                                        "identifier. Replace the damaged one?")
                .arg(to_qstring(read.identifier()), file_name);
    } else if (old->kind() != kind ||
               (old->info().response && response && old->info().response != response)) {
        question =
            QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                        "The imported curve \"%1\" (%2) has the identifier of "
                                        "the curve in %3, but is of another kind: \"%4\" would "
                                        "be replaced by \"%5\". Replace it?")
                .arg(to_qstring(old->name()), to_qstring(old->identifier()), file_name,
                     curve_kind_label(old->kind(), old->info().response),
                     curve_kind_label(kind, response));
    } else {
        question =
            QCoreApplication::translate("starbench::app::ColourCalibrationPanel",
                                        "The imported curve \"%1\" (%2) has the identifier of "
                                        "the curve in %3. Replace it?")
                .arg(to_qstring(old->name()), to_qstring(old->identifier()), file_name);
    }
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("replace_curve_question"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(
        QCoreApplication::translate("starbench::app::ColourCalibrationPanel", "Import Curve"));
    box.setText(question);
    QPushButton* replace = box.addButton(
        QCoreApplication::translate("starbench::app::ColourCalibrationPanel", "Replace"),
        QMessageBox::AcceptRole);
    replace->setObjectName(QStringLiteral("replace_curve"));
    box.setDefaultButton(box.addButton(QMessageBox::Cancel));
    box.exec();
    if (box.clickedButton() != replace) {
        return std::nullopt;
    }
    return import_curve_file(path, options, true);
}

QString curve_kept_note(const QString& file) {
    return QCoreApplication::translate(
               "starbench::app::ColourCalibrationPanel",
               "%1 was not imported; the curve imported before stays as it was.")
        .arg(QFileInfo(file).fileName());
}

bool ColourCalibrationPanel::import_curve(const QString& file, CurveKind kind,
                                          std::optional<CurveResponse> response) {
    try {
        const std::optional<Curve> curve = import_curve_or_ask(this, file, kind, response);
        if (!curve) {
            show_note(curve_kept_note(file), false);
            return false;
        }
        form_.refresh_choices();
        if (kept_row_) {
            kept_row_->refresh();
            emit size_changed();
        }
        show_note(tr("Imported \"%1\" (%2) from %3; it is among the choices now.")
                      .arg(to_qstring(curve->name()), to_qstring(curve->identifier()),
                           QFileInfo(file).fileName()),
                  false);
        return true;
    } catch (const std::exception& error) {
        show_note(
            tr("%1 was not imported: %2").arg(QFileInfo(file).fileName(), to_qstring(error.what())),
            true);
        return false;
    }
}

} // namespace starbench::app
