// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/flux_scale.h>

#include "narrowband_studio.h"

#include "background.h"
#include "channel_dialog.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "image_window.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/colour_filter_array.h>
#include <starbench/display.h>
#include <starbench/publication.h>
#include <starbench/result_metadata.h>
#include <starbench/statistics.h>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

namespace starbench::app {

namespace {

using namespace Qt::StringLiterals;
using Colours = NarrowbandStudio::Colours;
constexpr std::array filters{ChannelFilter::h_alpha, ChannelFilter::o_iii, ChannelFilter::s_ii};
constexpr std::size_t stars = filters.size();
constexpr std::size_t preview_size = 320;
constexpr qsizetype max_bytes = 16384;
constexpr std::array keys{"ha"_L1, "oiii"_L1, "sii"_L1};

QString line_name(std::size_t index) {
    switch (index) {
    case 0:
        return NarrowbandStudio::tr("H-alpha");
    case 1:
        return NarrowbandStudio::tr("O III");
    case 2:
        return NarrowbandStudio::tr("S II");
    default:
        return NarrowbandStudio::tr("RGB stars");
    }
}

Colours preset(std::string_view id) {
    const auto values = preset_channel_colours(*find_channel_preset(id), filters);
    return {values[0], values[1], values[2]};
}

// A common gain for each line's three weights preserves the chosen hue. Match the 99th
// percentiles to the faintest contributing line, so no weight needs amplification. Ignore
// missing samples and leave lines without a positive reference level alone.
double reference_level(const Image& sample) {
    std::vector<float> values;
    for (float value : sample.plane(0)) {
        if (std::isfinite(value))
            values.push_back(value);
    }
    if (values.empty())
        return 0.0;
    const auto at = values.begin() + static_cast<std::ptrdiff_t>(values.size() * 99 / 100);
    std::nth_element(values.begin(), at, values.end());
    return *at;
}

struct Reduction {
    std::weak_ptr<const Image> source;
    std::shared_ptr<const Image> picked;
    std::shared_ptr<const Image> mean;
    double level = 0.0;
};

using Reductions = std::array<Reduction, 4>;

struct Pictures {
    Reductions reduced;
    std::array<QImage, 5> images;
};

class Picture final : public QAbstractButton {
  public:
    explicit Picture(QWidget* parent, const QString& caption = {}) : QAbstractButton(parent) {
        setText(caption);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        if (caption.isEmpty()) {
            setFocusPolicy(Qt::NoFocus);
            setAttribute(Qt::WA_TransparentForMouseEvents);
        } else {
            setCursor(Qt::PointingHandCursor);
            setFocusPolicy(Qt::StrongFocus);
        }
    }

    QSize sizeHint() const override {
        return text().isEmpty() ? QSize(360, 260) : QSize(92, 96 + fontMetrics().height());
    }

    QSize minimumSizeHint() const override {
        return text().isEmpty() ? QSize(160, 96)
                                : QSize(fontMetrics().horizontalAdvance(text()) + spacing::related,
                                        54 + fontMetrics().height());
    }

    QImage image() const { return image_; }

    void show_image(const QImage& image) {
        image_ = image;
        update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), workspace_colour());
        QRect area = rect();
        if (!text().isEmpty()) {
            area.setBottom(area.bottom() - fontMetrics().height() - spacing::related);
            painter.setPen(workspace_text_colour());
            painter.drawText(rect().adjusted(0, area.height(), 0, 0), Qt::AlignCenter, text());
        }
        if (!image_.isNull()) {
            QRect target(QPoint(), image_.size().scaled(area.size(), Qt::KeepAspectRatio));
            target.moveCenter(area.center());
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(target, image_);
        }
        if (!text().isEmpty() && (hasFocus() || underMouse() || isChecked())) {
            painter.setPen(
                QPen(hasFocus() ? workspace_focus_colour() : workspace_accent_colour(), 2));
            painter.drawRect(rect().adjusted(1, 1, -1, -1));
        }
    }

