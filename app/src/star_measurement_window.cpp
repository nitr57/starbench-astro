// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_measurement_window.h"

#include "background.h"
#include "field_contours.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "numbers.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QTabWidget>
#include <QTableWidget>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// The widest text a cell of the figures can show.
const char* const widest_cell = "-0000.000";

/// The height of the legend below the map.
constexpr int legend_height = 34;

/// The keys of the units of the widths in the settings.
constexpr std::array<const char*, 2> unit_keys{"pixels", "arcseconds"};

/// The unit after a width: " px" or "″".
QString unit_suffix(bool arcseconds) {
    return arcseconds ? StarMeasurementWindow::tr("″") : StarMeasurementWindow::tr(" px");
}

/// What the line of the scale says where the header gives none; with arcseconds chosen, that the
/// widths are in pixels.
QString unknown_scale_text(bool arcseconds_chosen) {
    return arcseconds_chosen
               ? StarMeasurementWindow::tr("unknown: the header has neither a plate solution nor "
                                           "the focal length and pixel size, so the widths are "
                                           "shown in pixels")
               : StarMeasurementWindow::tr("unknown: the header has neither a plate solution nor "
                                           "the focal length and pixel size");
}

/// The title of the last column of the figures: the median in the unit not shown.
QString other_unit_title(bool arcseconds_shown) {
    return arcseconds_shown ? StarMeasurementWindow::tr("Median px")
                            : StarMeasurementWindow::tr("Median ″");
}

/// The columns of the stars table that hold widths: FWHM and the half flux diameter.
constexpr int fwhm_column = 3;
constexpr int hfd_column = 6;

QString count_number(std::size_t count) {
    return number_locale().toString(static_cast<qulonglong>(count));
}

/// The value and its number for sorting, in a cell of a table.
class NumberItem : public QTableWidgetItem {
  public:
    NumberItem(const QString& text, double value) : QTableWidgetItem(text) {
        setData(Qt::UserRole, value);
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    }
    bool operator<(const QTableWidgetItem& other) const override {
        const double a = data(Qt::UserRole).toDouble();
        const double b = other.data(Qt::UserRole).toDouble();
        // Dashes (NaN) after every number.
        if (std::isnan(a) || std::isnan(b)) {
            return !std::isnan(a) && std::isnan(b);
        }
        return a < b;
    }
};

QTableWidgetItem* text_item(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    return item;
}

QString use_text(StarUse use) {
    switch (use) {
    case StarUse::used:
        return StarMeasurementWindow::tr("used");
    case StarUse::saturated:
        return StarMeasurementWindow::tr("saturated");
    case StarUse::faint:
        return StarMeasurementWindow::tr("faint");
    case StarUse::crowded:
        return StarMeasurementWindow::tr("crowded");
    case StarUse::edge:
        return StarMeasurementWindow::tr("at the edge");
    case StarUse::poor_fit:
        break;
    }
    return StarMeasurementWindow::tr("poor fit");
}

QTableWidget* make_table(QWidget* parent, const QString& name, const QStringList& titles) {
    auto* table = new QTableWidget(0, static_cast<int>(titles.size()), parent);
    table->setObjectName(name);
    table->setHorizontalHeaderLabels(titles);
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setSortIndicator(0, Qt::AscendingOrder);
    return table;
}

} // namespace

// --- The map ------------------------------------------------------------------------------------

/// FWHM or eccentricity over the field: in bands between its contour lines, each the colour of
/// map_scale_colour at the middle of its values (one band for a flat map), the lines drawn smooth
/// with their values, the marked star, and a legend.
class StarMapView : public QWidget {
  public:
    /// How the view shows a map: its values times factor with the decimals and the unit after
    /// them, its contours (of the values times factor) and the note in the middle of the legend.
    struct Look {
        int decimals = 2;
        QString unit;
        double factor = 1.0;
        const FieldContours* contours = nullptr;
        QString note;
    };

