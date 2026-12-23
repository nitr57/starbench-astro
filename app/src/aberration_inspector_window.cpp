// SPDX-License-Identifier: GPL-3.0-or-later

#include "aberration_inspector_window.h"

#include "background.h"
#include "form_layout.h"
#include "image_session.h"
#include "numbers.h"
#include "spacing.h"
#include "style.h"

#include <starbench/process.h>

#include <QComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// The widest text a figure can show.
const char* const widest_figure = "-00.00 ± 00.00 px (-000 %) towards -000°";

/// The largest side of a mosaic the window makes, in pixels.
constexpr std::size_t largest_mosaic = 4096;

constexpr std::array<std::size_t, 6> magnifications{1, 1, 1, 2, 3, 4};
constexpr std::array<std::size_t, 6> reductions{4, 2, 1, 1, 1, 1};

QString px(double value) {
    return AberrationInspectorWindow::tr("%1 px").arg(star_number_text(value, 2));
}

QString percent(double share) { return star_number_text(100.0 * share, 0); }

/// Where an angle (degrees from the x axis towards y, y downwards) points, in words.
QString side_words(double degrees) {
    const double turned = std::fmod(std::fmod(degrees, 360.0) + 360.0 + 22.5, 360.0);
    switch (static_cast<int>(turned / 45.0)) {
    case 0:
        return AberrationInspectorWindow::tr("the right");
    case 1:
        return AberrationInspectorWindow::tr("the bottom right");
    case 2:
        return AberrationInspectorWindow::tr("the bottom");
    case 3:
        return AberrationInspectorWindow::tr("the bottom left");
    case 4:
        return AberrationInspectorWindow::tr("the left");
    case 5:
        return AberrationInspectorWindow::tr("the top left");
    case 6:
        return AberrationInspectorWindow::tr("the top");
    default:
        break;
    }
    return AberrationInspectorWindow::tr("the top right");
}

/// An axis (an angle modulo 180 degrees) in words.
QString axis_words(double degrees) {
    const double turned = std::fmod(std::fmod(degrees, 180.0) + 180.0 + 22.5, 180.0);
    switch (static_cast<int>(turned / 45.0)) {
    case 0:
        return AberrationInspectorWindow::tr("left to right");
    case 1:
        return AberrationInspectorWindow::tr("top left to bottom right");
    case 2:
        return AberrationInspectorWindow::tr("top to bottom");
    default:
        break;
    }
    return AberrationInspectorWindow::tr("top right to bottom left");
}

QString degrees_text(double degrees) {
    return AberrationInspectorWindow::tr("%1°").arg(star_number_text(degrees, 0));
}

/// The mosaic as the screen shows it.
QImage mosaic_picture(const Image& image) {
    QImage picture(static_cast<int>(image.width()), static_cast<int>(image.height()),
                   QImage::Format_RGB32);
    const bool colour = image.channels() >= 3;
    for (std::size_t y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(picture.scanLine(static_cast<int>(y)));
        for (std::size_t x = 0; x < image.width(); ++x) {
            const auto level = [&](std::size_t c) {
                const float value = image.at(x, y, c);
                return std::isfinite(value)
                           ? static_cast<int>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F))
                           : 0;
            };
            const int r = level(0);
            line[x] = colour ? qRgb(r, level(1), level(2)) : qRgb(r, r, r);
        }
    }
    return picture;
}

} // namespace

// --- The mosaic ---------------------------------------------------------------------------------