  private:
    QImage image_;
};

} // namespace

// The angle selects hue, the distance from white at the centre selects saturation. The
// matching number fields also make every setting accessible without a pointing device.
class NarrowbandWheel final : public QWidget {
  public:
    NarrowbandWheel(DecimalSpinBox& hue, DecimalSpinBox& saturation, QWidget* parent)
        : QWidget(parent), hue_(hue), saturation_(saturation) {
        setFixedSize(92, 92);
        setCursor(Qt::CrossCursor);
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF centre = QRectF(rect()).center();
        QConicalGradient ring(centre, 0.0);
        for (int i = 0; i <= 6; ++i)
            ring.setColorAt(i / 6.0, hue_swatch_colour(i * 60.0, 1.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(ring);
        painter.drawEllipse(centre, radius, radius);
        QRadialGradient fade(centre, radius);
        QColor white = hue_swatch_colour(0.0, 0.0);
        fade.setColorAt(0.0, white);
        white.setAlpha(0);
        fade.setColorAt(1.0, white);
        painter.setBrush(fade);
        painter.drawEllipse(centre, radius, radius);
        const double angle = hue_.value() * std::numbers::pi / 180.0;
        const QPointF marker =
            centre + QPointF(std::cos(angle), -std::sin(angle)) * (radius * saturation_.value());
        painter.setBrush(hue_swatch_colour(hue_.value(), saturation_.value()));
        painter.setPen(QPen(level_swatch_colour(0.0), 3));
        painter.drawEllipse(marker, 5.0, 5.0);
        painter.setPen(QPen(level_swatch_colour(1.0), 1));
        painter.drawEllipse(marker, 5.0, 5.0);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton)
            pick(event->position());
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->buttons().testFlag(Qt::LeftButton))
            pick(event->position());
    }

  private:
    void pick(QPointF position) {
        const QLineF line(QRectF(rect()).center(), position);
        if (!line.isNull())
            hue_.setValue(line.angle());
        saturation_.setValue(std::min(1.0, line.length() / radius));
    }

    static constexpr double radius = 39.0;
    DecimalSpinBox& hue_;
    DecimalSpinBox& saturation_;
};

struct NarrowbandStudio::Inputs {
    std::array<std::shared_ptr<const Image>, 4> images;
    std::array<std::shared_ptr<const ImageMetadata>, 4> headers;
    std::array<std::optional<double>, 4> scales;
    std::array<bool, 4> mosaic{};
    std::array<QString, 4> names;
    bool normalise = false;
    bool stretch = false;
    BlendMode blend = BlendMode::add;

    QString problem(const Colours& choice) const {
        const Image* first = nullptr;
        std::array<bool, 3> used{};
        for (std::size_t i = 0; i < choice.size(); ++i) {
            if (choice[i].strength == 0.0)
                continue;
            if (!images[i])
                return NarrowbandStudio::tr("Choose a registered monochrome image for %1.")
                    .arg(line_name(i));
            if (!first)
                first = images[i].get();
            const auto weights = channel_colour_weights(choice[i]);
            for (std::size_t c = 0; c < weights.size(); ++c)
                used[c] = used[c] || weights[c] != 0.0;
        }
        if (!first || std::ranges::find(used, false) != used.end())
            return NarrowbandStudio::tr("Give red, green and blue at least one contribution each.");
        std::optional<double> scale;
        for (std::size_t i = 0; i < images.size(); ++i) {
            if (i < stars && choice[i].strength == 0.0)
                continue;
            if (mosaic[i])
                return NarrowbandStudio::tr("Debayer colour images before combining channels.");
            if (scales[i]) {
                if (scale && pixel_scales_differ(*scale, *scales[i]))
                    return NarrowbandStudio::tr(
                        "Register all images to the same pixel scale first.");
                scale = scales[i];
            }
            if (images[i] &&
                (images[i]->width() != first->width() || images[i]->height() != first->height()))
                return NarrowbandStudio::tr(
                    "Register all contributing images to the same size first.");
        }
        return {};
    }