    explicit StarMapView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("star_measurement_map"));
        setMinimumSize(360, 240 + legend_height);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    /// The map of an image of width x height pixels.
    void set_map(const FieldMap* map, std::size_t width, std::size_t height, Look look) {
        map_ = map;
        width_ = width;
        height_ = height;
        look_ = std::move(look);
        picture_ = QImage();
        update();
    }
    void set_mark(std::optional<QPointF> mark) {
        mark_ = mark;
        update();
    }
    void set_stale(bool stale) {
        if (stale != stale_) {
            stale_ = stale;
            update();
        }
    }

    /// Where the map is drawn; empty without one.
    [[nodiscard]] QRectF map_area() const {
        if (map_ == nullptr || map_->values.empty() || width_ == 0 || height_ == 0) {
            return {};
        }
        const QRect area = rect().adjusted(0, 0, 0, -legend_height);
        const double ratio = static_cast<double>(width_) / static_cast<double>(height_);
        int w = area.width();
        auto h = static_cast<int>(std::lround(w / ratio));
        if (h > area.height()) {
            h = area.height();
            w = static_cast<int>(std::lround(h * ratio));
        }
        return {static_cast<double>(area.left() + (area.width() - w) / 2),
                static_cast<double>(area.top()), static_cast<double>(w), static_cast<double>(h)};
    }

    /// The marked star where it is drawn, if one is marked and there is a map.
    [[nodiscard]] std::optional<QPointF> mark_at() const {
        const QRectF area = map_area();
        if (!mark_ || area.isEmpty()) {
            return std::nullopt;
        }
        return to_view(*mark_, area);
    }

    /// The labels of the lines, each box of the size size_of gives, clear of each other and of
    /// the marked star.
    [[nodiscard]] std::vector<ContourLabel>
    labels(const std::function<QSizeF(const QString&)>& size_of) const {
        const QRectF area = map_area();
        if (area.isEmpty() || look_.contours == nullptr) {
            return {};
        }
        std::vector<QRectF> obstacles;
        if (const auto at = mark_at()) {
            obstacles.emplace_back(at->x() - mark_reach, at->y() - mark_reach, 2.0 * mark_reach,
                                   2.0 * mark_reach);
        }
        return place_contour_labels(lines_in_view(area), look_.contours->levels.decimals, area,
                                    size_of, obstacles);
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = map_area();
        if (area.isEmpty()) {
            painter.setPen(muted_text_colour());
            painter.drawText(rect().adjusted(0, 0, 0, -legend_height),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             StarMeasurementWindow::tr("Too few stars for a map."));
            return;
        }
        const QRect target = area.toRect();
        if (picture_.size() != target.size()) {
            picture_ = render(target.size());
        }
        painter.setOpacity(stale_ ? 0.5 : 1.0);
        painter.drawImage(target, picture_);
        // The lines, smooth: through the middles of their segments, their points as controls;
        // a dark edge keeps them visible on every colour of the scale.
        QPainterPath lines;
        for (const ContourLine& line : lines_in_view(area)) {
            lines.addPath(smooth_path(line));
        }
        QColor edge = workspace_colour();
        edge.setAlpha(150);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(edge, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(lines);
        painter.setPen(
            QPen(workspace_text_colour(), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(lines);
        // Their values, in boxes as the labels over images elsewhere.
        const QFontMetricsF metrics(font());
        QColor box = workspace_colour();
        box.setAlpha(200);
        for (const ContourLabel& label : labels([&metrics](const QString& text) {
                 return QSizeF(metrics.horizontalAdvance(text) + 8.0, metrics.height() + 2.0);
             })) {
            painter.fillRect(label.box, box);
            painter.setPen(workspace_text_colour());
            painter.drawText(label.box, Qt::AlignCenter, label.text);
        }
        painter.setOpacity(1.0);
        painter.setPen(border_colour());
        painter.drawRect(area.adjusted(0.5, 0.5, -0.5, -0.5));
        if (const auto at = mark_at()) {
            painter.setPen(QPen(accent_colour(), 2.0));
            painter.drawEllipse(*at, 7.0, 7.0);
            painter.setPen(QPen(on_accent_colour(), 1.0));
            painter.drawEllipse(*at, 9.0, 9.0);
        }
        // The legend: the bands from the lowest to the highest value, and the step or why
        // there is no line.
        const QRectF bar(area.left(), area.bottom() + 6.0, area.width(), 10.0);
        const std::vector<double> edges = band_edges();
        const double span = edges.back() - edges.front();
        for (std::size_t band = 0; band + 1 < edges.size(); ++band) {
            const double from = span > 0.0 ? (edges[band] - edges.front()) / span : 0.0;
            const double to = span > 0.0 ? (edges[band + 1] - edges.front()) / span : 1.0;
            painter.fillRect(QRectF(bar.left() + from * bar.width(), bar.top(),
                                    (to - from) * bar.width(), bar.height()),
                             band_colour(band, edges));
        }
        painter.setPen(secondary_text_colour());
        const QRectF texts(bar.left(), bar.bottom() + 2.0, bar.width(), legend_height - 18.0);
        painter.drawText(texts, Qt::AlignLeft | Qt::AlignTop,
                         star_number_text(map_->minimum * look_.factor, look_.decimals) +
                             look_.unit);
        painter.drawText(texts, Qt::AlignHCenter | Qt::AlignTop, look_.note);
        painter.drawText(texts, Qt::AlignRight | Qt::AlignTop,
                         star_number_text(map_->maximum * look_.factor, look_.decimals) +
                             look_.unit);
    }

  private:
    /// Room kept around the marked star: its outer ring and a little more.
    static constexpr double mark_reach = 11.0;

    [[nodiscard]] QPointF to_view(QPointF point, const QRectF& area) const {
        return {area.left() + point.x() / static_cast<double>(width_) * area.width(),
                area.top() + point.y() / static_cast<double>(height_) * area.height()};
    }

    [[nodiscard]] std::vector<ContourLine> lines_in_view(const QRectF& area) const {
        std::vector<ContourLine> lines;
        if (look_.contours == nullptr) {
            return lines;
        }
        for (ContourLine line : look_.contours->lines) {
            for (QPointF& point : line.points) {
                point = to_view(point, area);
            }
            lines.push_back(std::move(line));
        }
        return lines;
    }

    /// A line through the middles of its segments, with its points as the control points of
    /// quadratic curves: smooth, and within half a segment of the line.
    static QPainterPath smooth_path(const ContourLine& line) {
        QPainterPath path;
        const std::vector<QPointF>& p = line.points;
        if (p.size() < 2) {
            return path;
        }
        const auto middle = [](QPointF a, QPointF b) { return (a + b) * 0.5; };
        if (line.closed) {
            path.moveTo(middle(p.back(), p.front()));
            for (std::size_t i = 0; i < p.size(); ++i) {
                path.quadTo(p[i], middle(p[i], p[(i + 1) % p.size()]));
            }
            path.closeSubpath();
            return path;
        }
        path.moveTo(p.front());
        for (std::size_t i = 1; i + 1 < p.size(); ++i) {
            path.quadTo(p[i], middle(p[i], p[i + 1]));
        }
        path.lineTo(p.back());
        return path;
    }

    /// The values where the bands meet, from the lowest to the highest value of the map.
    [[nodiscard]] std::vector<double> band_edges() const {
        std::vector<double> edges{map_->minimum * look_.factor};
        if (look_.contours != nullptr) {
            edges.insert(edges.end(), look_.contours->levels.levels.begin(),
                         look_.contours->levels.levels.end());
        }
        edges.push_back(map_->maximum * look_.factor);
        return edges;
    }

    /// The colour of a band: of the middle of its values on the scale of the whole map; the
    /// middle of the scale for a flat map, which is one band.
    [[nodiscard]] static QColor band_colour(std::size_t band, const std::vector<double>& edges) {
        const double span = edges.back() - edges.front();
        if (edges.size() <= 2 || !(span > 0.0)) {
            return map_scale_colour(0.5);
        }
        const double middle = 0.5 * (edges[band] + edges[band + 1]);
        return map_scale_colour((middle - edges.front()) / span);
    }

    [[nodiscard]] QImage render(QSize size) const {
        QImage picture(size, QImage::Format_RGB32);
        const std::vector<double> edges = band_edges();
        std::vector<QRgb> colours;
        for (std::size_t band = 0; band + 1 < edges.size(); ++band) {
            colours.push_back(band_colour(band, edges).rgb());
        }
        // The levels between the bands.
        const std::vector<double> levels(edges.begin() + 1, edges.end() - 1);
        for (int y = 0; y < size.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(picture.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                const double ix = (x + 0.5) / size.width() * static_cast<double>(width_);
                const double iy = (y + 0.5) / size.height() * static_cast<double>(height_);
                const double value = map_->value_at(ix, iy, width_, height_) * look_.factor;
                // As the lines: a value at a level belongs to the band above it.
                const auto band = static_cast<std::size_t>(
                    std::upper_bound(levels.begin(), levels.end(), value) - levels.begin());
                line[x] = colours[std::min(band, colours.size() - 1)];
            }
        }
        return picture;
    }

    const FieldMap* map_ = nullptr;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    Look look_;
    QImage picture_;
    std::optional<QPointF> mark_;
    bool stale_ = false;
};

// --- The profile of a star ----------------------------------------------------------------------

/// The pixels around a star by their distance from its centre, and the fitted profile.
class StarProfileView : public QWidget {
  public:
    explicit StarProfileView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("star_measurement_profile_view"));
        setMinimumSize(220, 160);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }

    void set_star(std::shared_ptr<const Image> image, std::optional<MeasuredStar> star) {
        image_ = std::move(image);
        star_ = star;
        update();
    }
    /// The unit of the FWHM written on the plot: arcseconds per pixel, or NaN for pixels.
    void set_scale(double arcsec_per_pixel) {
        arcsec_per_pixel_ = arcsec_per_pixel;
        update();
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF plot = QRectF(rect()).adjusted(6.0, 6.0, -6.0, -6.0);
        painter.setPen(border_colour());
        painter.drawRect(plot.adjusted(0.5, 0.5, -0.5, -0.5));
        if (!image_ || !star_ || !(star_->amplitude > 0.0)) {
            painter.setPen(muted_text_colour());
            painter.drawText(plot, Qt::AlignCenter | Qt::TextWordWrap,
                             StarMeasurementWindow::tr("Pick a star in the table to see its "
                                                       "profile."));
            return;
        }
        const MeasuredStar& star = *star_;
        const double reach = std::clamp(2.5 * star.fwhm_major, 4.0, 40.0);
        const auto at_x = [&](double r) { return plot.left() + r / reach * plot.width(); };
        const auto at_y = [&](double level) {
            return plot.bottom() - (level + 0.1) / 1.25 * plot.height();
        };
        // The pixels: their brightness above the fitted background over the amplitude, by the
        // distance of their centres from the star's.
        painter.setPen(Qt::NoPen);
        painter.setBrush(muted_text_colour());
        const auto left = static_cast<long>(std::floor(star.x - reach));
        const auto top = static_cast<long>(std::floor(star.y - reach));
        for (long y = top; y <= static_cast<long>(std::ceil(star.y + reach)); ++y) {
            for (long x = left; x <= static_cast<long>(std::ceil(star.x + reach)); ++x) {
                if (x < 0 || y < 0 || x >= static_cast<long>(image_->width()) ||
                    y >= static_cast<long>(image_->height())) {
                    continue;
                }
                const double r = std::hypot(static_cast<double>(x) + 0.5 - star.x,
                                            static_cast<double>(y) + 0.5 - star.y);
                if (r > reach) {
                    continue;
                }
                const double level = std::clamp(
                    (brightness(static_cast<std::size_t>(x), static_cast<std::size_t>(y)) -
                     star.background) /
                        star.amplitude,
                    -0.1, 1.15);
                painter.drawEllipse(QPointF(at_x(r), at_y(level)), 1.6, 1.6);
            }
        }
        // The fitted profile, round with the star's FWHM.
        QPainterPath curve;
        for (int k = 0; k <= 100; ++k) {
            const double r = reach * k / 100.0;
            const double q = 2.0 * r / star.fwhm;
            const double level =
                std::isfinite(star.beta) && star.beta > 0.0
                    ? std::pow(1.0 + (std::pow(2.0, 1.0 / star.beta) - 1.0) * q * q, -star.beta)
                    : std::exp(-std::log(2.0) * q * q);
            const QPointF point(at_x(r), at_y(level));
            if (k == 0) {
                curve.moveTo(point);
            } else {
                curve.lineTo(point);
            }
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.drawPath(curve);
        painter.setPen(secondary_text_colour());
        const bool arcseconds = std::isfinite(arcsec_per_pixel_);
        painter.drawText(
            plot.adjusted(6.0, 4.0, -6.0, -4.0), Qt::AlignRight | Qt::AlignTop,
            StarMeasurementWindow::tr("FWHM %1").arg(
                star_number_text(star.fwhm * (arcseconds ? arcsec_per_pixel_ : 1.0), 2) +
                unit_suffix(arcseconds)));
    }

  private:
    /// What the profile was fitted to: the luminance (ITU-R BT.709) of an image of three or more
    /// channels, else the first channel.
    [[nodiscard]] double brightness(std::size_t x, std::size_t y) const {
        if (image_->channels() < 3) {
            return image_->at(x, y, 0);
        }
        return 0.2126 * image_->at(x, y, 0) + 0.7152 * image_->at(x, y, 1) +
               0.0722 * image_->at(x, y, 2);
    }

    std::shared_ptr<const Image> image_;
    std::optional<MeasuredStar> star_;
    double arcsec_per_pixel_ = std::nan("");
};

// --- The window ---------------------------------------------------------------------------------

StarMeasurementWindow::StarMeasurementWindow(
    std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store, QWidget* parent)
    : StarFieldWindow(std::move(open_sessions), store, QStringLiteral("star_measurement"), parent) {
    setObjectName(QStringLiteral("star_measurement_window"));
    setWindowTitle(tr("Star Measurement"));
    frame_measurement_ = [](const QString& file, const StarDetectionOptions& options,
                            const std::atomic<bool>& cancel) {
        StarFrameRow row;
        row.file = file;
        ExecutionContext context;
        context.cancel = &cancel;
        const Image image = load_image(to_path(file));
        const StarMeasurement measurement = measure_stars(image, options, context);
        const StarFieldSummary summary = summarise_star_field(measurement);
        row.stars = summary.found;
        row.used = summary.used;
        row.fwhm = summary.fwhm.median;
        const auto scale = find_pixel_scale(image.metadata());
        row.arcsec = scale ? row.fwhm * scale->arcsec_per_pixel : std::nan("");
        row.eccentricity = summary.eccentricity.median;
        row.background = summary.background;
        row.noise = summary.noise;
        row.weight = frame_star_weight(measurement, summary);
        return row;
    };

    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    const int cell_width =
        QFontMetrics(fixed).horizontalAdvance(QString::fromLatin1(widest_cell)) + 4;
    const auto make_cell = [&](const QString& object_name) {
        auto* cell = new QLabel(QStringLiteral("–"), this);
        cell->setObjectName(object_name);
        cell->setFont(fixed);
        cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cell->setFixedWidth(cell_width);
        cell->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return cell;
    };

    // The unit of the widths, as the user left it, and the scale.
    this->store().beginGroup(name());
    const QString unit_key =
        this->store().value(QStringLiteral("widths"), QString::fromLatin1(unit_keys[0])).toString();
    this->store().endGroup();
    unit_ =
        unit_key == QLatin1String(unit_keys[1]) ? StarWidthUnit::arcseconds : StarWidthUnit::pixels;
    auto* widths_label = new QLabel(tr("Widths"), this);
    widths_box_ = new QComboBox(this);
    widths_box_->setObjectName(QStringLiteral("star_measurement_widths"));
    widths_box_->addItem(tr("Pixels"));
    widths_box_->addItem(tr("Arcseconds"));
    widths_box_->setCurrentIndex(unit_ == StarWidthUnit::arcseconds ? 1 : 0);
    widths_box_->setStatusTip(
        tr("The unit of FWHM and the half flux diameter in the figures, the map and the tables. "
           "Arcseconds need the image's scale from its header; where it is unknown the widths "
           "stay in pixels and their labels say so."));
    widths_label->setBuddy(widths_box_);
    auto* widths_row = new QHBoxLayout;
    form_layout::set_row(*widths_row);
    widths_row->addWidget(widths_box_);
    widths_row->addStretch(1);
    choices().addWidget(widths_label, 2, 0);
    choices().addLayout(widths_row, 2, 1);
    auto* scale_label = new QLabel(tr("Scale"), this);
    auto* scale = new SteadyText(this);
    scale->setObjectName(QStringLiteral("star_measurement_scale"));
    scale->setTextInteractionFlags(Qt::TextSelectableByMouse);
    scale->set_possible_texts(
        {unknown_scale_text(false), unknown_scale_text(true),
         tr("%1″ per pixel, from the %2")
             .arg(QStringLiteral("0.000"),
                  tr("focal length and pixel size (%1)").arg(QStringLiteral("FOCALLEN, XPIXSZ")))});
    scale_ = scale;
    choices().addWidget(scale_label, 3, 0, Qt::AlignTop);
    choices().addWidget(scale_, 3, 1);
    outer().addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The counts, in two columns of four.
    auto* counts = new QGridLayout;
    counts->setContentsMargins(0, 0, 0, 0);
    counts->setHorizontalSpacing(spacing::form_rows);
    counts->setVerticalSpacing(spacing::tight);
    const std::array<QString, star_count_count> count_names{
        tr("Stars fitted"), tr("Used"),        tr("Saturated"), tr("Faint"),
        tr("Crowded"),      tr("At the edge"), tr("Poor fits"), tr("Rejected")};
    const std::array<QString, star_count_count> count_tips{
        tr("The stars fitted: every spot found less those rejected."),
        tr("The stars the figures are taken over."),
        tr("Flat-topped stars: their size and shape come from the wings only."),
        tr("Stars with a signal to noise ratio below 10: their shape is mostly noise."),
        tr("Stars with another within twice their FWHM."),
        tr("Stars whose centre lies at the edge of the image."),
        tr("Stars the profile does not fit: blends, stars on nebulae, parts of galaxies."),
        tr("Spots as sharp as a pixel (hot pixels, cosmic ray hits) and failed fits.")};
    constexpr std::array<const char*, star_count_count> count_keys{
        "found", "used", "saturated", "faint", "crowded", "edge", "poor_fit", "rejected"};
    for (std::size_t i = 0; i < star_count_count; ++i) {
        auto* label = new QLabel(count_names[i], this);
        label->setToolTip(count_tips[i]);
        counts_[i] = make_cell(QStringLiteral("star_measurement_count_") +
                               QString::fromLatin1(count_keys[i]));
        counts_[i]->setToolTip(count_tips[i]);
        const int row = static_cast<int>(i % 4);
        const int column = static_cast<int>(i / 4) * 2;
        counts->addWidget(label, row, column);
        counts->addWidget(counts_[i], row, column + 1);
    }
    counts->setColumnStretch(0, 1);
    counts->setColumnStretch(2, 1);
    outer().addLayout(counts);
    outer().addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The figures.
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(spacing::form_rows);
    grid->setVerticalSpacing(spacing::tight);
    const std::array<QString, star_figure_column_count> column_names{
        tr("Median"), tr("Mean"), tr("Deviation"), tr("Lowest"), tr("Highest"), QString()};
    const std::array<QString, star_figure_column_count> column_tips{
        tr("The middle value over the stars used."),
        tr("The arithmetic mean over the stars used."),
        tr("1.4826 × the median absolute deviation: the standard deviation of normally "
           "distributed values, little changed by outliers."),
        tr("The lowest value of a star used."),
        tr("The highest value of a star used."),
        QString()};
    for (std::size_t c = 0; c < star_figure_column_count; ++c) {
        auto* title = new QLabel(column_names[c], this);
        title->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        title->setToolTip(column_tips[c]);
        QPalette colours = title->palette();
        colours.setColor(QPalette::WindowText, secondary_text_colour());
        title->setPalette(colours);
        column_titles_[c] = title;
        grid->addWidget(title, 0, static_cast<int>(c) + 1);
    }
    // The title of the last column changes with the unit: as wide as the wider one.
    column_titles_.back()->setMinimumWidth(
        std::max(column_titles_.back()->fontMetrics().horizontalAdvance(other_unit_title(false)),
                 column_titles_.back()->fontMetrics().horizontalAdvance(other_unit_title(true))));
    const std::array<QString, star_figure_count> figure_tips{
        tr("The full width at half maximum of the fitted profile: the geometric mean of the "
           "widths along the longest and the shortest axis."),
        tr("The full width at half maximum along the longest axis."),
        tr("The diameter of the circle that holds half the light of the fitted profile."),
        tr("√(1 − (b/a)²) of the axes a and b: 0 for round stars; below about 0.4 the eye "
           "hardly sees it."),
        tr("The shortest over the longest axis: 1 for round stars."),
        tr("The exponent of the Moffat profile: small for wide wings, large for a profile close "
           "to a Gaussian.")};
    constexpr std::array<const char*, star_figure_count> figure_keys{
        "fwhm", "fwhm_major", "hfd", "eccentricity", "axis_ratio", "beta"};
    constexpr std::array<const char*, star_figure_column_count> column_keys{
        "median", "mean", "deviation", "minimum", "maximum", "other_unit"};
    for (std::size_t i = 0; i < star_figure_count; ++i) {
        auto* label = new QLabel(this);
        label->setObjectName(QStringLiteral("star_measurement_label_") +
                             QString::fromLatin1(figure_keys[i]));
        label->setToolTip(figure_tips[i]);
        figure_labels_[i] = label;
        grid->addWidget(label, static_cast<int>(i) + 1, 0);
        for (std::size_t c = 0; c < star_figure_column_count; ++c) {
            figures_[i][c] = make_cell(
                QStringLiteral("star_measurement_%1_%2")
                    .arg(QString::fromLatin1(figure_keys[i]), QString::fromLatin1(column_keys[c])));
            grid->addWidget(figures_[i][c], static_cast<int>(i) + 1, static_cast<int>(c) + 1);
        }
    }
    grid->setColumnStretch(0, 1);
    outer().addLayout(grid);
    outer().addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The pages.
    pages_ = new QTabWidget(this);
    pages_->setObjectName(QStringLiteral("star_measurement_pages"));
    pages_->setMinimumHeight(330);

    auto* map_page = new QWidget(pages_);
    auto* map_layout = new QVBoxLayout(map_page);
    auto* map_row = new QHBoxLayout;
    form_layout::set_row(*map_row);
    map_box_ = new QComboBox(map_page);
    map_box_->setObjectName(QStringLiteral("star_measurement_map_quantity"));
    map_box_->addItem(tr("FWHM"));
    map_box_->addItem(tr("Eccentricity"));
    map_box_->setStatusTip(tr("What the map shows: at each place the median of the nearest stars "
                              "used, so that single outliers do not show."));
    map_row->addWidget(new QLabel(tr("Show"), map_page));
    map_row->addWidget(map_box_);
    map_title_ = new SteadyText(map_page);
    map_title_->setObjectName(QStringLiteral("star_measurement_map_title"));
    map_title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    map_row->addWidget(map_title_, 1);
    map_layout->addLayout(map_row);
    map_view_ = new StarMapView(map_page);
    map_layout->addWidget(map_view_, 1);
    pages_->addTab(map_page, tr("Map"));

    auto* stars_page = new QWidget(pages_);
    auto* stars_layout = new QVBoxLayout(stars_page);
    auto* stars_row = new QHBoxLayout;
    stars_ = make_table(stars_page, QStringLiteral("star_measurement_stars"),
                        {tr("No."), tr("x"), tr("y"), tr("FWHM (px)"), tr("Eccentricity"),
                         tr("Angle"), tr("HFD (px)"), tr("β"), tr("S/N"), tr("Use")});
    stars_->setSortingEnabled(true);
    profile_view_ = new StarProfileView(stars_page);
    stars_row->addWidget(stars_, 1);
    stars_row->addWidget(profile_view_);
    stars_layout->addLayout(stars_row, 1);
    auto* stars_buttons = new QHBoxLayout;
    form_layout::set_row(*stars_buttons);
    copy_stars_ = new QPushButton(tr("Copy"), stars_page);
    copy_stars_->setObjectName(QStringLiteral("star_measurement_copy"));
    copy_stars_->setStatusTip(tr("Copies every star of the table, as text separated by tabs."));
    save_stars_ = new QPushButton(tr("Save as CSV..."), stars_page);
    save_stars_->setObjectName(QStringLiteral("star_measurement_save"));
    save_stars_->setStatusTip(tr("Saves every star of the table as a CSV file."));
    stars_buttons->addStretch(1);
    stars_buttons->addWidget(copy_stars_);
    stars_buttons->addWidget(save_stars_);
    stars_layout->addLayout(stars_buttons);
    pages_->addTab(stars_page, tr("Stars"));

    auto* frames_page = new QWidget(pages_);
    auto* frames_layout = new QVBoxLayout(frames_page);
    frames_ = make_table(frames_page, QStringLiteral("star_measurement_frames"),
                         {tr("File"), tr("Stars"), tr("Used"), tr("FWHM (px)"), tr("FWHM (″)"),
                          tr("Eccentricity"), tr("Background"), tr("Noise"), tr("Weight")});
    frames_->setSortingEnabled(true);
    frames_layout->addWidget(frames_, 1);
    auto* frames_buttons = new QHBoxLayout;
    form_layout::set_row(*frames_buttons);
    add_frames_ = new QPushButton(tr("Choose Files..."), frames_page);
    add_frames_->setObjectName(QStringLiteral("star_measurement_add_frames"));
    add_frames_->setStatusTip(tr("Chooses the image files to measure, such as the frames of a "
                                 "night, to find the sharp ones and those with clouds."));
    measure_frames_ = new QPushButton(tr("Measure"), frames_page);
    measure_frames_->setObjectName(QStringLiteral("star_measurement_measure_frames"));
    measure_frames_->setStatusTip(
        tr("Measures the files one after the other with the profile chosen. The weight is "
           "(S / (noise × FWHM))² with S the median flux of the brightest stars, relative to "
           "the best file: it falls with clouds, haze, a bright sky and poor seeing or focus."));
    save_frames_ = new QPushButton(tr("Save as CSV..."), frames_page);
    save_frames_->setObjectName(QStringLiteral("star_measurement_save_frames"));
    frames_buttons->addWidget(add_frames_);
    frames_buttons->addWidget(measure_frames_);
    frames_buttons->addStretch(1);
    frames_buttons->addWidget(save_frames_);
    frames_layout->addLayout(frames_buttons);
    pages_->addTab(frames_page, tr("Frames"));
    outer().addWidget(pages_, 1);
    outer().addLayout(&bottom());

    connect(map_box_, &QComboBox::currentIndexChanged, this, &StarMeasurementWindow::update_map);
    connect(widths_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        set_width_unit(index == 1 ? StarWidthUnit::arcseconds : StarWidthUnit::pixels);
    });
    connect(stars_, &QTableWidget::itemSelectionChanged, this,
            &StarMeasurementWindow::stars_selection_changed);
    connect(copy_stars_, &QPushButton::clicked, this, &StarMeasurementWindow::copy_stars);
    connect(save_stars_, &QPushButton::clicked, this, &StarMeasurementWindow::choose_stars_csv);
    connect(add_frames_, &QPushButton::clicked, this, &StarMeasurementWindow::choose_frame_files);
    connect(measure_frames_, &QPushButton::clicked, this, [this] {
        if (measuring_frames()) {
            cancel_frames();
        } else {
            measure_frames();
        }
    });
    connect(save_frames_, &QPushButton::clicked, this, &StarMeasurementWindow::choose_frames_csv);
    fill_frames();
    update_figures();
    begin();
}