/// The mosaic scaled to fit, with the labels of its crops.
class MosaicView : public QWidget {
  public:
    explicit MosaicView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("aberration_mosaic"));
        setMinimumSize(420, 420);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void set_mosaic(QImage picture, std::vector<QRect> crops) {
        picture_ = std::move(picture);
        crops_ = std::move(crops);
        update();
    }
    void set_labels(std::vector<QString> labels) {
        labels_ = std::move(labels);
        update();
    }
    void set_stale(bool stale) {
        if (stale != stale_) {
            stale_ = stale;
            update();
        }
    }
    void set_message(const QString& message) {
        message_ = message;
        update();
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.fillRect(rect(), workspace_colour());
        if (picture_.isNull()) {
            painter.setPen(workspace_text_colour());
            painter.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap,
                             message_);
            return;
        }
        const double scale = std::min(static_cast<double>(width()) / picture_.width(),
                                      static_cast<double>(height()) / picture_.height());
        const double w = picture_.width() * scale;
        const double h = picture_.height() * scale;
        const QRectF target((width() - w) / 2.0, (height() - h) / 2.0, w, h);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, scale < 1.0);
        painter.setOpacity(stale_ ? 0.5 : 1.0);
        painter.drawImage(target, picture_);
        painter.setOpacity(1.0);
        QColor box = workspace_colour();
        box.setAlpha(190);
        const QFontMetrics metrics(font());
        for (std::size_t k = 0; k < crops_.size() && k < labels_.size(); ++k) {
            const QRect& crop = crops_[k];
            const QRectF place(target.left() + crop.left() * scale,
                               target.top() + crop.top() * scale, crop.width() * scale,
                               crop.height() * scale);
            const QString& text = labels_[k];
            const QRectF label(place.left() + 3.0, place.bottom() - metrics.height() - 5.0,
                               std::min(place.width() - 6.0,
                                        static_cast<double>(metrics.horizontalAdvance(text)) + 8.0),
                               metrics.height() + 2.0);
            painter.fillRect(label, box);
            painter.setPen(workspace_text_colour());
            painter.drawText(
                label, Qt::AlignCenter,
                metrics.elidedText(text, Qt::ElideRight, static_cast<int>(label.width())));
        }
    }

  private:
    QImage picture_;
    std::vector<QRect> crops_;
    std::vector<QString> labels_;
    bool stale_ = false;
    QString message_;
};

// --- The window ---------------------------------------------------------------------------------