    // The picked pixels are identical on Apply and in the picture, irrespective of window size.
    ChannelCombination combination(Colours choice, const Reductions& reduced) const {
        ChannelCombination result;
        std::vector<ChannelColour> used;
        std::array<double, 3> levels{};
        double target = 0.0;
        for (std::size_t i = 0; i < choice.size(); ++i) {
            if (choice[i].strength == 0.0)
                continue;
            if (normalise) {
                levels[i] = reduced[i].source.lock() == images[i]
                                ? reduced[i].level
                                : reference_level(reduced_image(*images[i], preview_size));
                if (levels[i] > 0.0 && (target == 0.0 || levels[i] < target))
                    target = levels[i];
            }
        }
        for (std::size_t i = 0; i < choice.size(); ++i) {
            if (choice[i].strength == 0.0)
                continue;
            if (levels[i] > 0.0)
                choice[i].strength *= target / levels[i];
            used.push_back(choice[i]);
            result.images.push_back(images[i]);
            result.names << names[i];
            result.headers.push_back(headers[i]);
            result.filters.push_back(filters[i]);
        }
        result.mix = colour_channel_mix(used);
        return result;
    }

    Document document(const ChannelCombination& mix, const ExecutionContext& context = {}) const {
        std::vector<ChannelSource> sources;
        for (std::size_t i = 0; i < mix.images.size(); ++i) {
            sources.push_back({mix.images[i].get(),
                               mix.names.at(static_cast<qsizetype>(i)).toStdString(),
                               mix.filters[i], mix.headers[i].get()});
        }
        std::vector<MetadataSource> fields;
        bool calibrated = false;
        for (std::size_t i = 0; i < mix.headers.size(); ++i) {
            if (const auto& header = mix.headers[i]) {
                calibrated |= holds_flux_scale(*header);
                fields.push_back({header.get(), sources[i].name, mix.images[i]->width(),
                                  mix.images[i]->height()});
            }
        }
        if (headers[stars]) {
            calibrated |= holds_flux_scale(*headers[stars]);
            fields.push_back({headers[stars].get(), names[stars].toStdString(),
                              images[stars]->width(), images[stars]->height()});
        }
        CarriedSolution solution;
        if (!fields.empty()) {
            solution = carried_solution(fields, fields.front().width, fields.front().height);
            if (!solution.source && !solution.notes.empty())
                throw ProcessError(solution.notes.front());
        }
        Image rgb = combine_channels(sources, mix.mix, context);
        remove_flux_scale(rgb.metadata());
        report_flux_scale_removed(calibrated, rgb.metadata(), "Narrowband Studio", context);
        if (headers[stars] && solution.source == fields.size() - 1) {
            for (const auto& keyword : headers[stars]->keywords)
                if (is_world_coordinate_keyword(keyword.name))
                    rgb.metadata().keywords.push_back(keyword);
        }
        if (!images[stars])
            return Document(std::move(rgb));

        // Share the immutable RGB composite, just as a duplicate document shares its layers.
        DocumentContents contents;
        contents.width = rgb.width();
        contents.height = rgb.height();
        contents.channels = 3;
        contents.metadata = std::exchange(rgb.metadata(), ImageMetadata{});
        contents.layers.resize(2);
        auto& base = contents.layers[0];
        base.id = LayerId{1};
        base.name = NarrowbandStudio::tr("Narrowband").toStdString();
        base.pixels = std::make_shared<const Image>(std::move(rgb));
        auto& layer = contents.layers[1];
        layer.id = LayerId{2};
        layer.name = NarrowbandStudio::tr("Stars from %1").arg(names[stars]).toStdString();
        layer.pixels = images[stars];
        layer.blend_mode = blend;
        contents.active = base.id;
        return Document::assemble(std::move(contents));
    }