StarMeasurementWindow::~StarMeasurementWindow() { cancel_frames(); }

void StarMeasurementWindow::closeEvent(QCloseEvent* event) {
    event->setAccepted(may_close(*this, *this));
}

QLabel* StarMeasurementWindow::figure_cell(StarFigure figure, StarFigureColumn column) const {
    return figures_[static_cast<std::size_t>(figure)][static_cast<std::size_t>(column)];
}

QString StarMeasurementWindow::figure_text(StarFigure figure, StarFigureColumn column) const {
    return figure_cell(figure, column)->text();
}

QString StarMeasurementWindow::figure_label(StarFigure figure) const {
    return figure_labels_[static_cast<std::size_t>(figure)]->text();
}

QString StarMeasurementWindow::column_title(StarFigureColumn column) const {
    return column_titles_[static_cast<std::size_t>(column)]->text();
}

void StarMeasurementWindow::set_width_unit(StarWidthUnit unit) {
    const int index = unit == StarWidthUnit::arcseconds ? 1 : 0;
    if (widths_box_->currentIndex() != index) {
        widths_box_->setCurrentIndex(index); // comes back here through currentIndexChanged
        return;
    }
    unit_ = unit;
    store().beginGroup(name());
    store().setValue(QStringLiteral("widths"),
                     QString::fromLatin1(unit_keys[static_cast<std::size_t>(index)]));
    store().endGroup();
    update_figures();
    update_map();
    update_star_widths();
    update_profile();
    fill_frames();
}