AberrationInspectorWindow::AberrationInspectorWindow(
    std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store, QWidget* parent)
    : StarFieldWindow(std::move(open_sessions), store, QStringLiteral("aberration_inspector"),
                      parent) {
    setObjectName(QStringLiteral("aberration_inspector_window"));
    setWindowTitle(tr("Aberration Inspector"));

    this->store().beginGroup(name());
    const int stored_grid = this->store().value(QStringLiteral("grid"), 3).toInt();
    const int stored_crop = this->store().value(QStringLiteral("crop"), 192).toInt();
    const int stored_zoom = this->store().value(QStringLiteral("zoom"), 2).toInt();
    this->store().endGroup();

    auto* mosaic_label = new QLabel(tr("Mosaic"), this);
    auto* mosaic_row = new QHBoxLayout;
    form_layout::set_row(*mosaic_row);
    grid_box_ = new QComboBox(this);
    grid_box_->setObjectName(QStringLiteral("aberration_grid"));
    grid_box_->addItem(tr("3 × 3"), 3);
    grid_box_->addItem(tr("5 × 5"), 5);
    grid_box_->setCurrentIndex(stored_grid == 5 ? 1 : 0);
    grid_box_->setStatusTip(tr("The crops of the mosaic, and the zones whose stars are compared: "
                               "corners, middles of the edges and centre, or a finer grid."));
    crop_box_ = new QSpinBox(this);
    crop_box_->setObjectName(QStringLiteral("aberration_crop"));
    crop_box_->setRange(32, 1024);
    crop_box_->setSingleStep(32);
    crop_box_->setValue(std::clamp(stored_crop, 32, 1024));
    crop_box_->setSuffix(tr(" px"));
    crop_box_->setStatusTip(tr("The size of each crop in pixels of the image."));
    zoom_box_ = new QComboBox(this);
    zoom_box_->setObjectName(QStringLiteral("aberration_zoom"));
    for (const QString& text : {tr("1:4"), tr("1:2"), tr("1:1"), tr("2:1"), tr("3:1"), tr("4:1")}) {
        zoom_box_->addItem(text);
    }
    zoom_box_->setCurrentIndex(std::clamp(stored_zoom, 0, 5));
    zoom_box_->setStatusTip(tr("How large each crop is shown: 2:1 shows each pixel as 2 × 2."));
    mosaic_row->addWidget(grid_box_);
    mosaic_row->addWidget(new QLabel(tr("Crop"), this));
    mosaic_row->addWidget(crop_box_);
    mosaic_row->addWidget(new QLabel(tr("Zoom"), this));
    mosaic_row->addWidget(zoom_box_);
    mosaic_row->addStretch(1);
    choices().addWidget(mosaic_label, 2, 0);
    choices().addLayout(mosaic_row, 2, 1);
    outer().addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(form_layout::section_spacing);
    view_ = new MosaicView(this);
    middle->addWidget(view_, 1);

    // The figures and the verdict beside the mosaic.
    auto* side = new QVBoxLayout;
    side->setSpacing(form_layout::row_spacing);
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    const int cell_width =
        QFontMetrics(fixed).horizontalAdvance(QString::fromUtf8(widest_figure)) + 4;
    auto* figures = new QGridLayout;
    figures->setContentsMargins(0, 0, 0, 0);
    figures->setHorizontalSpacing(spacing::form_rows);
    figures->setVerticalSpacing(spacing::tight);
    const std::array<QString, aberration_figure_count> names{
        tr("FWHM at the centre"), tr("At the corners"), tr("Tilt"),
        tr("Curvature"),          tr("Two sides"),      tr("Shared elongation"),
        tr("Radial elongation")};
    const std::array<QString, aberration_figure_count> tips{
        tr("The FWHM fitted to the stars at the centre of the image."),
        tr("The FWHM fitted at the corners: top left, top right / bottom left, bottom right."),
        tr("The plane fitted to FWHM: the difference between the best and the worst corner, "
           "its standard error, its share of the median FWHM and where the stars grow."),
        tr("How much wider the stars are at the corners than at the centre, without the tilt and "
           "the difference of two sides. Positive when the corners are worse."),
        tr("How much wider the stars are on two opposite sides than on the other two, and the "
           "axis of the worse sides."),
        tr("The eccentricity every star shares, and its direction: tracking, wind, flexure."),
        tr("The eccentricity of the stars at the corners along the radius (negative: across "
           "it): the spacing of a flattener or corrector, or off-axis aberrations.")};
    constexpr std::array<const char*, aberration_figure_count> keys{
        "centre", "corners", "tilt", "curvature", "two_sides", "shared", "radial"};
    for (std::size_t i = 0; i < aberration_figure_count; ++i) {
        auto* label = new QLabel(names[i], this);
        label->setToolTip(tips[i]);
        auto* cell = new QLabel(QStringLiteral("–"), this);
        cell->setObjectName(QStringLiteral("aberration_") + QString::fromLatin1(keys[i]));
        cell->setFont(fixed);
        cell->setFixedWidth(cell_width);
        cell->setToolTip(tips[i]);
        cell->setTextInteractionFlags(Qt::TextSelectableByMouse);
        figures->addWidget(label, static_cast<int>(i), 0);
        figures->addWidget(cell, static_cast<int>(i), 1);
        figures_[i] = cell;
    }
    side->addLayout(figures);
    verdict_ = new QPlainTextEdit(this);
    verdict_->setObjectName(QStringLiteral("aberration_verdict"));
    verdict_->setReadOnly(true);
    verdict_->setMinimumHeight(QFontMetrics(font()).lineSpacing() * 9);
    verdict_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    side->addWidget(verdict_, 1);
    auto* help = new QLabel(
        tr("One frame in focus cannot tell on which side of the focus a part of the field "
           "lies: a worse corner may be focused before or behind the sensor. To tell, compare "
           "frames taken a little inside and outside focus."),
        this);
    help->setObjectName(QStringLiteral("aberration_help"));
    help->setWordWrap(true);
    help->setMaximumWidth(cell_width + 200);
    QPalette muted = help->palette();
    muted.setColor(QPalette::WindowText, secondary_text_colour());
    help->setPalette(muted);
    side->addWidget(help);
    middle->addLayout(side);
    outer().addLayout(middle, 1);

    new_image_ = new QPushButton(tr("New Image"), this);
    new_image_->setObjectName(QStringLiteral("aberration_new_image"));
    new_image_->setStatusTip(tr("Opens the mosaic as a new image, with the stretch shown."));
    bottom().addWidget(new_image_);
    outer().addLayout(&bottom());

    connect(grid_box_, &QComboBox::currentIndexChanged, this,
            &AberrationInspectorWindow::options_changed);
    connect(crop_box_, &QSpinBox::valueChanged, this, &AberrationInspectorWindow::options_changed);
    connect(zoom_box_, &QComboBox::currentIndexChanged, this,
            &AberrationInspectorWindow::options_changed);
    connect(new_image_, &QPushButton::clicked, this, [this] {
        if (mosaic_ && session() != nullptr) {
            emit new_image_requested(mosaic_->image, tr("%1 aberrations").arg(session()->name()),
                                     QStringLiteral("%1 aberrations").arg(session()->name()));
        }
    });
    begin();
}