    QImage picture(const Colours& choice, const Reductions& reduced) const {
        const auto make = [&](auto member) {
            Inputs small = *this;
            for (std::size_t i = 0; i < images.size(); ++i)
                small.images[i] = reduced[i].*member;
            ChannelCombination mix = combination(choice, reduced);
            mix.images.clear();
            for (std::size_t i = 0; i < choice.size(); ++i)
                if (choice[i].strength > 0.0)
                    mix.images.push_back(small.images[i]);
            return small.document(mix).render();
        };
        std::vector<DisplayTransfer> transfers(3);
        if (stretch)
            transfers = suggest_display_transfers(image_statistics(*make(&Reduction::picked)));
        const auto image = make(&Reduction::mean);
        QImage result(static_cast<int>(image->width()), static_cast<int>(image->height()),
                      QImage::Format_RGB32);
        if (result.isNull())
            throw std::bad_alloc();
        const auto stride = static_cast<std::size_t>(result.bytesPerLine() / 4);
        render_display(
            *image, DisplayView{}, transfers,
            DisplayBuffer{std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(result.bits()),
                                                   stride * image->height()),
                          image->width(), image->height(), stride});
        return result;
    }
};

struct NarrowbandStudio::Preview {
    std::array<Colours, 5> choices{
        {{}, preset("sho"), preset("hso"), preset("hoo"), preset("h_ho_o")}};
    std::array<Picture*, 5> pictures{};
    Reductions cache;
    bool running = false;
    bool pending = false;
    bool comparisons = true;
};