bool StarMeasurementWindow::widths_in_arcseconds() const {
    const Result* shown = result();
    return unit_ == StarWidthUnit::arcseconds && shown != nullptr && shown->scale &&
           std::isfinite(shown->scale->arcsec_per_pixel);
}

QString StarMeasurementWindow::count_text(StarCount count) const {
    return counts_[static_cast<std::size_t>(count)]->text();
}

QString StarMeasurementWindow::scale_text() const { return scale_->text(); }

QString StarMeasurementWindow::map_title() const { return map_title_->text(); }

QString StarMeasurementWindow::map_note() const { return map_note_; }

std::vector<ContourLabel>
StarMeasurementWindow::map_labels(const std::function<QSizeF(const QString&)>& size_of) const {
    return map_view_->labels(size_of);
}

QRectF StarMeasurementWindow::map_area() const { return map_view_->map_area(); }

std::optional<QPointF> StarMeasurementWindow::map_mark() const { return map_view_->mark_at(); }

const FieldMap& StarMeasurementWindow::map() const {
    return map_box_->currentIndex() == 1 ? eccentricity_map_ : fwhm_map_;
}

void StarMeasurementWindow::set_map_eccentricity(bool eccentricity) {
    map_box_->setCurrentIndex(eccentricity ? 1 : 0);
}