AberrationInspectorWindow::~AberrationInspectorWindow() {
    if (mosaic_cancel_) {
        mosaic_cancel_->store(true);
    }
}

QWidget* AberrationInspectorWindow::mosaic_view() const { return view_; }

void AberrationInspectorWindow::set_display_transfers(DisplayTransfers transfers) {
    display_transfers_ = std::move(transfers);
    make_mosaic_now();
}

void AberrationInspectorWindow::display_changed() { make_mosaic_now(); }

void AberrationInspectorWindow::set_grid(std::size_t grid) {
    grid_box_->setCurrentIndex(grid == 5 ? 1 : 0);
}

std::size_t AberrationInspectorWindow::grid() const {
    return static_cast<std::size_t>(grid_box_->currentData().toInt());
}

void AberrationInspectorWindow::set_crop(std::size_t crop) {
    crop_box_->setValue(static_cast<int>(crop));
}

std::size_t AberrationInspectorWindow::crop() const {
    return static_cast<std::size_t>(crop_box_->value());
}

void AberrationInspectorWindow::set_zoom(AberrationZoom zoom) {
    zoom_box_->setCurrentIndex(static_cast<int>(zoom));
}

AberrationZoom AberrationInspectorWindow::zoom() const {
    return static_cast<AberrationZoom>(zoom_box_->currentIndex());
}

void AberrationInspectorWindow::options_changed() {
    store().beginGroup(name());
    store().setValue(QStringLiteral("grid"), static_cast<int>(grid()));
    store().setValue(QStringLiteral("crop"), crop_box_->value());
    store().setValue(QStringLiteral("zoom"), zoom_box_->currentIndex());
    store().endGroup();
    schedule();
    make_mosaic_now();
}

void AberrationInspectorWindow::complete_request(Request& request) const {
    request.options.grid = grid();
}

bool AberrationInspectorWindow::same_options(const Request& a, const Request& b) const {
    return a.options.grid == b.options.grid;
}

MosaicOptions AberrationInspectorWindow::mosaic_options() const {
    MosaicOptions options;
    options.grid = grid();
    options.crop_size = crop();
    const auto zoom_index = static_cast<std::size_t>(zoom_box_->currentIndex());
    options.magnify = magnifications[zoom_index];
    options.reduce = reductions[zoom_index];
    return options;
}