NarrowbandStudio::NarrowbandStudio(QThreadPool& pool, std::function<void(ChannelResult)> finished,
                                   QWidget* parent)
    : QWidget(parent), pool_(pool), finished_(std::move(finished)),
      preview_(std::make_unique<Preview>()) {
    setObjectName(QStringLiteral("narrowband_studio"));
    setWindowTitle(tr("Narrowband Studio"));
    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    auto* columns = new QHBoxLayout;
    columns->setSpacing(spacing::sections);
    layout->addLayout(columns, 1);
    auto* left = new QVBoxLayout;
    left->setSpacing(spacing::related);
    columns->addLayout(left);
    for (std::size_t i = 0; i < images_.size(); ++i) {
        auto* box = new QComboBox(this);
        images_[i] = box;
        box->setObjectName(QStringLiteral("line_image_%1").arg(i));
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(10);
        box->setAccessibleName(line_name(i));
        connect(box, &QComboBox::currentIndexChanged, this, [this] { update_preview(); });
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        auto& row = rows_[i];
        row.hue = new DecimalSpinBox(this);
        row.hue->setRange(0.0, 360.0);
        row.hue->setSuffix(tr("°"));
        row.hue->setDecimals(1);
        row.hue->setWrapping(true);
        row.saturation = new DecimalSpinBox(this);
        row.saturation->setRange(0.0, 1.0);
        row.strength = new DecimalSpinBox(this);
        row.strength->setRange(0.0, channel_colour_strength_maximum);
        row.strength->setToolTip(tr("Set strength to zero to leave this line out."));
        row.wheel = new NarrowbandWheel(*row.hue, *row.saturation, this);
        row.wheel->setToolTip(
            tr("Drag around the wheel for hue and towards the centre for white."));
        row.wheel->setObjectName(QStringLiteral("line_wheel_%1").arg(i));
        auto* grid = new QGridLayout;
        form_layout::set_grid(*grid);
        grid->setVerticalSpacing(spacing::tight);
        grid->addWidget(row.wheel, 0, 0, 3, 1);
        auto* line = new QLabel(line_name(i), this);
        line->setBuddy(images_[i]);
        grid->addWidget(line, 0, 1);
        grid->addWidget(images_[i], 0, 2, 1, 2);
        const auto field = [&](int column, DecimalSpinBox* box, const QString& name,
                               const QString& title) {
            if (column > 1) {
                box->setDecimals(3);
                box->setSingleStep(0.05);
            }
            box->setObjectName(name.arg(i));
            box->setAccessibleName(line_name(i) + " "_L1 + title);
            auto* label = new QLabel(title, this);
            label->setBuddy(box);
            grid->addWidget(label, 1, column);
            grid->addWidget(box, 2, column);
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, i] {
                rows_[i].wheel->update();
                update_preview(false);
            });
        };
        field(1, row.hue, QStringLiteral("line_hue_%1"), tr("Hue"));
        field(2, row.saturation, QStringLiteral("line_saturation_%1"), tr("Saturation"));
        field(3, row.strength, QStringLiteral("line_strength_%1"), tr("Strength"));
        left->addLayout(grid);
    }
    normalise_ = new QCheckBox(tr("Normalise lines automatically"), this);
    normalise_->setObjectName(QStringLiteral("normalise_lines"));
    normalise_->setToolTip(tr("Match the sampled 99th percentiles to the faintest line before "
                              "applying strengths. Non-positive levels are left alone."));
    left->addWidget(normalise_);
    connect(normalise_, &QCheckBox::toggled, this, [this] { update_preview(); });
    auto* stars_row = new QHBoxLayout;
    form_layout::set_row(*stars_row);
    stars_row->addWidget(new QLabel(line_name(stars), this));
    images_[stars]->setToolTip(tr("Use starless lines and a registered RGB stars-only image. "
                                  "The stars stay on a separate layer."));
    stars_row->addWidget(images_[stars], 1);
    blend_ = new QComboBox(this);
    blend_->setObjectName(QStringLiteral("star_blend"));
    blend_->addItem(blend_mode_text(BlendMode::add));
    blend_->addItem(blend_mode_text(BlendMode::screen));
    blend_->setToolTip(tr("Use Add for linear images and Screen for stretched images."));
    connect(blend_, &QComboBox::currentIndexChanged, this, [this] { update_preview(); });
    stars_row->addWidget(blend_);
    left->addLayout(stars_row);
    left->addStretch();

    auto* right = new QVBoxLayout;
    right->setSpacing(spacing::related);
    columns->addLayout(right, 1);
    auto* live = new Picture(this);
    live->setObjectName(QStringLiteral("mix_preview"));
    preview_->pictures[0] = live;
    right->addWidget(live, 3);
    auto* strip = new QHBoxLayout;
    form_layout::set_row(*strip);
    const std::array titles{tr("SHO"), tr("HSO"), tr("HOO"), tr("H[HO]O")};
    for (std::size_t i = 1; i < preview_->pictures.size(); ++i) {
        auto* picture = new Picture(this, titles[i - 1]);
        picture->setCheckable(true);
        picture->setToolTip(tr("Use this palette in the colour wheels."));
        picture->setObjectName(QStringLiteral("preset_%1").arg(i));
        connect(picture, &QAbstractButton::clicked, this,
                [this, i] { set_colours(preview_->choices[i]); });
        strip->addWidget(picture, 1);
        preview_->pictures[i] = picture;
    }
    right->addLayout(strip, 1);
    stretch_ = new QCheckBox(tr("Display stretch in previews"), this);
    stretch_->setChecked(true);
    connect(stretch_, &QCheckBox::toggled, this, [this] { update_preview(); });
    right->addWidget(stretch_);

    message_ = new SteadyText(this);
    message_->setTextFormat(Qt::PlainText);
    message_->set_least_lines(2);
    layout->addWidget(message_);
    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    auto* load = new QPushButton(tr("Load Palette…"), this);
    auto* save = new QPushButton(tr("Save Palette…"), this);
    load->setObjectName(QStringLiteral("load_palette"));
    save->setObjectName(QStringLiteral("save_palette"));
    buttons->addWidget(load);
    buttons->addWidget(save);
    connect(load, &QPushButton::clicked, this, [this] { transfer_palette(false); });
    connect(save, &QPushButton::clicked, this, [this] { transfer_palette(true); });
    buttons->addStretch();
    apply_ = new QPushButton(tr("Create Image"), this);
    set_button_look(*apply_, ButtonLook::primary);
    buttons->addWidget(apply_);
    connect(apply_, &QPushButton::clicked, this, &NarrowbandStudio::apply);
    layout->addLayout(buttons);
    set_colours(preview_->choices[1]);
    set_open_images({});
}