StarDetectionOptions StarMeasurementWindow::detection() const {
    StarDetectionOptions options;
    if (profile() != StarFieldProfile::gaussian) {
        options.profile = StarProfile::moffat;
    }
    if (profile() == StarFieldProfile::moffat_beta_4) {
        options.moffat_beta = 4.0;
    }
    return options;
}

// --- What is shown ------------------------------------------------------------------------------

void StarMeasurementWindow::shown_changed() {
    const Result* shown = result();
    if (shown == nullptr) {
        fwhm_map_ = {};
        eccentricity_map_ = {};
    } else if (filled_ != result_number()) {
        const StarFieldReport& report = shown->report;
        fwhm_map_ = field_map(report.measurement, report.summary.uses, FieldQuantity::fwhm);
        eccentricity_map_ =
            field_map(report.measurement, report.summary.uses, FieldQuantity::eccentricity);
    }
    update_figures();
    update_map();
    fill_stars();
}

void StarMeasurementWindow::update_figures() {
    const Result* shown = result();
    const QColor colour = stale() ? muted_text_colour() : palette().color(QPalette::WindowText);
    const auto paint = [&](QLabel* cell, const QString& text) {
        cell->setText(text);
        QPalette colours = cell->palette();
        colours.setColor(QPalette::WindowText, colour);
        cell->setPalette(colours);
    };
    // The labels say the unit shown.
    const bool arcseconds = widths_in_arcseconds();
    const std::array<QString, 3> width_names{
        arcseconds ? tr("FWHM (″)") : tr("FWHM (px)"),
        arcseconds ? tr("FWHM, longest axis (″)") : tr("FWHM, longest axis (px)"),
        arcseconds ? tr("Half flux diameter (″)") : tr("Half flux diameter (px)")};
    for (std::size_t i = 0; i < star_figure_count; ++i) {
        const std::array<QString, 3> others{tr("Eccentricity"), tr("Axis ratio"), tr("Moffat β")};
        figure_labels_[i]->setText(i < 3 ? width_names[i] : others[i - 3]);
    }
    column_titles_.back()->setText(other_unit_title(arcseconds));
    column_titles_.back()->setToolTip(
        arcseconds ? tr("The median in pixels.")
                   : tr("The median in arcseconds, where the image's header gives the scale."));
    if (shown == nullptr) {
        for (QLabel* cell : counts_) {
            paint(cell, QStringLiteral("–"));
        }
        for (auto& row : figures_) {
            for (QLabel* cell : row) {
                paint(cell, QStringLiteral("–"));
            }
        }
        scale_->setText(session() != nullptr ? tr("–") : QString());
        return;
    }
    const StarFieldSummary& summary = shown->report.summary;
    const std::array<std::size_t, star_count_count> counts{
        summary.fitted,  summary.used, summary.saturated, summary.faint,
        summary.crowded, summary.edge, summary.poor_fit,  summary.rejected};
    for (std::size_t i = 0; i < star_count_count; ++i) {
        paint(counts_[i], count_number(counts[i]));
    }
    const std::array<const StarSpread*, star_figure_count> spreads{
        &summary.fwhm,         &summary.fwhm_major, &summary.hfd,
        &summary.eccentricity, &summary.axis_ratio, &summary.beta};
    const std::array<int, star_figure_count> decimals{2, 2, 2, 3, 3, 2};
    const double arcsec = shown->scale ? shown->scale->arcsec_per_pixel : std::nan("");
    for (std::size_t i = 0; i < star_figure_count; ++i) {
        const StarSpread& spread = *spreads[i];
        const int d = decimals[i];
        // Widths in the unit shown; the others as they are.
        const double factor = i < 3 && arcseconds ? arcsec : 1.0;
        paint(figures_[i][0], star_number_text(spread.median * factor, d));
        paint(figures_[i][1], star_number_text(spread.mean * factor, d));
        paint(figures_[i][2], star_number_text(spread.deviation * factor, d));
        paint(figures_[i][3], star_number_text(spread.minimum * factor, d));
        paint(figures_[i][4], star_number_text(spread.maximum * factor, d));
        const double other = arcseconds ? spread.median : spread.median * arcsec;
        paint(figures_[i][5], i < 3 ? star_number_text(other, 2) : QStringLiteral("–"));
    }
    if (shown->scale) {
        const QString source = QString::fromStdString(shown->scale->source);
        scale_->setText(tr("%1″ per pixel, from the %2")
                            .arg(star_number_text(shown->scale->arcsec_per_pixel, 3),
                                 source == QLatin1String("plate solution")
                                     ? tr("plate solution")
                                     : tr("focal length and pixel size (%1)").arg(source)));
    } else {
        scale_->setText(unknown_scale_text(unit_ == StarWidthUnit::arcseconds));
    }
}