// --- The mosaic ---------------------------------------------------------------------------------

void AberrationInspectorWindow::make_mosaic_now() {
    ImageSession* target = session();
    std::shared_ptr<const Image> image = target != nullptr ? target->image() : nullptr;
    if (!image || !isVisible()) {
        if (!image) {
            if (mosaic_cancel_) {
                mosaic_cancel_->store(true);
                mosaic_cancel_.reset();
            }
            ++mosaic_run_;
            mosaic_.reset();
            mosaic_image_.reset();
            view_->set_mosaic(QImage(), {});
            view_->set_message(target == nullptr ? tr("No image") : QString());
            new_image_->setEnabled(false);
        }
        return;
    }
    MosaicOptions options = mosaic_options();
    options.crop_size = std::min({options.crop_size, image->width(), image->height()});
    std::vector<DisplayTransfer> transfers =
        display_transfers_ ? display_transfers_(target) : std::vector<DisplayTransfer>{};
    if (transfers.size() != display_channel_count(*image)) {
        transfers.clear();
    }
    if (image == mosaic_image_ && transfers == mosaic_transfers_ &&
        options.grid == mosaic_made_.grid && options.crop_size == mosaic_made_.crop_size &&
        options.magnify == mosaic_made_.magnify && options.reduce == mosaic_made_.reduce) {
        return;
    }
    if (mosaic_cancel_) {
        mosaic_cancel_->store(true);
    }
    const std::uint64_t run = ++mosaic_run_;
    mosaic_image_ = image;
    mosaic_transfers_ = transfers;
    mosaic_made_ = options;
    const std::size_t side = options.grid * options.crop_size * options.magnify / options.reduce +
                             (options.grid - 1) * options.separation;
    if (side > largest_mosaic) {
        mosaic_cancel_.reset();
        mosaic_.reset();
        view_->set_mosaic(QImage(), {});
        view_->set_message(
            tr("The mosaic would be %1 pixels wide: choose a smaller crop or zoom.").arg(side));
        new_image_->setEnabled(false);
        return;
    }
    mosaic_cancel_ = std::make_shared<std::atomic<bool>>(false);
    view_->set_stale(true);
    struct Made {
        Mosaic mosaic;
        QImage picture;
    };
    run_in_background<Made>(
        *QThreadPool::globalInstance(), this,
        [image, transfers, options,
         cancel = mosaic_cancel_](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            Made made;
            made.mosaic = make_mosaic(*image, transfers, options, context);
            made.picture = mosaic_picture(made.mosaic.image);
            return made;
        },
        [this, run](Outcome<Made> outcome) {
            if (run != mosaic_run_) {
                return;
            }
            mosaic_cancel_.reset();
            view_->set_stale(false);
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                mosaic_.reset();
                view_->set_mosaic(QImage(), {});
                view_->set_message(
                    failure->kind == Failure::Kind::cancelled
                        ? QString()
                        : tr("The mosaic could not be made: %1").arg(failure->message));
                new_image_->setEnabled(false);
                return;
            }
            Made& made = std::get<Made>(outcome);
            std::vector<QRect> crops;
            const auto shown = static_cast<int>(mosaic_made_.crop_size * mosaic_made_.magnify /
                                                mosaic_made_.reduce);
            for (const auto& place : made.mosaic.places) {
                crops.emplace_back(static_cast<int>(place[0]), static_cast<int>(place[1]), shown,
                                   shown);
            }
            mosaic_ = std::move(made.mosaic);
            view_->set_mosaic(std::move(made.picture), std::move(crops));
            new_image_->setEnabled(true);
            update_labels();
        });
}