NarrowbandStudio::~NarrowbandStudio() = default;

ImageWindow* NarrowbandStudio::selected(std::size_t index) const {
    const auto offset = images_[index]->currentData().toUInt();
    if (offset == 0 || offset > windows_.size())
        return nullptr;
    return windows_[offset - 1].data();
}

void NarrowbandStudio::set_open_images(const std::vector<ImageWindow*>& windows) {
    for (std::size_t i = 0; i < images_.size(); ++i) {
        auto* previous = selected(i);
        auto* box = images_[i];
        const QSignalBlocker blocker(box);
        box->clear();
        box->addItem(i == stars ? tr("None") : tr("Choose image"));
        for (std::size_t n = 0; n < windows.size(); ++n) {
            auto* window = windows[n];
            const auto& session = window->session();
            if (!session.image() || session.image()->channels() != (i == stars ? 3U : 1U))
                continue;
            box->addItem(session.name(), static_cast<unsigned>(n + 1));
            const auto filter = header_channel_filter(session.document().metadata());
            if (previous == window ||
                (!previous && i != stars && box->currentIndex() == 0 &&
                 std::ranges::find(windows_, QPointer<ImageWindow>(window)) == windows_.end() &&
                 (filter ? filter : filter_in_name(session.name())) == filters[i]))
                box->setCurrentIndex(box->count() - 1);
        }
    }
    windows_.assign(windows.begin(), windows.end());
    for (auto* window : windows) {
        connect(&window->session(), &ImageSession::name_changed, this,
                &NarrowbandStudio::refresh_images, Qt::UniqueConnection);
        connect(&window->session(), &ImageSession::history_changed, this,
                &NarrowbandStudio::refresh_images, Qt::UniqueConnection);
        // A QWidget can still be visible through QPointer while destroyed is emitted.
        // Rebuild only once every guard of the departing window has cleared.
        connect(window, &QObject::destroyed, this, &NarrowbandStudio::refresh_images,
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
    }
    update_preview();
}

void NarrowbandStudio::refresh_images() {
    std::vector<ImageWindow*> open;
    for (const auto& window : windows_)
        if (window)
            open.push_back(window.data());
    set_open_images(open);
}

NarrowbandStudio::Inputs NarrowbandStudio::inputs(bool with_headers) const {
    Inputs result;
    result.normalise = normalise_->isChecked();
    result.stretch = stretch_->isChecked();
    result.blend = blend_->currentIndex() == 0 ? BlendMode::add : BlendMode::screen;
    for (std::size_t i = 0; i < images_.size(); ++i) {
        if (auto* window = selected(i)) {
            const auto& session = window->session();
            result.images[i] = session.image();
            result.names[i] = session.name();
            const auto& doc = session.document();
            result.scales[i] = image_pixel_scale(doc.metadata());
            const auto cfa = read_cfa_pattern(doc.metadata(), doc.channels(), doc.height());
            result.mosaic[i] = cfa.pattern.has_value() || cfa.unrecognised;
            if (with_headers)
                result.headers[i] =
                    std::make_shared<const ImageMetadata>(session.document().metadata());
        }
    }
    return result;
}

NarrowbandStudio::Colours NarrowbandStudio::colours() const {
    Colours result;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        result[i] = {row.hue->value(), row.strength->value(), row.saturation->value()};
    }
    return result;
}