void StarMeasurementWindow::update_map() {
    const Result* shown = result();
    if (shown == nullptr) {
        map_contours_ = {};
        map_note_.clear();
        map_title_->setText(QString());
        map_view_->set_map(nullptr, 0, 0, {});
        map_view_->set_mark(std::nullopt);
        return;
    }
    const bool eccentricity = map_box_->currentIndex() == 1;
    const bool arcseconds = !eccentricity && widths_in_arcseconds();
    const double factor = arcseconds ? shown->scale->arcsec_per_pixel : 1.0;
    const QString unit = eccentricity ? QString() : unit_suffix(arcseconds);
    const std::size_t width = shown->report.measurement.width;
    const std::size_t height = shown->report.measurement.height;
    map_contours_ = field_contours(map(), width, height, factor);
    // The title: the median and the deviation of the stars used.
    const StarSpread& spread =
        eccentricity ? shown->report.summary.eccentricity : shown->report.summary.fwhm;
    const int decimals = eccentricity ? 3 : 2;
    map_title_->setText(tr("Stars used: median %1, deviation %2")
                            .arg(star_number_text(spread.median * factor, decimals) + unit,
                                 star_number_text(spread.deviation * factor, decimals) + unit));
    // The legend says how far apart the lines are, or why there are none.
    const ContourLevels& levels = map_contours_.levels;
    QString& note = map_note_;
    note.clear();
    if (!map().values.empty() && levels.flat) {
        if (std::isfinite(map_contours_.scatter) && map_contours_.scatter > 0.0) {
            const int scatter_decimals =
                std::max(2, step_decimals(round_step(map_contours_.scatter)));
            note = tr("flat within the scatter, ± %1")
                       .arg(star_number_text(map_contours_.scatter, scatter_decimals) + unit);
        } else {
            note = tr("flat: the same everywhere");
        }
    } else if (!levels.levels.empty()) {
        note = tr("lines every %1").arg(star_number_text(levels.step, levels.decimals) + unit);
    }
    map_view_->set_map(&map(), width, height,
                       StarMapView::Look{2, unit, factor, &map_contours_, note});
    map_view_->set_stale(stale());
    if (picked_ && *picked_ < shown->report.measurement.stars.size()) {
        const MeasuredStar& star = shown->report.measurement.stars[*picked_];
        map_view_->set_mark(QPointF(star.x, star.y));
    } else {
        map_view_->set_mark(std::nullopt);
    }
}

void StarMeasurementWindow::fill_stars() {
    const Result* shown = result();
    const bool any = shown != nullptr;
    copy_stars_->setEnabled(any);
    save_stars_->setEnabled(any);
    if (filled_ == result_number() && (shown != nullptr || stars_->rowCount() == 0)) {
        return;
    }
    filled_ = result_number();
    picked_.reset();
    const QSignalBlocker blocker(stars_);
    stars_->setSortingEnabled(false);
    stars_->clearContents();
    if (shown == nullptr) {
        stars_->setRowCount(0);
        profile_view_->set_star(nullptr, std::nullopt);
        stars_->setSortingEnabled(true);
        return;
    }
    const std::vector<MeasuredStar>& stars = shown->report.measurement.stars;
    stars_->setRowCount(static_cast<int>(stars.size()));
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const MeasuredStar& star = stars[i];
        const int row = static_cast<int>(i);
        auto* number = new NumberItem(count_number(i + 1), static_cast<double>(i));
        number->setData(Qt::UserRole + 1, static_cast<qulonglong>(i));
        stars_->setItem(row, 0, number);
        stars_->setItem(row, 1, new NumberItem(star_number_text(star.x, 1), star.x));
        stars_->setItem(row, 2, new NumberItem(star_number_text(star.y, 1), star.y));
        stars_->setItem(row, fwhm_column, new NumberItem(QString(), star.fwhm));
        stars_->setItem(row, 4,
                        new NumberItem(star_number_text(star.eccentricity, 3), star.eccentricity));
        stars_->setItem(row, 5, new NumberItem(star_number_text(star.angle, 0), star.angle));
        stars_->setItem(row, hfd_column, new NumberItem(QString(), star.hfd));
        stars_->setItem(row, 7, new NumberItem(star_number_text(star.beta, 2), star.beta));
        stars_->setItem(
            row, 8,
            new NumberItem(star_number_text(star.signal_to_noise, 0), star.signal_to_noise));
        stars_->setItem(row, 9, text_item(use_text(shown->report.summary.uses[i])));
    }
    stars_->setSortingEnabled(true);
    update_star_widths();
    stars_->resizeColumnsToContents();
    profile_view_->set_star(nullptr, std::nullopt);
}

void StarMeasurementWindow::update_star_widths() {
    const bool arcseconds = widths_in_arcseconds();
    stars_->horizontalHeaderItem(fwhm_column)
        ->setText(arcseconds ? tr("FWHM (″)") : tr("FWHM (px)"));
    stars_->horizontalHeaderItem(hfd_column)->setText(arcseconds ? tr("HFD (″)") : tr("HFD (px)"));
    const Result* shown = result();
    if (shown == nullptr) {
        return;
    }
    const double factor = arcseconds ? shown->scale->arcsec_per_pixel : 1.0;
    const std::vector<MeasuredStar>& stars = shown->report.measurement.stars;
    // The rows stay where they are while their widths change.
    const QSignalBlocker blocker(stars_);
    stars_->setSortingEnabled(false);
    for (int row = 0; row < stars_->rowCount(); ++row) {
        const QTableWidgetItem* first = stars_->item(row, 0);
        if (first == nullptr) {
            continue;
        }
        const auto index = static_cast<std::size_t>(first->data(Qt::UserRole + 1).toULongLong());
        if (index >= stars.size()) {
            continue;
        }
        for (const auto& [column, width] :
             {std::pair{fwhm_column, stars[index].fwhm}, std::pair{hfd_column, stars[index].hfd}}) {
            QTableWidgetItem* item = stars_->item(row, column);
            item->setText(star_number_text(width * factor, 2));
            item->setData(Qt::UserRole, width * factor);
        }
    }
    stars_->setSortingEnabled(true);
}