std::vector<QString> AberrationInspectorWindow::crop_labels() const {
    std::vector<QString> labels;
    const Result* shown = result();
    if (!mosaic_ || shown == nullptr) {
        return labels;
    }
    const StarFieldReport& report = shown->report;
    const std::vector<ZoneFigures> zones =
        zone_figures(report.measurement, report.summary.uses, mosaic_->crops);
    for (const ZoneFigures& zone : zones) {
        labels.push_back(zone.stars == 0 ? tr("no stars")
                                         : tr("%1 px  e %2")
                                               .arg(star_number_text(zone.fwhm, 2),
                                                    star_number_text(zone.eccentricity, 2)));
    }
    return labels;
}

void AberrationInspectorWindow::update_labels() { view_->set_labels(crop_labels()); }

// --- The evaluation -----------------------------------------------------------------------------

void AberrationInspectorWindow::shown_changed() {
    make_mosaic_now();
    update_figures();
    update_labels();
}

QString AberrationInspectorWindow::result_status() const {
    const StarFieldEvaluation& evaluation = result()->report.evaluation;
    return tr("%1 stars found, %2 used; the fit takes %3.")
        .arg(number_locale().toString(static_cast<qulonglong>(result()->report.summary.found)),
             number_locale().toString(static_cast<qulonglong>(result()->report.summary.used)),
             number_locale().toString(static_cast<qulonglong>(evaluation.stars)));
}

QString AberrationInspectorWindow::figure_text(AberrationFigure figure) const {
    return figures_[static_cast<std::size_t>(figure)]->text();
}

QString AberrationInspectorWindow::verdict_text() const { return verdict_->toPlainText(); }

void AberrationInspectorWindow::update_figures() {
    const Result* shown = result();
    const QColor colour = stale() ? muted_text_colour() : palette().color(QPalette::WindowText);
    std::array<QString, aberration_figure_count> texts;
    texts.fill(QStringLiteral("–"));
    if (shown != nullptr && shown->report.evaluation.judged) {
        const StarFieldEvaluation& e = shown->report.evaluation;
        const auto& c = e.corner_fwhm;
        texts[0] = px(e.centre_fwhm);
        texts[1] = tr("%1, %2 / %3, %4 px")
                       .arg(star_number_text(c[0], 2), star_number_text(c[1], 2),
                            star_number_text(c[2], 2), star_number_text(c[3], 2));
        texts[2] = tr("%1 ± %2 px (%3 %) towards %4")
                       .arg(star_number_text(e.tilt, 2), star_number_text(e.tilt_error, 2),
                            percent(e.tilt / e.median_fwhm), degrees_text(e.tilt_direction));
        texts[3] =
            tr("%1 ± %2 px (%3 %)")
                .arg(star_number_text(e.curvature, 2), star_number_text(e.curvature_error, 2),
                     percent(e.curvature / e.median_fwhm));
        texts[4] =
            tr("%1 ± %2 px along %3")
                .arg(star_number_text(e.two_sides, 2), star_number_text(e.two_sides_error, 2),
                     degrees_text(e.two_sides_direction));
        texts[5] = tr("%1 along %2")
                       .arg(star_number_text(eccentricity_of_ellipticity(e.shared_elongation), 2),
                            degrees_text(e.shared_direction));
        const double radial = eccentricity_of_ellipticity(std::abs(e.radial_elongation));
        texts[6] = e.radial_elongation >= 0.0
                       ? tr("%1 along the radius").arg(star_number_text(radial, 2))
                       : tr("%1 across the radius").arg(star_number_text(radial, 2));
    }
    for (std::size_t i = 0; i < aberration_figure_count; ++i) {
        figures_[i]->setText(texts[i]);
        QPalette colours = figures_[i]->palette();
        colours.setColor(QPalette::WindowText, colour);
        figures_[i]->setPalette(colours);
    }
    const QString said = verdict();
    if (verdict_->toPlainText() != said) {
        verdict_->setPlainText(said);
    }
    QPalette colours = verdict_->palette();
    colours.setColor(QPalette::Text, colour);
    verdict_->setPalette(colours);
}