void NarrowbandStudio::set_colours(const Colours& choice) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        const QSignalBlocker hue(row.hue), strength(row.strength), saturation(row.saturation);
        row.hue->setValue(choice[i].hue);
        row.strength->setValue(choice[i].strength);
        row.saturation->setValue(choice[i].saturation);
        row.wheel->update();
    }
    update_preview(false);
}

QByteArray NarrowbandStudio::palette_json() const {
    QJsonObject result{{"version"_L1, 1}, {"normalise"_L1, normalise_->isChecked()}};
    const auto selected_colours = colours();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto& colour = selected_colours[i];
        result.insert(keys[i], QJsonObject{{"hue"_L1, colour.hue},
                                           {"strength"_L1, colour.strength},
                                           {"saturation"_L1, colour.saturation}});
    }
    return QJsonDocument(result).toJson();
}

bool NarrowbandStudio::load_palette(const QByteArray& json) {
    if (json.size() > max_bytes)
        return false;
    const auto object = QJsonDocument::fromJson(json).object();
    const auto normalise = object.value("normalise"_L1);
    if (object.value("version"_L1).toInt() != 1 || !normalise.isBool())
        return false;
    Colours choice;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto entry = object.value(keys[i]).toObject();
        auto& colour = choice[i];
        colour = {entry.value("hue"_L1).toDouble(-1.0), entry.value("strength"_L1).toDouble(-1.0),
                  entry.value("saturation"_L1).toDouble(-1.0)};
        if (colour.hue < 0.0 || colour.hue > 360.0 ||
            colour.strength > channel_colour_strength_maximum ||
            !channel_colour_problem(colour, {}).empty())
            return false;
    }
    normalise_->setChecked(normalise.toBool());
    set_colours(choice);
    return true;
}

void NarrowbandStudio::transfer_palette(bool save) {
    const auto filter = tr("Narrowband palettes (*.sbpalette)");
    if (!save) {
        const auto path = file_dialogs::open_file(this, tr("Load Palette"), {}, filter);
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || !load_palette(file.read(max_bytes + 1)))
            message_->setText(tr("This narrowband palette could not be read."));
        return;
    }
    const auto title = tr("Save Palette");
    auto path = file_dialogs::save_file(this, title, {}, filter, nullptr, false);
    if (path.isEmpty())
        return;
    if (!path.endsWith(".sbpalette"_L1, Qt::CaseInsensitive))
        path += ".sbpalette"_L1;
    const auto replace = file_dialogs::confirm_save(this, title, path);
    if (!replace)
        return;
    const auto json = palette_json();
    if (!*replace) {
        try {
            write_new_file(to_path(path), json.toStdString());
        } catch (const std::exception& error) {
            message_->setText(to_qstring(error.what()));
        }
        return;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
        message_->setText(file.errorString());
}

void NarrowbandStudio::update_preview(bool comparisons) {
    const auto source = inputs();
    auto& p = *preview_;
    p.choices[0] = colours();
    blend_->setEnabled(selected(stars) != nullptr);
    const QString problem = source.problem(p.choices[0]);
    message_->setText(applying_ ? tr("Combining lines…") : problem);
    apply_->setEnabled(!applying_ && problem.isEmpty());
    p.comparisons |= comparisons;
    p.pending = false;
    for (std::size_t i = 0; i < p.choices.size(); ++i) {
        auto* picture = p.pictures[i];
        if (i > 0) {
            picture->setChecked(p.choices[i] == p.choices[0]);
            if (!p.comparisons)
                continue;
        }
        const auto issue = source.problem(p.choices[i]);
        if (i > 0)
            picture->setToolTip(issue.isEmpty() ? tr("Use this palette in the colour wheels.")
                                                : issue);
        if (comparisons || !issue.isEmpty())
            picture->show_image({});
        if (issue.isEmpty())
            p.pending = true;
    }
    if (p.pending && !p.running)
        render_preview();
}