void StarMeasurementWindow::stars_selection_changed() {
    const QList<QTableWidgetItem*> chosen = stars_->selectedItems();
    std::optional<std::size_t> index;
    for (const QTableWidgetItem* item : chosen) {
        const QTableWidgetItem* first = stars_->item(item->row(), 0);
        if (first != nullptr) {
            index = static_cast<std::size_t>(first->data(Qt::UserRole + 1).toULongLong());
            break;
        }
    }
    picked_ = index;
    update_map();
    update_profile();
    const Result* shown = result();
    if (index && shown != nullptr && *index < shown->report.measurement.stars.size() &&
        session() != nullptr) {
        const MeasuredStar& star = shown->report.measurement.stars[*index];
        emit star_picked(session(), star.x, star.y);
    }
}

void StarMeasurementWindow::pick_star(std::optional<std::size_t> index) {
    if (!index) {
        stars_->clearSelection();
        return;
    }
    for (int row = 0; row < stars_->rowCount(); ++row) {
        const QTableWidgetItem* first = stars_->item(row, 0);
        if (first != nullptr && first->data(Qt::UserRole + 1).toULongLong() == *index) {
            stars_->selectRow(row);
            stars_->scrollToItem(first);
            return;
        }
    }
}

void StarMeasurementWindow::update_profile() {
    const Result* shown = result();
    if (shown == nullptr || !picked_ || *picked_ >= shown->report.measurement.stars.size()) {
        profile_view_->set_star(nullptr, std::nullopt);
        return;
    }
    profile_view_->set_scale(widths_in_arcseconds() ? shown->scale->arcsec_per_pixel
                                                    : std::nan(""));
    profile_view_->set_star(result_image(), shown->report.measurement.stars[*picked_]);
}

// --- Copy and CSV of the stars ------------------------------------------------------------------