QString AberrationInspectorWindow::verdict() const {
    const Result* shown = result();
    if (shown == nullptr) {
        return QString();
    }
    const StarFieldEvaluation& e = shown->report.evaluation;
    if (!e.judged) {
        return tr("The field cannot be judged: %1").arg(QString::fromStdString(e.problem));
    }
    const auto& c = e.corner_fwhm;
    if (e.findings.empty()) {
        const double low = std::min({c[0], c[1], c[2], c[3]});
        const double high = std::max({c[0], c[1], c[2], c[3]});
        return tr("Nothing notable: FWHM differs by less than %1 % across the field (centre %2, "
                  "corners %3 to %4 px), and the stars show no shared or radial elongation.")
            .arg(percent(field_slight_share), star_number_text(e.centre_fwhm, 2),
                 star_number_text(low, 2), star_number_text(high, 2));
    }
    QStringList said;
    for (const FieldFinding& finding : e.findings) {
        const QString strength =
            finding.strength == FindingStrength::strong ? tr("Clearly") : tr("Slightly");
        switch (finding.kind) {
        case FieldFindingKind::tilt:
            said << tr("%1 a tilt: the stars grow towards %2, by %3 px (%4 % of the median "
                       "FWHM) from the best to the worst corner; fitted FWHM top left %5, top "
                       "right %6, bottom left %7, bottom right %8 px. A sensor tilted against "
                       "the focal plane, or a focuser or adapter that sags, makes one side "
                       "worse.")
                        .arg(strength, side_words(finding.direction),
                             star_number_text(finding.size, 2), percent(finding.share),
                             star_number_text(c[0], 2), star_number_text(c[1], 2),
                             star_number_text(c[2], 2), star_number_text(c[3], 2));
            break;
        case FieldFindingKind::curvature:
            said << (finding.size > 0.0
                         ? tr("%1 field curvature: the corners are %2 px (%3 %) wider than the "
                              "centre (%4 px). The field is not flat at the sensor: it needs a "
                              "flattener, or the flattener's spacing differs from the one it "
                              "needs.")
                               .arg(strength, star_number_text(finding.size, 2),
                                    percent(finding.share), star_number_text(e.centre_fwhm, 2))
                         : tr("%1 a centre wider than the corners, by %2 px (%3 %): the focus "
                              "lies nearer the corners than the centre, or the field curves the "
                              "other way.")
                               .arg(strength, star_number_text(-finding.size, 2),
                                    percent(-finding.share)));
            break;
        case FieldFindingKind::two_sides:
            said << tr("%1 two opposite sides worse: the stars along the axis %2 are %3 px "
                       "(%4 %) wider than across it. A tilt with the best focus in the middle of "
                       "the field, astigmatism, or optics held under strain.")
                        .arg(strength, axis_words(finding.direction),
                             star_number_text(finding.size, 2), percent(finding.share));
            break;
        case FieldFindingKind::shared_elongation:
            said << tr("%1 elongated stars all the same way, from %2 (eccentricity %3): "
                       "tracking, guiding, wind or flexure rather than the optics.")
                        .arg(strength, axis_words(finding.direction),
                             star_number_text(finding.size, 2));
            break;
        case FieldFindingKind::radial_elongation:
            said << tr("%1 stars elongated towards the centre at the edges (eccentricity %2 at "
                       "the corners): the spacing of a flattener or corrector differs from the "
                       "one it needs, or the optics show off-axis aberrations.")
                        .arg(strength, star_number_text(finding.size, 2));
            break;
        case FieldFindingKind::tangential_elongation:
            said << tr("%1 stars elongated across the radius at the edges (eccentricity %2 at "
                       "the corners): the spacing of a flattener or corrector differs from the "
                       "one it needs, or the optics show off-axis astigmatism.")
                        .arg(strength, star_number_text(finding.size, 2));
            break;
        }
    }
    return said.join(QStringLiteral("\n\n"));
}

} // namespace starbench::app