void NarrowbandStudio::render_preview() {
    // At most one job and one pending edit. Keep the reduced pixels even when an edit made
    // the colours obsolete. Moving a marker only recomputes the large picture.
    auto& p = *preview_;
    p.running = true;
    p.pending = false;
    const bool all = std::exchange(p.comparisons, false);
    run_in_background<Pictures>(
        pool_, this,
        [source = inputs(), choices = p.choices, all, cache = p.cache](const auto&) {
            Pictures result;
            for (std::size_t i = 0; i < source.images.size(); ++i) {
                const auto& image = source.images[i];
                auto& item = result.reduced[i];
                if (!image)
                    continue;
                if (cache[i].source.lock() == image) {
                    item = cache[i];
                    continue;
                }
                item.source = image;
                item.picked = std::make_shared<Image>(reduced_image(*image, preview_size));
                item.mean = std::make_shared<Image>(block_mean_image(*image, preview_size));
                if (i != stars)
                    item.level = reference_level(*item.picked);
            }
            for (std::size_t i = 0; i < (all ? choices.size() : 1U); ++i) {
                if (source.problem(choices[i]).isEmpty())
                    result.images[i] = source.picture(choices[i], result.reduced);
            }
            return result;
        },
        [this, all](Outcome<Pictures> outcome) {
            auto& current = *preview_;
            current.running = false;
            if (const auto* result = std::get_if<Pictures>(&outcome)) {
                current.cache = result->reduced;
                if (!current.comparisons) {
                    for (std::size_t i = 0; i < (all ? result->images.size() : 1U); ++i) {
                        if (i != 0 || (!current.pending && inputs().problem(colours()).isEmpty()))
                            current.pictures[i]->show_image(result->images[i]);
                    }
                }
            } else {
                message_->setText(failure_message(std::get<Failure>(outcome)));
            }
            if (current.pending)
                render_preview();
        });
}

QImage NarrowbandStudio::preview_image(std::size_t index) const {
    return preview_->pictures.at(index)->image();
}

bool NarrowbandStudio::apply() {
    const Inputs source = inputs(true);
    const auto choice = colours();
    if (applying_ || !source.problem(choice).isEmpty())
        return false;
    applying_ = true;
    apply_->setEnabled(false);
    message_->setText(tr("Combining lines…"));
    using Result = std::pair<ChannelResult, ChannelCombination>;
    run_in_background<Result>(
        pool_, this,
        [source, choice, cache = preview_->cache](const auto& progress) {
            Result result;
            auto& [made, combination] = result;
            combination = source.combination(choice, cache);
            ExecutionContext context;
            context.progress = progress;
            context.messages = [&made](std::string_view note) { made.notes << to_qstring(note); };
            auto document = std::make_shared<Document>(source.document(combination, context));
            made.document = std::make_shared<RenderedDocument>(
                RenderedDocument{document, render_document(*document, {})});
            return result;
        },
        [this, source](Outcome<Result> outcome) {
            applying_ = false;
            apply_->setEnabled(inputs().problem(colours()).isEmpty());
            if (const auto* error = std::get_if<Failure>(&outcome)) {
                message_->setText(failure_message(*error));
                return;
            }
            auto& [made, combination] = std::get<Result>(outcome);
            const auto describe = [&source](const QString& text) {
                return source.images[stars]
                           ? tr("%1 with stars from %2").arg(text, source.names[stars])
                           : text;
            };
            const auto texts = channel_combination_texts(combination);
            made.name = texts.name;
            made.origin = ImageOrigin::from(
                [&] { return describe(channel_combination_texts(combination).origin); });
            made.report = describe(texts.report);
            message_->setText(inputs().problem(colours()));
            finished_(std::move(made));
        });
    return true;
}

} // namespace starbench::app