QString StarMeasurementWindow::stars_tab_separated_text() const {
    // In the table's order, the widths in pixels and in arcseconds whichever unit is shown, so
    // that what is copied or saved does not depend on that choice.
    QStringList lines{QStringList{tr("No."), tr("x"), tr("y"), tr("FWHM"), tr("FWHM arcsec"),
                                  tr("Eccentricity"), tr("Angle"), tr("HFD"), tr("HFD arcsec"),
                                  tr("β"), tr("S/N"), tr("Use")}
                          .join(QLatin1Char('\t'))};
    const Result* shown = result();
    if (shown == nullptr) {
        return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
    }
    const std::vector<MeasuredStar>& stars = shown->report.measurement.stars;
    const double arcsec = shown->scale ? shown->scale->arcsec_per_pixel : std::nan("");
    const auto number = [](double value, int decimals) {
        return std::isfinite(value) ? star_number_text(value, decimals) : QString();
    };
    for (int row = 0; row < stars_->rowCount(); ++row) {
        const QTableWidgetItem* first = stars_->item(row, 0);
        if (first == nullptr) {
            continue;
        }
        const auto index = static_cast<std::size_t>(first->data(Qt::UserRole + 1).toULongLong());
        if (index >= stars.size()) {
            continue;
        }
        const MeasuredStar& star = stars[index];
        lines << QStringList{count_number(index + 1),
                             number(star.x, 1),
                             number(star.y, 1),
                             number(star.fwhm, 2),
                             number(star.fwhm * arcsec, 2),
                             number(star.eccentricity, 3),
                             number(star.angle, 0),
                             number(star.hfd, 2),
                             number(star.hfd * arcsec, 2),
                             number(star.beta, 2),
                             number(star.signal_to_noise, 0),
                             use_text(shown->report.summary.uses[index])}
                     .join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString StarMeasurementWindow::stars_csv_text() const {
    QStringList lines{QStringLiteral("# ") + tr("Starbench star measurement")};
    if (const ImageSession* target = session()) {
        const QString file = QFileInfo(target->file_path()).fileName();
        lines << QStringLiteral("# ") + (file.isEmpty()
                                             ? tr("Image: %1").arg(target->name())
                                             : tr("Image: %1, file %2").arg(target->name(), file));
    }
    lines << QStringLiteral("# ") + tr("Profile: %1").arg(profile_box()->currentText());
    if (const Result* shown = result(); shown != nullptr && shown->scale) {
        lines << QStringLiteral("# ") +
                     tr("Scale: %1 arcseconds per pixel")
                         .arg(star_number_text(shown->scale->arcsec_per_pixel, 4));
    }
    for (const QString& line : stars_tab_separated_text().split(QLatin1Char('\n'))) {
        if (line.isEmpty()) {
            continue;
        }
        QStringList fields;
        for (const QString& field : line.split(QLatin1Char('\t'))) {
            fields << star_csv_field(field);
        }
        lines << fields.join(QLatin1Char(','));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

namespace {

bool write_text(const QString& file_path, const QString& text, QString& problem) {
    QSaveFile file(file_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit()) {
        problem = file.errorString();
        return false;
    }
    return true;
}

} // namespace

bool StarMeasurementWindow::save_stars_csv(const QString& file_path) {
    QString problem;
    if (!write_text(file_path, stars_csv_text(), problem)) {
        set_status(tr("%1 could not be written: %2").arg(QFileInfo(file_path).fileName(), problem),
                   true);
        return false;
    }
    set_status(tr("Saved as %1.").arg(QFileInfo(file_path).fileName()));
    return true;
}

QString StarMeasurementWindow::save_name(const QString& title, const QString& name) {
    store().beginGroup(this->name());
    QString folder = store().value(QStringLiteral("folder")).toString();
    store().endGroup();
    const ImageSession* target = session();
    if (folder.isEmpty() && target != nullptr && !target->file_path().isEmpty()) {
        folder = QFileInfo(target->file_path()).absolutePath();
    }
    const QString chosen = file_dialogs::save_file(
        this, title, folder.isEmpty() ? name : folder + QLatin1Char('/') + name,
        tr("CSV files (*.csv)"));
    if (!chosen.isEmpty()) {
        store().beginGroup(this->name());
        store().setValue(QStringLiteral("folder"), QFileInfo(chosen).absolutePath());
        store().endGroup();
    }
    return chosen;
}

void StarMeasurementWindow::choose_stars_csv() {
    const ImageSession* target = session();
    const QString chosen =
        save_name(tr("Save Stars as CSV"),
                  target != nullptr ? tr("%1 stars.csv").arg(target->name()) : tr("stars.csv"));
    if (!chosen.isEmpty()) {
        save_stars_csv(chosen);
    }
}

void StarMeasurementWindow::copy_stars() const {
    QGuiApplication::clipboard()->setText(stars_tab_separated_text());
}

// --- Frames -------------------------------------------------------------------------------------

void StarMeasurementWindow::set_frame_measurement(FrameMeasurement measurement) {
    frame_measurement_ = std::move(measurement);
}

void StarMeasurementWindow::choose_frame_files() {
    const QStringList files = file_dialogs::open_files(this, tr("Choose Files to Measure"),
                                                       QString(), image_files_filter());
    if (!files.isEmpty()) {
        set_frame_files(files);
    }
}

void StarMeasurementWindow::set_frame_files(const QStringList& files) {
    cancel_frames();
    frame_files_ = files;
    frame_rows_.clear();
    fill_frames();
}

void StarMeasurementWindow::measure_frames() {
    cancel_frames();
    frame_rows_.clear();
    if (frame_files_.isEmpty()) {
        fill_frames();
        return;
    }
    frame_cancel_ = std::make_shared<std::atomic<bool>>(false);
    fill_frames();
    measure_next_frame(0, ++frame_run_);
}

void StarMeasurementWindow::cancel_frames() {
    if (frame_cancel_) {
        frame_cancel_->store(true);
        frame_cancel_.reset();
        ++frame_run_;
        if (measure_frames_ != nullptr) {
            fill_frames();
        }
    }
}

void StarMeasurementWindow::measure_next_frame(std::size_t index, std::uint64_t run) {
    if (run != frame_run_ || !frame_cancel_) {
        return;
    }
    if (index >= static_cast<std::size_t>(frame_files_.size())) {
        frame_cancel_.reset();
        fill_frames();
        set_status(tr("%n files measured.", nullptr, static_cast<int>(frame_rows_.size())));
        return;
    }
    set_status(tr("Measuring file %1 of %2...")
                   .arg(index + 1)
                   .arg(static_cast<qsizetype>(frame_files_.size())));
    const QString file = frame_files_[static_cast<qsizetype>(index)];
    run_in_background<StarFrameRow>(
        *QThreadPool::globalInstance(), this,
        [measurement = frame_measurement_, file, options = detection(),
         cancel = frame_cancel_](const std::function<void(double)>& /*progress*/) {
            return measurement(file, options, *cancel);
        },
        [this, index, run, file](Outcome<StarFrameRow> outcome) {
            if (run != frame_run_) {
                return;
            }
            if (auto* measured = std::get_if<StarFrameRow>(&outcome)) {
                frame_rows_.push_back(std::move(*measured));
            } else {
                const Failure& failure = std::get<Failure>(outcome);
                if (failure.kind == Failure::Kind::cancelled) {
                    return;
                }
                StarFrameRow row;
                row.file = file;
                row.problem = failure.message;
                frame_rows_.push_back(std::move(row));
            }
            fill_frames();
            measure_next_frame(index + 1, run);
        });
}

std::vector<double> StarMeasurementWindow::relative_weights() const {
    double best = 0.0;
    for (const StarFrameRow& row : frame_rows_) {
        if (row.problem.isEmpty() && std::isfinite(row.weight)) {
            best = std::max(best, row.weight);
        }
    }
    std::vector<double> weights;
    for (const StarFrameRow& row : frame_rows_) {
        weights.push_back(row.problem.isEmpty() && best > 0.0 ? row.weight / best : std::nan(""));
    }
    return weights;
}

void StarMeasurementWindow::fill_frames() {
    measure_frames_->setText(measuring_frames() ? tr("Stop") : tr("Measure"));
    measure_frames_->setEnabled(!frame_files_.isEmpty());
    save_frames_->setEnabled(!frame_rows_.empty() && !measuring_frames());
    // FWHM in both units, the one chosen first; a file without a scale has none in arcseconds.
    const bool arcseconds = unit_ == StarWidthUnit::arcseconds;
    frames_->horizontalHeaderItem(3)->setText(arcseconds ? tr("FWHM (″)") : tr("FWHM (px)"));
    frames_->horizontalHeaderItem(4)->setText(arcseconds ? tr("FWHM (px)") : tr("FWHM (″)"));
    frames_->setSortingEnabled(false);
    frames_->clearContents();
    frames_->setRowCount(static_cast<int>(frame_files_.size()));
    const std::vector<double> weights = relative_weights();
    for (qsizetype i = 0; i < frame_files_.size(); ++i) {
        const auto row = static_cast<int>(i);
        auto* name = text_item(QFileInfo(frame_files_[i]).fileName());
        name->setToolTip(frame_files_[i]);
        frames_->setItem(row, 0, name);
        const auto index = static_cast<std::size_t>(i);
        if (index >= frame_rows_.size()) {
            for (int c = 1; c < frames_->columnCount(); ++c) {
                frames_->setItem(row, c, new NumberItem(QStringLiteral("–"), std::nan("")));
            }
            continue;
        }
        const StarFrameRow& measured = frame_rows_[index];
        if (!measured.problem.isEmpty()) {
            name->setToolTip(measured.problem);
            name->setForeground(problem_colour());
            for (int c = 1; c < frames_->columnCount(); ++c) {
                frames_->setItem(row, c, new NumberItem(QStringLiteral("–"), std::nan("")));
            }
            continue;
        }
        frames_->setItem(
            row, 1,
            new NumberItem(count_number(measured.stars), static_cast<double>(measured.stars)));
        frames_->setItem(
            row, 2,
            new NumberItem(count_number(measured.used), static_cast<double>(measured.used)));
        const double first = arcseconds ? measured.arcsec : measured.fwhm;
        const double second = arcseconds ? measured.fwhm : measured.arcsec;
        frames_->setItem(row, 3, new NumberItem(star_number_text(first, 2), first));
        frames_->setItem(row, 4, new NumberItem(star_number_text(second, 2), second));
        frames_->setItem(
            row, 5,
            new NumberItem(star_number_text(measured.eccentricity, 3), measured.eccentricity));
        frames_->setItem(
            row, 6, new NumberItem(star_number_text(measured.background, 5), measured.background));
        frames_->setItem(row, 7,
                         new NumberItem(star_number_text(measured.noise, 6), measured.noise));
        frames_->setItem(row, 8,
                         new NumberItem(star_number_text(weights[index], 3), weights[index]));
    }
    frames_->setSortingEnabled(true);
}

QString StarMeasurementWindow::frames_csv_text() const {
    QStringList lines{QStringLiteral("# ") + tr("Starbench star measurement of files"),
                      QStringLiteral("# ") + tr("Profile: %1").arg(profile_box()->currentText()),
                      QStringLiteral("# ") +
                          tr("Weight: (S / (noise x FWHM))^2 relative to the best file")};
    lines << QStringList{tr("File"),        tr("Stars"),        tr("Used"),       tr("FWHM"),
                         tr("FWHM arcsec"), tr("Eccentricity"), tr("Background"), tr("Noise"),
                         tr("Weight"),      tr("Problem")}
                 .join(QLatin1Char(','));
    const std::vector<double> weights = relative_weights();
    const auto field = [](double value, int decimals) {
        return std::isfinite(value) ? number_locale().toString(value, 'f', decimals) : QString();
    };
    for (std::size_t i = 0; i < frame_rows_.size(); ++i) {
        const StarFrameRow& row = frame_rows_[i];
        const bool ok = row.problem.isEmpty();
        lines << QStringList{star_csv_field(QFileInfo(row.file).fileName()),
                             ok ? count_number(row.stars) : QString(),
                             ok ? count_number(row.used) : QString(),
                             ok ? field(row.fwhm, 3) : QString(),
                             ok ? field(row.arcsec, 3) : QString(),
                             ok ? field(row.eccentricity, 4) : QString(),
                             ok ? field(row.background, 6) : QString(),
                             ok ? field(row.noise, 7) : QString(),
                             field(weights[i], 4),
                             star_csv_field(row.problem)}
                     .join(QLatin1Char(','));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool StarMeasurementWindow::save_frames_csv(const QString& file_path) {
    QString problem;
    if (!write_text(file_path, frames_csv_text(), problem)) {
        set_status(tr("%1 could not be written: %2").arg(QFileInfo(file_path).fileName(), problem),
                   true);
        return false;
    }
    set_status(tr("Saved as %1.").arg(QFileInfo(file_path).fileName()));
    return true;
}

void StarMeasurementWindow::choose_frames_csv() {
    const QString chosen = save_name(tr("Save Frames as CSV"), tr("frames.csv"));
    if (!chosen.isEmpty()) {
        save_frames_csv(chosen);
    }
}

} // namespace starbench::app
