// SPDX-License-Identifier: GPL-3.0-or-later

#include "channel_dialog.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "help_tip.h"
#include "image_session.h"
#include "image_window.h"
#include "numbers.h"
#include "small_widgets.h"
#include "style.h"

#include <starbench/display.h>
#include <starbench/image_io.h>
#include <starbench/statistics.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSlider>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <span>
#include <utility>

namespace starbench::app {

namespace {

/// The longer side of the reduced sources of the picture, and of the picture.
constexpr std::size_t picture_size = 240;

/// The entry of the image lists that opens the file dialog.
const QString file_entry = QStringLiteral("<file>");

/// The property that holds the explanation of a control.
constexpr const char* help_property = "channel_help";

QString filter_label(ChannelFilter filter) {
    switch (filter) {
    case ChannelFilter::red:
        return ChannelCombineWindow::tr("Red");
    case ChannelFilter::green:
        return ChannelCombineWindow::tr("Green");
    case ChannelFilter::blue:
        return ChannelCombineWindow::tr("Blue");
    case ChannelFilter::luminance:
        return ChannelCombineWindow::tr("Luminance");
    case ChannelFilter::h_alpha:
        return ChannelCombineWindow::tr("H-alpha");
    case ChannelFilter::o_iii:
        return ChannelCombineWindow::tr("O III");
    case ChannelFilter::s_ii:
        return ChannelCombineWindow::tr("S II");
    case ChannelFilter::other:
        break;
    }
    return ChannelCombineWindow::tr("Other");
}

QString channel_label(std::size_t channel) {
    switch (channel) {
    case 0:
        return ChannelCombineWindow::tr("Red");
    case 1:
        return ChannelCombineWindow::tr("Green");
    default:
        return ChannelCombineWindow::tr("Blue");
    }
}

/// What a component is and how its values map to 0 to 1, as starbench/channels.h states it.
QString component_help(ColourSpace space, std::size_t component) {
    const QString hue = ChannelCombineWindow::tr(
        "The image for the hue, as a fraction of the full turn: 0 red, 1/3 green, 2/3 blue; "
        "values beyond 0 to 1 go round.");
    switch (space) {
    case ColourSpace::rgb:
        break;
    case ColourSpace::hsv:
        return component == 0 ? hue
               : component == 1
                   ? ChannelCombineWindow::tr("The image for the saturation of HSV, (V - min) / V: "
                                              "0 for a grey, 1 for a pure colour.")
                   : ChannelCombineWindow::tr("The image for the value of HSV: the largest of "
                                              "red, green and blue.");
    case ColourSpace::hsi:
        return component == 0 ? hue
               : component == 1
                   ? ChannelCombineWindow::tr("The image for the saturation of HSI, 1 - min / I: "
                                              "0 for a grey, 1 for a pure colour.")
                   : ChannelCombineWindow::tr("The image for the intensity of HSI: the mean of "
                                              "red, green and blue.");
    case ColourSpace::xyz:
        return component == 0
                   ? ChannelCombineWindow::tr("The image for CIE X relative to the white, X / Xn: "
                                              "1 for white.")
               : component == 1
                   ? ChannelCombineWindow::tr("The image for CIE Y relative to the white, the "
                                              "linear luminance: 1 for white.")
                   : ChannelCombineWindow::tr("The image for CIE Z relative to the white, Z / Zn: "
                                              "1 for white.");
    case ColourSpace::lab:
    case ColourSpace::lch:
        if (component == 0) {
            return ChannelCombineWindow::tr(
                "The image for the CIE lightness, L* / 100: 0 for black, 1 for white.");
        }
        if (space == ColourSpace::lab) {
            return component == 1 ? ChannelCombineWindow::tr(
                                        "The image for a*, as 0.5 + a* / 256: 0.5 for a grey, "
                                        "above it towards red, below it towards green.")
                                  : ChannelCombineWindow::tr(
                                        "The image for b*, as 0.5 + b* / 256: 0.5 for a grey, "
                                        "above it towards yellow, below it towards blue.");
        }
        return component == 1
                   ? ChannelCombineWindow::tr("The image for the chroma, C* / 200: 0 for a grey.")
                   : ChannelCombineWindow::tr(
                         "The image for the hue angle as a fraction of the full turn: "
                         "0 towards red (+a*), 1/4 towards yellow (+b*); values "
                         "beyond 0 to 1 go round.");
    }
    return {};
}

QString weight_help() {
    return ChannelCombineWindow::tr(
        "A row of the mix: how much each source contributes to this channel. The weights are "
        "used as they stand; 0 leaves a source out. In RGB only: in another colour space each "
        "component takes its image with the weight 1.");
}

QString image_help() {
    return ChannelCombineWindow::tr(
        "The image for this row: an open one-channel image, or a file.");
}

QString hue_help() {
    return ChannelCombineWindow::tr(
        "The colour of this source on the colour wheel, in degrees: 0 red, 60 yellow, 120 green, "
        "180 cyan, 240 blue, 300 magenta; O III is often given 180 to 210. Its weights in red, "
        "green and blue follow from the hue and the strength. In RGB only.");
}

QString strength_help() {
    return ChannelCombineWindow::tr(
        "How strongly this source goes into its colour: its weight in the strongest channel of the "
        "colour (red 1, 0, 0; cyan 0, 1, 1; the hue 30, orange, 1, 0.5, 0). 0 leaves it out.");
}

QString swatch_help() {
    return ChannelCombineWindow::tr(
        "The colour of this source. Empty where its weights are no colour (a negative weight): "
        "edit them under Weights, or give the row a hue or strength again.");
}

QString filter_help() {
    return ChannelCombineWindow::tr(
        "The filter of this row, by which a preset finds it. In RGB only.");
}

QString remove_help() {
    return ChannelCombineWindow::tr("Removes this row and its column in the mix. In RGB only: in "
                                    "another colour space there is one row per component.");
}

/// The label of a preset for the user, by its identifier.
QString preset_label(const ChannelPreset& preset) {
    const QString id = QString::fromUtf8(preset.identifier.data(),
                                         static_cast<qsizetype>(preset.identifier.size()));
    if (id == QStringLiteral("rgb")) {
        return ChannelCombineWindow::tr("Red, green, blue");
    }
    if (id == QStringLiteral("sho")) {
        return ChannelCombineWindow::tr("S II, H-alpha, O III to red, green, blue");
    }
    if (id == QStringLiteral("hso")) {
        return ChannelCombineWindow::tr("H-alpha, S II, O III to red, green, blue");
    }
    if (id == QStringLiteral("hoo")) {
        return ChannelCombineWindow::tr("H-alpha to red, O III to green and blue");
    }
    if (id == QStringLiteral("h_ho_o")) {
        return ChannelCombineWindow::tr("H-alpha to red, half and half to green, O III to blue");
    }
    if (id == QStringLiteral("hs_o_o")) {
        return ChannelCombineWindow::tr("Half H-alpha, half S II to red, O III to green and blue");
    }
    return QString::fromUtf8(preset.label.data(), static_cast<qsizetype>(preset.label.size()));
}

std::string_view text_view(const QByteArray& text) {
    return {text.data(), static_cast<std::size_t>(text.size())};
}

QString window_key(const ImageWindow* window) {
    return QStringLiteral("window:%1").arg(reinterpret_cast<quintptr>(window));
}

QString file_key(const QString& path) { return QStringLiteral("file:") + path; }

/// The rows of a mix as text for the console: "red 0.5 × Ha + 0.5 × SII", "Hue 1 × M42_H".
QString mix_text(const ChannelMix& mix, const QStringList& names, ColourSpace space) {
    QStringList channels;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        QStringList terms;
        for (std::size_t s = 0; s < mix.weights[c].size(); ++s) {
            if (mix.weights[c][s] != 0.0) {
                terms << QStringLiteral("%1 × %2").arg(
                    number_locale().toString(mix.weights[c][s], 'g', 6),
                    names.value(static_cast<qsizetype>(s)));
            }
        }
        channels << QStringLiteral("%1 %2").arg(space == ColourSpace::rgb
                                                    ? channel_label(c).toLower()
                                                    : colour_component_label(space, c),
                                                terms.join(QStringLiteral(" + ")));
    }
    return channels.join(QStringLiteral(", "));
}

/// The names as a list for the user: "a", "a and b", "a, b and c".
QString name_list(const QStringList& names) {
    if (names.size() <= 1) {
        return names.value(0);
    }
    return ChannelCombineWindow::tr("%1 and %2")
        .arg(names.mid(0, names.size() - 1).join(QStringLiteral(", ")), names.back());
}

} // namespace

QString colour_space_label(ColourSpace space) {
    switch (space) {
    case ColourSpace::rgb:
        break;
    case ColourSpace::hsv:
        return ChannelCombineWindow::tr("HSV");
    case ColourSpace::hsi:
        return ChannelCombineWindow::tr("HSI");
    case ColourSpace::xyz:
        return ChannelCombineWindow::tr("CIE XYZ");
    case ColourSpace::lab:
        return ChannelCombineWindow::tr("CIE L*a*b*");
    case ColourSpace::lch:
        return ChannelCombineWindow::tr("CIE L*c*h*");
    }
    return ChannelCombineWindow::tr("RGB");
}

QString colour_component_label(ColourSpace space, std::size_t component) {
    const auto pick = [component](const QString& first, const QString& second,
                                  const QString& third) {
        return component == 0 ? first : component == 1 ? second : third;
    };
    switch (space) {
    case ColourSpace::rgb:
        break;
    case ColourSpace::hsv:
        return pick(ChannelCombineWindow::tr("Hue"), ChannelCombineWindow::tr("Saturation"),
                    ChannelCombineWindow::tr("Value"));
    case ColourSpace::hsi:
        return pick(ChannelCombineWindow::tr("Hue"), ChannelCombineWindow::tr("Saturation"),
                    ChannelCombineWindow::tr("Intensity"));
    case ColourSpace::xyz:
        return pick(ChannelCombineWindow::tr("X"), ChannelCombineWindow::tr("Y"),
                    ChannelCombineWindow::tr("Z"));
    case ColourSpace::lab:
        return pick(ChannelCombineWindow::tr("L*"), ChannelCombineWindow::tr("a*"),
                    ChannelCombineWindow::tr("b*"));
    case ColourSpace::lch:
        return pick(ChannelCombineWindow::tr("L*"), ChannelCombineWindow::tr("c*"),
                    ChannelCombineWindow::tr("h*"));
    }
    return pick(ChannelCombineWindow::tr("Red"), ChannelCombineWindow::tr("Green"),
                ChannelCombineWindow::tr("Blue"));
}

namespace {

/// The words of the name of an image, without the extension of an image file.
QStringList name_words(const QString& name) {
    QStringList words =
        name.split(QRegularExpression(QStringLiteral("[^A-Za-z0-9αΑ]+")), Qt::SkipEmptyParts);
    if (words.size() > 1 && image_file_extensions().contains(words.back().toLower())) {
        words.removeLast();
    }
    return words;
}

} // namespace

std::optional<ChannelFilter> filter_in_name(const QString& name) {
    std::optional<ChannelFilter> found;
    const QStringList words = name_words(name);
    for (qsizetype i = 0; i < words.size(); ++i) {
        const QString& word = words[i];
        // A single letter only as the last word, as in "M42_R" (made by Split Channels).
        if (word.size() < 2 && (i + 1 < words.size() || words.size() < 2)) {
            continue;
        }
        const QByteArray text = word.toUtf8();
        const auto filter = recognise_channel_filter(text_view(text));
        if (filter) {
            if (found && *found != *filter) {
                return std::nullopt;
            }
            found = filter;
        }
    }
    return found;
}

std::optional<std::size_t> component_in_name(const QString& name, ColourSpace space) {
    const QStringList words = name_words(name);
    if (space == ColourSpace::rgb || words.size() < 2) {
        return std::nullopt;
    }
    const auto& components = colour_space_info(space).components;
    for (std::size_t c = 0; c < components.size(); ++c) {
        if (words.back() ==
            QString::fromLatin1(components[c].suffix.data(),
                                static_cast<qsizetype>(components[c].suffix.size()))) {
            return c;
        }
    }
    return std::nullopt;
}

Image reduced_image(const Image& image, std::size_t longest) {
    const std::size_t larger = std::max(image.width(), image.height());
    if (image.empty() || longest == 0 || larger <= longest) {
        return image;
    }
    const std::size_t block = (larger + longest - 1) / longest;
    const std::size_t width = (image.width() + block - 1) / block;
    const std::size_t height = (image.height() + block - 1) / block;
    Image result(width, height, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const std::span<const float> plane = image.plane(c);
        const std::span<float> out = result.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            const std::size_t row = std::min(y * block + block / 2, image.height() - 1);
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t column = std::min(x * block + block / 2, image.width() - 1);
                out[y * width + x] = plane[row * image.width() + column];
            }
        }
    }
    result.metadata() = image.metadata();
    return result;
}

Image block_mean_image(const Image& image, std::size_t longest) {
    const std::size_t larger = std::max(image.width(), image.height());
    if (image.empty() || longest == 0 || larger <= longest) {
        return image;
    }
    const std::size_t block = (larger + longest - 1) / longest;
    const std::size_t width = (image.width() + block - 1) / block;
    const std::size_t height = (image.height() + block - 1) / block;
    Image result(width, height, image.channels());
    std::vector<double> sums(width);
    std::vector<std::size_t> counts(width);
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const std::span<const float> plane = image.plane(c);
        const std::span<float> out = result.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            std::fill(sums.begin(), sums.end(), 0.0);
            std::fill(counts.begin(), counts.end(), std::size_t{0});
            const std::size_t last_row = std::min(image.height(), (y + 1) * block);
            for (std::size_t row = y * block; row < last_row; ++row) {
                const float* samples = plane.data() + row * image.width();
                for (std::size_t x = 0; x < image.width(); ++x) {
                    if (std::isfinite(samples[x])) {
                        sums[x / block] += static_cast<double>(samples[x]);
                        ++counts[x / block];
                    }
                }
            }
            for (std::size_t x = 0; x < width; ++x) {
                out[y * width + x] =
                    counts[x] == 0 ? std::numeric_limits<float>::quiet_NaN()
                                   : static_cast<float>(sums[x] / static_cast<double>(counts[x]));
            }
        }
    }
    result.metadata() = image.metadata();
    return result;
}

ChannelCombineWindow::ChannelCombineWindow(QThreadPool& pool,
                                           std::function<void(ChannelResult)> finished,
                                           QWidget* parent)
    : QWidget(parent), pool_(pool), finished_(std::move(finished)) {
    setObjectName(QStringLiteral("channel_combine_window"));
    setWindowTitle(tr("Combine Channels"));
    build();
    choose_preset(QStringLiteral("rgb"));
}

ChannelCombineWindow::~ChannelCombineWindow() = default;

void ChannelCombineWindow::help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

void ChannelCombineWindow::build() {
    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);

    auto* columns = new QHBoxLayout;
    form_layout::set_row(*columns);
    columns->setSpacing(form_layout::section_spacing);
    auto* left = new QVBoxLayout;
    left->setContentsMargins(0, 0, 0, 0);
    left->setSpacing(form_layout::row_spacing);

    auto* choices = new QGridLayout;
    form_layout::set_grid(*choices);
    auto* space_label_widget = new QLabel(tr("Colour space"), this);
    space_box_ = new QComboBox(this);
    space_box_->setObjectName(QStringLiteral("colour_space"));
    for (const ColourSpaceInfo& info : colour_spaces()) {
        space_box_->addItem(colour_space_label(info.space), static_cast<int>(info.space));
    }
    help(space_box_,
         tr("What the sources are: red, green and blue, or the three components of another colour "
            "space, each from 0 to 1. Presets and weights mix in RGB only; in another space each "
            "component takes one image."));
    space_label_widget->setBuddy(space_box_);
    choices->addWidget(space_label_widget, 0, 0);
    choices->addWidget(space_box_, 0, 1);
    auto* palette_label = new QLabel(tr("Palette"), this);
    palette_ = new QComboBox(this);
    palette_->setObjectName(QStringLiteral("palette"));
    for (const ChannelPreset& preset : channel_presets()) {
        palette_->addItem(preset_label(preset),
                          QString::fromUtf8(preset.identifier.data(),
                                            static_cast<qsizetype>(preset.identifier.size())));
    }
    palette_->addItem(tr("Custom mix"), QString());
    help(palette_, tr("Which filters make red, green and blue. A preset chooses the images by "
                      "the filter in their header or name and fills the mix; editing a weight "
                      "makes the mix custom. In RGB only."));
    palette_label->setBuddy(palette_);
    choices->addWidget(palette_label, 1, 0);
    choices->addWidget(palette_, 1, 1);
    left->addLayout(choices);

    auto* sources_label = new QLabel(tr("Sources"), this);
    QPalette secondary = sources_label->palette();
    secondary.setColor(QPalette::WindowText, secondary_text_colour());
    sources_label->setPalette(secondary);
    left->addWidget(sources_label);
    source_grid_ = new QGridLayout;
    // Columns: the filter in RGB or the component elsewhere, the image, in RGB the colour
    // (swatch, hue, its slider, strength), Remove.
    form_layout::set_grid(*source_grid_, 1);
    left->addLayout(source_grid_);
    add_button_ = new QPushButton(tr("Add Source"), this);
    add_button_->setObjectName(QStringLiteral("add_source"));
    set_button_look(*add_button_, ButtonLook::quiet);
    help(add_button_, tr("Adds a row for another image, with its own column in the mix. In RGB "
                         "only: in another colour space there is one row per component."));
    auto* add_row = new QHBoxLayout;
    form_layout::set_row(*add_row);
    add_row->addWidget(add_button_);
    add_row->addStretch(1);
    left->addLayout(add_row);

    weights_toggle_ = new QCheckBox(tr("Weights"), this);
    weights_toggle_->setObjectName(QStringLiteral("show_weights"));
    weights_toggle_->setPalette(secondary);
    help(weights_toggle_,
         tr("Shows the mix as numbers: per channel the weight of each source, which the colours "
            "and the preset fill. A weight edited there gives its row the colour of its weights."));
    left->addWidget(weights_toggle_);
    weight_grid_ = new QGridLayout;
    weight_grid_->setContentsMargins(0, 0, 0, 0);
    weight_grid_->setHorizontalSpacing(form_layout::column_spacing);
    weight_grid_->setVerticalSpacing(form_layout::form_row_spacing);
    left->addLayout(weight_grid_);

    auto* lightness_row = new QHBoxLayout;
    form_layout::set_row(*lightness_row);
    lightness_ = new QCheckBox(tr("Lightness from"), this);
    lightness_->setObjectName(QStringLiteral("lightness"));
    help(lightness_,
         tr("Replaces the lightness (CIE L*) of the colour image by that of a one-channel image, "
            "such as a deep luminance stack, keeping the colour (a*, b*). Meant for stretched "
            "images: stretch the channels and the luminance first. Not in CIE XYZ, L*a*b* and "
            "L*c*h*, whose Y or L* is the lightness itself."));
    lightness_image_ = new QComboBox(this);
    lightness_image_->setObjectName(QStringLiteral("lightness_image"));
    help(lightness_image_, tr("The one-channel image whose lightness the colour image takes."));
    auto* strength_label = new QLabel(tr("Strength"), this);
    strength_ = new DecimalSpinBox(this);
    strength_->setObjectName(QStringLiteral("strength"));
    strength_->setRange(lightness_strength_minimum, lightness_strength_maximum);
    strength_->setDecimals(2);
    strength_->setSingleStep(0.05);
    strength_->setValue(lightness_strength_default);
    help(strength_, tr("1 takes the lightness of the image wholly, 0 keeps the colour image's; "
                       "between, the lightness is mixed."));
    strength_label->setBuddy(strength_);
    lightness_row->addWidget(lightness_);
    lightness_row->addWidget(lightness_image_, 1);
    lightness_row->addWidget(strength_label);
    lightness_row->addWidget(strength_);
    left->addLayout(lightness_row);
    left->addStretch(1);
    columns->addLayout(left, 1);

    auto* right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(form_layout::row_spacing);
    picture_ = new QLabel(this);
    picture_->setObjectName(QStringLiteral("preview"));
    picture_->setFixedSize(static_cast<int>(picture_size), static_cast<int>(picture_size));
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setAutoFillBackground(true);
    QPalette picture_palette = picture_->palette();
    picture_palette.setColor(QPalette::Window, workspace_colour());
    picture_palette.setColor(QPalette::WindowText, workspace_text_colour());
    picture_->setPalette(picture_palette);
    picture_->setWordWrap(true);
    help(picture_, tr("The result, computed from reduced images and shown with the display "
                      "stretch its window would suggest. Not applied."));
    auto* caption = new QLabel(tr("Preview, reduced"), this);
    caption->setPalette(secondary);
    right->addWidget(caption);
    right->addWidget(picture_);
    right->addStretch(1);
    columns->addLayout(right);
    outer->addLayout(columns, 1);

    message_ = new SteadyText(this);
    message_->setObjectName(QStringLiteral("message"));
    QPalette problem_palette = message_->palette();
    problem_palette.setColor(QPalette::WindowText, problem_colour());
    message_->setPalette(problem_palette);
    // A fixed place of two lines, so that the window keeps its size.
    message_->set_least_lines(2);
    outer->addWidget(message_);

    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));

    auto* command_row = new QHBoxLayout;
    form_layout::set_row(*command_row);
    command_row->addStretch(1);
    combine_button_ = new QPushButton(tr("Combine"), this);
    combine_button_->setObjectName(QStringLiteral("combine"));
    set_button_look(*combine_button_, ButtonLook::primary);
    help(combine_button_, tr("Makes the colour image and opens it as a new image, not saved."));
    command_row->addWidget(combine_button_);
    outer->addLayout(command_row);

    connect(space_box_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            choose_space(static_cast<ColourSpace>(space_box_->currentData().toInt()));
        }
    });
    connect(palette_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            choose_preset(palette_->currentData().toString());
        }
    });
    connect(add_button_, &QPushButton::clicked, this, [this] { add_source(ChannelFilter::other); });
    connect(weights_toggle_, &QCheckBox::toggled, this, [this] { update_weights_visibility(); });
    connect(lightness_, &QCheckBox::toggled, this, [this] { update_state(); });
    connect(lightness_image_, &QComboBox::currentIndexChanged, this, [this] {
        if (!filling_) {
            image_chosen(lightness_image_);
        }
    });
    connect(strength_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!filling_) {
            update_state();
        }
    });
    connect(combine_button_, &QPushButton::clicked, this, [this] { combine(); });
    fill_image_combo(*lightness_image_, QString());
}

bool ChannelCombineWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Enter && watched->property(help_property).isValid()) {
        explanation_->set_text(watched->property(help_property).toString());
    } else if (event->type() == QEvent::Leave && watched->property(help_property).isValid()) {
        explanation_->set_text(QString());
    }
    return QWidget::eventFilter(watched, event);
}

// --- Candidates --------------------------------------------------------------------------------

void ChannelCombineWindow::set_open_images(const std::vector<ImageWindow*>& windows) {
    std::vector<ChannelCandidate> candidates;
    QStringList added;
    for (ImageWindow* window : windows) {
        const std::shared_ptr<const Image>& image = window->session().image();
        if (!image || image->channels() != 1) {
            continue;
        }
        if (candidate(window_key(window)) == nullptr) {
            added << window_key(window);
        }
        ChannelCandidate candidate;
        candidate.key = window_key(window);
        candidate.name = window->session().name();
        candidate.window = window;
        candidate.image = image;
        candidate.metadata =
            std::make_shared<const ImageMetadata>(window->session().document().metadata());
        candidates.push_back(std::move(candidate));
        connect(&window->session(), &ImageSession::name_changed, this,
                &ChannelCombineWindow::refresh_open_images, Qt::UniqueConnection);
        connect(&window->session(), &ImageSession::history_changed, this,
                &ChannelCombineWindow::refresh_open_images, Qt::UniqueConnection);
    }
    for (const ChannelCandidate& candidate : candidates_) {
        if (candidate.window == nullptr && !candidate.file_path.isEmpty()) {
            candidates.push_back(candidate);
        }
    }
    open_windows_.assign(windows.begin(), windows.end());
    candidates_ = std::move(candidates);
    refill_image_combos();
    // Images opened since, such as the results of Split Channels, go into the rows that wait for
    // them; a choice the user made stays.
    fill_empty_rows(added);
    update_state();
}

void ChannelCombineWindow::refresh_open_images() {
    std::vector<ImageWindow*> windows;
    for (const QPointer<ImageWindow>& window : open_windows_) {
        if (window != nullptr) {
            windows.push_back(window);
        }
    }
    set_open_images(windows);
}

void ChannelCombineWindow::add_files(const QStringList& paths) {
    for (const QString& given : paths) {
        const QString path = QFileInfo(given).absoluteFilePath();
        const QString key = file_key(path);
        if (candidate(key) != nullptr) {
            continue;
        }
        ChannelCandidate candidate;
        candidate.key = key;
        candidate.name = QFileInfo(path).fileName();
        candidate.file_path = path;
        candidates_.push_back(std::move(candidate));
        ++reads_;
        run_in_background<std::shared_ptr<const Image>>(
            pool_, this,
            [path](const std::function<void(double)>& /*progress*/) {
                return std::shared_ptr<const Image>(std::make_shared<Image>(
                    load_image(std::filesystem::path(path.toStdU16String()))));
            },
            [this, key](Outcome<std::shared_ptr<const Image>> outcome) {
                --reads_;
                for (ChannelCandidate& entry : candidates_) {
                    if (entry.key != key) {
                        continue;
                    }
                    if (auto* image = std::get_if<std::shared_ptr<const Image>>(&outcome)) {
                        entry.image = *image;
                    } else {
                        entry.problem = tr("%1 could not be read: %2")
                                            .arg(entry.name, std::get<Failure>(outcome).message);
                    }
                }
                refill_image_combos();
                update_state();
            });
    }
    refill_image_combos();
    update_state();
}

const ChannelCandidate* ChannelCombineWindow::candidate(const QString& key) const {
    const auto found = std::find_if(candidates_.begin(), candidates_.end(),
                                    [&](const ChannelCandidate& c) { return c.key == key; });
    return found == candidates_.end() ? nullptr : &*found;
}

std::optional<ChannelFilter>
ChannelCombineWindow::candidate_filter(const ChannelCandidate& entry) const {
    if (entry.window != nullptr) {
        if (const auto filter =
                header_channel_filter(entry.window->session().document().metadata())) {
            return filter;
        }
    } else if (entry.image) {
        if (const auto filter = header_channel_filter(entry.image->metadata())) {
            return filter;
        }
    }
    return filter_in_name(entry.name);
}

bool ChannelCombineWindow::meant_for(const ChannelCandidate& entry, std::size_t row,
                                     ChannelFilter filter) const {
    if (space_ == ColourSpace::rgb) {
        return filter != ChannelFilter::other && candidate_filter(entry) == filter;
    }
    return component_in_name(entry.name, space_) == row;
}

QString ChannelCombineWindow::suggested_key(std::size_t row, ChannelFilter filter,
                                            const QStringList& taken,
                                            const QStringList* among) const {
    for (const ChannelCandidate& entry : candidates_) {
        if (!taken.contains(entry.key) && (among == nullptr || among->contains(entry.key)) &&
            meant_for(entry, row, filter)) {
            return entry.key;
        }
    }
    return {};
}

void ChannelCombineWindow::fill_empty_rows(const QStringList& keys) {
    if (keys.isEmpty()) {
        return;
    }
    const std::vector<ChannelFilter> row_filters = filters();
    for (std::size_t r = 0; r < rows_.size(); ++r) {
        QComboBox& combo = *rows_[r].image;
        if (!combo.currentData().toString().isEmpty()) {
            continue;
        }
        const QString key = suggested_key(r, row_filters[r], chosen_keys(), &keys);
        if (!key.isEmpty()) {
            const QSignalBlocker blocker(combo);
            combo.setCurrentIndex(combo.findData(key));
        }
    }
}

void ChannelCombineWindow::fill_image_combo(QComboBox& combo, const QString& key) const {
    const QSignalBlocker blocker(combo);
    combo.clear();
    combo.addItem(tr("Choose an image"), QString());
    for (const ChannelCandidate& entry : candidates_) {
        QString text = entry.name;
        if (entry.window == nullptr) {
            text = entry.image               ? tr("%1 (file)").arg(entry.name)
                   : entry.problem.isEmpty() ? tr("%1 (reading)").arg(entry.name)
                                             : tr("%1 (not read)").arg(entry.name);
        }
        combo.addItem(text, entry.key);
    }
    combo.addItem(tr("File..."), file_entry);
    const int index = combo.findData(key);
    combo.setCurrentIndex(index < 0 ? 0 : index);
}

void ChannelCombineWindow::refill_image_combos() {
    for (const Row& row : rows_) {
        fill_image_combo(*row.image, row.image->currentData().toString());
    }
    fill_image_combo(*lightness_image_, lightness_image_->currentData().toString());
}

void ChannelCombineWindow::image_chosen(QComboBox* combo) {
    if (combo->currentData().toString() == file_entry) {
        choose_files(combo);
        return;
    }
    update_state();
}

void ChannelCombineWindow::choose_files(QComboBox* combo) {
    const QStringList files =
        file_dialogs::open_files(this, tr("Choose Images"), QString(), image_files_filter());
    {
        const QSignalBlocker blocker(combo);
        combo->setCurrentIndex(0);
    }
    if (files.isEmpty()) {
        update_state();
        return;
    }
    add_files(files);
    const int index = combo->findData(file_key(QFileInfo(files.front()).absoluteFilePath()));
    if (index >= 0) {
        combo->setCurrentIndex(index);
    }
    update_state();
}

// --- Rows and weights ----------------------------------------------------------------------------

void ChannelCombineWindow::choose_space(ColourSpace space) {
    {
        const QSignalBlocker blocker(space_box_);
        space_box_->setCurrentIndex(space_box_->findData(static_cast<int>(space)));
    }
    if (space == space_) {
        update_state();
        return;
    }
    const ColourSpace old = space_;
    space_ = space;
    if (old == ColourSpace::rgb) {
        rgb_filters_ = filters();
        rgb_keys_ = chosen_keys();
        rgb_mix_ = mix();
    }
    if (space == ColourSpace::rgb) {
        // The RGB rows and mix as they were, with the images chosen meanwhile for the first rows;
        // not those the space found by their names, which are no choice for red, green and blue.
        QStringList keys = rgb_keys_;
        const QStringList current = chosen_keys();
        for (qsizetype i = 0; i < keys.size() && i < current.size(); ++i) {
            const ChannelCandidate* entry = candidate(current[i]);
            if (entry == nullptr ||
                component_in_name(entry->name, old) == static_cast<std::size_t>(i)) {
                continue;
            }
            keys[i] = current[i];
        }
        rebuild_rows(rgb_filters_, keys);
        rebuild_weights(rgb_mix_);
        if (!preset().isEmpty()) {
            choose_preset(preset());
            return;
        }
    } else {
        // One row per component, each its image with the weight 1: the image named for the
        // component, as Split Channels names them, or else the one the row had.
        std::vector<ChannelFilter> list = filters();
        const QStringList before = chosen_keys();
        list.resize(colour_channel_count, ChannelFilter::other);
        QStringList keys;
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            keys << suggested_key(c, list[c], keys);
        }
        for (qsizetype c = 0; c < keys.size(); ++c) {
            if (keys[c].isEmpty() && c < before.size() && !keys.contains(before[c])) {
                keys[c] = before[c];
            }
        }
        rebuild_rows(list, keys);
        rebuild_weights(plain_channel_mix());
    }
    update_state();
}

void ChannelCombineWindow::choose_preset(const QString& identifier) {
    {
        const QSignalBlocker blocker(palette_);
        const int index = palette_->findData(identifier);
        palette_->setCurrentIndex(index < 0 ? palette_->count() - 1 : index);
    }
    if (space_ != ColourSpace::rgb) {
        // Kept for RGB: a preset maps filters to red, green and blue.
        update_state();
        return;
    }
    const QByteArray text = identifier.toUtf8();
    const ChannelPreset* preset =
        identifier.isEmpty() ? nullptr : find_channel_preset(text_view(text));
    if (preset != nullptr) {
        // One row per filter of the preset; an image chosen for a filter before stays.
        const std::vector<ChannelFilter> old_filters = filters();
        const QStringList old_keys = chosen_keys();
        const std::vector<ChannelFilter> wanted = preset->filters();
        QStringList keys;
        for (std::size_t row = 0; row < wanted.size(); ++row) {
            const ChannelFilter filter = wanted[row];
            QString key;
            for (std::size_t i = 0; i < old_filters.size(); ++i) {
                if (old_filters[i] == filter && !old_keys[static_cast<qsizetype>(i)].isEmpty() &&
                    !keys.contains(old_keys[static_cast<qsizetype>(i)])) {
                    key = old_keys[static_cast<qsizetype>(i)];
                    break;
                }
            }
            if (key.isEmpty()) {
                key = suggested_key(row, filter, keys);
            }
            keys << key;
        }
        rebuild_rows(wanted, keys);
        rebuild_weights();
        apply_preset_weights();
    }
    update_state();
}

QString ChannelCombineWindow::preset() const { return palette_->currentData().toString(); }

std::vector<ChannelFilter> ChannelCombineWindow::filters() const {
    std::vector<ChannelFilter> list;
    for (const Row& row : rows_) {
        list.push_back(static_cast<ChannelFilter>(row.filter->currentData().toInt()));
    }
    return list;
}

QStringList ChannelCombineWindow::chosen_keys() const {
    QStringList keys;
    for (const Row& row : rows_) {
        keys << row.image->currentData().toString();
    }
    return keys;
}

void ChannelCombineWindow::rebuild_rows(const std::vector<ChannelFilter>& filters,
                                        const QStringList& keys) {
    for (const Row& row : rows_) {
        delete row.component;
        delete row.filter;
        delete row.image;
        delete row.swatch;
        delete row.hue;
        delete row.hue_slider;
        delete row.strength;
        delete row.remove;
    }
    rows_.clear();
    for (std::size_t i = 0; i < filters.size(); ++i) {
        Row row;
        row.component = new QLabel(this);
        row.component->setObjectName(QStringLiteral("source_component_%1").arg(i));
        help(row.component, QString());
        row.filter = new QComboBox(this);
        row.filter->setObjectName(QStringLiteral("source_filter_%1").arg(i));
        for (const ChannelFilterInfo& info : channel_filters()) {
            if (info.filter != ChannelFilter::luminance) {
                row.filter->addItem(filter_label(info.filter), static_cast<int>(info.filter));
            }
        }
        row.filter->setCurrentIndex(row.filter->findData(static_cast<int>(filters[i])));
        help(row.filter, filter_help());
        row.image = new QComboBox(this);
        row.image->setObjectName(QStringLiteral("source_image_%1").arg(i));
        row.image->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        row.image->setMinimumContentsLength(16);
        fill_image_combo(*row.image, keys.value(static_cast<qsizetype>(i)));
        help(row.image, image_help());
        row.swatch = new QLabel(this);
        row.swatch->setObjectName(QStringLiteral("source_swatch_%1").arg(i));
        row.swatch->setFixedSize(16, 16);
        row.swatch->setAutoFillBackground(true);
        help(row.swatch, swatch_help());
        row.hue = new DecimalSpinBox(this);
        row.hue->setObjectName(QStringLiteral("source_hue_%1").arg(i));
        row.hue->setRange(0.0, 360.0);
        row.hue->setDecimals(0);
        row.hue->setSingleStep(1.0);
        row.hue->setWrapping(true);
        row.hue->setSuffix(tr("°"));
        help(row.hue, hue_help());
        row.hue_slider = new QSlider(Qt::Horizontal, this);
        row.hue_slider->setObjectName(QStringLiteral("source_hue_slider_%1").arg(i));
        row.hue_slider->setRange(0, 360);
        row.hue_slider->setPageStep(30);
        row.hue_slider->setMinimumWidth(90);
        help(row.hue_slider, hue_help());
        row.strength = new DecimalSpinBox(this);
        row.strength->setObjectName(QStringLiteral("source_strength_%1").arg(i));
        // The range of the weights of the table.
        row.strength->setRange(0.0, channel_colour_strength_maximum);
        row.strength->setDecimals(3);
        row.strength->setSingleStep(0.05);
        row.strength->setValue(1.0);
        row.strength->setPrefix(tr("× "));
        help(row.strength, strength_help());
        row.remove = new QPushButton(tr("Remove"), this);
        row.remove->setObjectName(QStringLiteral("remove_source_%1").arg(i));
        set_button_look(*row.remove, ButtonLook::quiet);
        help(row.remove, remove_help());
        // The component takes the place of the filter, as wide, so that the images stay where
        // they are when the space changes.
        row.component->setMinimumWidth(row.filter->sizeHint().width());
        const int row_index = static_cast<int>(i);
        source_grid_->addWidget(row.component, row_index, 0);
        source_grid_->addWidget(row.filter, row_index, 0);
        source_grid_->addWidget(row.image, row_index, 1);
        source_grid_->addWidget(row.swatch, row_index, 2);
        source_grid_->addWidget(row.hue, row_index, 3);
        source_grid_->addWidget(row.hue_slider, row_index, 4);
        source_grid_->addWidget(row.strength, row_index, 5);
        source_grid_->addWidget(row.remove, row_index, 6);
        QComboBox* filter_combo = row.filter;
        QComboBox* image_combo = row.image;
        DecimalSpinBox* hue_box = row.hue;
        QSlider* hue_slider = row.hue_slider;
        // The row of a colour control, found when it changes: rows are rebuilt as a whole.
        const auto row_of = [this](const QWidget* control) -> std::optional<std::size_t> {
            for (std::size_t r = 0; r < rows_.size(); ++r) {
                if (rows_[r].hue == control || rows_[r].hue_slider == control ||
                    rows_[r].strength == control) {
                    return r;
                }
            }
            return std::nullopt;
        };
        connect(hue_slider, &QSlider::valueChanged, this, [hue_box](int value) {
            // The number takes the slider's degrees and tells the row.
            hue_box->setValue(static_cast<double>(value));
        });
        connect(hue_box, &QDoubleSpinBox::valueChanged, this,
                [this, hue_box, hue_slider, row_of](double value) {
                    {
                        const QSignalBlocker blocker(hue_slider);
                        hue_slider->setValue(static_cast<int>(std::lround(value)));
                    }
                    if (const auto r = row_of(hue_box); r && !filling_) {
                        colour_edited(*r);
                    }
                });
        DecimalSpinBox* strength_box = row.strength;
        connect(strength_box, &QDoubleSpinBox::valueChanged, this, [this, strength_box, row_of] {
            if (const auto r = row_of(strength_box); r && !filling_) {
                colour_edited(*r);
            }
        });
        connect(filter_combo, &QComboBox::currentIndexChanged, this, [this] {
            if (filling_) {
                return;
            }
            rebuild_weights(mix());
            apply_preset_weights();
            update_state();
        });
        connect(image_combo, &QComboBox::currentIndexChanged, this, [this, image_combo] {
            if (!filling_) {
                image_chosen(image_combo);
            }
        });
        connect(row.remove, &QPushButton::clicked, this, [this, image_combo] {
            for (std::size_t r = 0; r < rows_.size(); ++r) {
                if (rows_[r].image == image_combo) {
                    remove_source(static_cast<int>(r));
                    return;
                }
            }
        });
        rows_.push_back(row);
    }
}

ChannelMix ChannelCombineWindow::mix() const {
    ChannelMix result;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        for (const auto& column : weights_) {
            result.weights[c].push_back(column[c]->value());
        }
    }
    return result;
}

void ChannelCombineWindow::rebuild_weights(std::optional<ChannelMix> keep) {
    QLayoutItem* item = nullptr;
    while ((item = weight_grid_->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }
    weights_.clear();
    const std::vector<ChannelFilter> row_filters = filters();
    // Outside RGB the table stays, disabled, with the weights of 1 that the components take:
    // its rows and columns both name the components, so that nothing in it names red, green or
    // blue, and the window keeps its layout when the space changes.
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        auto* label = new QLabel(colour_component_label(space_, c), this);
        label->setObjectName(QStringLiteral("mix_channel_%1").arg(c));
        weight_grid_->addWidget(label, static_cast<int>(c) + 1, 0);
    }
    for (std::size_t s = 0; s < row_filters.size(); ++s) {
        // A column is a source: its filter in RGB, else the component its row stands for.
        auto* header = new QLabel(space_ == ColourSpace::rgb || s >= colour_channel_count
                                      ? filter_label(row_filters[s])
                                      : colour_component_label(space_, s),
                                  this);
        header->setObjectName(QStringLiteral("mix_source_%1").arg(s));
        header->setAlignment(Qt::AlignCenter);
        weight_grid_->addWidget(header, 0, static_cast<int>(s) + 1);
        std::array<DecimalSpinBox*, colour_channel_count> column{};
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            auto* box = new DecimalSpinBox(this);
            box->setObjectName(QStringLiteral("weight_%1_%2").arg(c).arg(s));
            box->setRange(-4.0, 4.0);
            box->setDecimals(3);
            box->setSingleStep(0.05);
            const double value = keep && s < keep->weights[c].size() ? keep->weights[c][s] : 0.0;
            box->setValue(value);
            help(box, weight_help());
            weight_grid_->addWidget(box, static_cast<int>(c) + 1, static_cast<int>(s) + 1);
            connect(box, &QDoubleSpinBox::valueChanged, this, [this] {
                if (filling_) {
                    return;
                }
                // An edited weight makes the mix custom, and the colours follow the weights.
                {
                    const QSignalBlocker blocker(palette_);
                    palette_->setCurrentIndex(palette_->count() - 1);
                }
                colours_from_weights();
                update_state();
            });
            column[c] = box;
        }
        weights_.push_back(column);
    }
    weight_grid_->setColumnStretch(static_cast<int>(row_filters.size()) + 1, 1);
    colours_from_weights();
    update_weights_visibility();
}

void ChannelCombineWindow::update_weights_visibility() {
    const bool shown = weights_toggle_->isChecked() || space_ != ColourSpace::rgb;
    for (int i = 0; i < weight_grid_->count(); ++i) {
        if (QWidget* widget = weight_grid_->itemAt(i)->widget()) {
            widget->setVisible(shown);
        }
    }
}

void ChannelCombineWindow::show_weights(bool shown) { weights_toggle_->setChecked(shown); }

bool ChannelCombineWindow::weights_shown() const { return weights_toggle_->isChecked(); }

void ChannelCombineWindow::update_swatch(const Row& row) const {
    QPalette colours = row.swatch->palette();
    colours.setColor(QPalette::Window, row.coloured
                                           ? hue_swatch_colour(row.hue->value(), row.saturation)
                                           : workspace_colour());
    row.swatch->setPalette(colours);
}

void ChannelCombineWindow::colours_from_weights() {
    const bool was_filling = filling_;
    filling_ = true;
    for (std::size_t r = 0; r < rows_.size() && r < weights_.size(); ++r) {
        Row& row = rows_[r];
        const auto colour = channel_colour_of_weights(
            {weights_[r][0]->value(), weights_[r][1]->value(), weights_[r][2]->value()});
        row.coloured = colour.has_value();
        if (colour) {
            // A source left out keeps the hue it was given, so that its strength brings it back.
            if (colour->strength > 0.0) {
                row.hue->setValue(colour->hue);
                row.saturation = colour->saturation;
            }
            row.strength->setValue(colour->strength);
        }
        update_swatch(row);
    }
    filling_ = was_filling;
}

void ChannelCombineWindow::colour_edited(std::size_t row) {
    if (row >= rows_.size() || row >= weights_.size() || space_ != ColourSpace::rgb) {
        return;
    }
    Row& edited = rows_[row];
    edited.coloured = true;
    const auto weights = channel_colour_weights(ChannelColour{.hue = edited.hue->value(),
                                                              .strength = edited.strength->value(),
                                                              .saturation = edited.saturation});
    filling_ = true;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        weights_[row][c]->setValue(weights[c]);
    }
    filling_ = false;
    {
        // A colour changed by hand makes the mix custom.
        const QSignalBlocker blocker(palette_);
        palette_->setCurrentIndex(palette_->count() - 1);
    }
    update_swatch(edited);
    update_state();
}

std::vector<std::optional<ChannelColour>> ChannelCombineWindow::colours() const {
    std::vector<std::optional<ChannelColour>> list;
    for (const Row& row : rows_) {
        if (row.coloured) {
            list.emplace_back(ChannelColour{.hue = row.hue->value(),
                                            .strength = row.strength->value(),
                                            .saturation = row.saturation});
        } else {
            list.emplace_back(std::nullopt);
        }
    }
    return list;
}

void ChannelCombineWindow::set_colour(int row, const ChannelColour& colour) {
    if (row < 0 || row >= static_cast<int>(rows_.size()) || space_ != ColourSpace::rgb) {
        return;
    }
    Row& chosen = rows_[static_cast<std::size_t>(row)];
    chosen.saturation = std::clamp(colour.saturation, 0.0, 1.0);
    {
        // One change of the weights for the whole colour.
        filling_ = true;
        double hue = std::fmod(colour.hue, 360.0);
        if (hue < 0.0) {
            hue += 360.0;
        }
        chosen.hue->setValue(hue);
        chosen.strength->setValue(colour.strength);
        filling_ = false;
    }
    colour_edited(static_cast<std::size_t>(row));
}

void ChannelCombineWindow::apply_preset_weights() {
    const QString identifier = preset();
    if (identifier.isEmpty() || space_ != ColourSpace::rgb) {
        return;
    }
    const QByteArray text = identifier.toUtf8();
    const ChannelPreset* chosen = find_channel_preset(text_view(text));
    if (chosen == nullptr) {
        return;
    }
    ChannelMix preset_mix;
    try {
        preset_mix = preset_channel_mix(*chosen, filters());
    } catch (const ProcessError&) {
        // problem() says which filter is missing; the weights stay at 0 until it is there.
        for (auto& weights : preset_mix.weights) {
            weights.assign(rows_.size(), 0.0);
        }
    }
    filling_ = true;
    for (std::size_t s = 0; s < weights_.size(); ++s) {
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            weights_[s][c]->setValue(preset_mix.weights[c][s]);
        }
    }
    filling_ = false;
    colours_from_weights();
}

void ChannelCombineWindow::add_source(ChannelFilter filter) {
    std::vector<ChannelFilter> list = filters();
    QStringList keys = chosen_keys();
    const ChannelMix kept = mix();
    list.push_back(filter);
    keys << QString();
    rebuild_rows(list, keys);
    rebuild_weights(kept);
    apply_preset_weights();
    update_state();
}

void ChannelCombineWindow::remove_source(int row) {
    if (row < 0 || row >= static_cast<int>(rows_.size())) {
        return;
    }
    std::vector<ChannelFilter> list = filters();
    QStringList keys = chosen_keys();
    ChannelMix kept = mix();
    list.erase(list.begin() + row);
    keys.removeAt(row);
    for (auto& weights : kept.weights) {
        weights.erase(weights.begin() + row);
    }
    // Deleting the button whose click got here is deferred until the click has been handled.
    for (const Row& old : rows_) {
        for (QWidget* widget :
             std::initializer_list<QWidget*>{old.component, old.filter, old.image, old.swatch,
                                             old.hue, old.hue_slider, old.strength, old.remove}) {
            widget->hide();
            widget->deleteLater();
        }
    }
    rows_.clear();
    rebuild_rows(list, keys);
    rebuild_weights(kept);
    apply_preset_weights();
    update_state();
}

void ChannelCombineWindow::choose_image(int row, const QString& key) {
    if (row < 0 || row >= static_cast<int>(rows_.size())) {
        return;
    }
    const int index = rows_[static_cast<std::size_t>(row)].image->findData(key);
    rows_[static_cast<std::size_t>(row)].image->setCurrentIndex(index < 0 ? 0 : index);
    update_state();
}

void ChannelCombineWindow::set_filter(int row, ChannelFilter filter) {
    if (row < 0 || row >= static_cast<int>(rows_.size())) {
        return;
    }
    QComboBox* combo = rows_[static_cast<std::size_t>(row)].filter;
    combo->setCurrentIndex(combo->findData(static_cast<int>(filter)));
}

void ChannelCombineWindow::set_weight(std::size_t channel, int source, double weight) {
    if (channel < colour_channel_count && source >= 0 &&
        source < static_cast<int>(weights_.size())) {
        weights_[static_cast<std::size_t>(source)][channel]->setValue(weight);
    }
}

void ChannelCombineWindow::set_lightness(bool on, const QString& key, double strength) {
    filling_ = true;
    const int index = lightness_image_->findData(key);
    lightness_image_->setCurrentIndex(index < 0 ? 0 : index);
    strength_->setValue(strength);
    filling_ = false;
    lightness_->setChecked(on);
    update_state();
}

// --- State, picture and combining ---------------------------------------------------------------

QString ChannelCombineWindow::problem() const {
    if (rows_.empty()) {
        return tr("Add a source.");
    }
    const QString identifier = space_ == ColourSpace::rgb ? preset() : QString();
    if (!identifier.isEmpty()) {
        const QByteArray text = identifier.toUtf8();
        if (const ChannelPreset* chosen = find_channel_preset(text_view(text))) {
            try {
                (void)preset_channel_mix(*chosen, filters());
            } catch (const ProcessError&) {
                QStringList missing;
                for (const ChannelFilter filter : chosen->filters()) {
                    const auto list = filters();
                    if (std::count(list.begin(), list.end(), filter) != 1) {
                        missing << filter_label(filter);
                    }
                }
                return tr("The palette needs one row each for %1.").arg(name_list(missing));
            }
        }
    }
    std::vector<ChannelSource> sources;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const QString key = rows_[i].image->currentData().toString();
        const ChannelCandidate* entry = candidate(key);
        if (entry == nullptr) {
            return tr("Choose an image for %1 (row %2).")
                .arg(space_ == ColourSpace::rgb ? rows_[i].filter->currentText()
                                                : colour_component_label(space_, i))
                .arg(i + 1);
        }
        if (!entry->problem.isEmpty()) {
            return entry->problem;
        }
        if (!entry->image) {
            return tr("%1 is being read.").arg(entry->name);
        }
        sources.push_back({entry->image.get(), entry->name.toStdString(), ChannelFilter::other});
    }
    if (lightness_used()) {
        const ChannelCandidate* entry = candidate(lightness_image_->currentData().toString());
        if (entry == nullptr) {
            return tr("Choose the image whose lightness the colour image takes.");
        }
        if (!entry->problem.isEmpty()) {
            return entry->problem;
        }
        if (!entry->image) {
            return tr("%1 is being read.").arg(entry->name);
        }
        // The engine's check of sizes and channels, with the luminance image as a source that
        // contributes nothing.
        sources.push_back({entry->image.get(), entry->name.toStdString(), ChannelFilter::other});
        ChannelMix with_lightness = mix();
        for (auto& weights : with_lightness.weights) {
            weights.push_back(0.0);
        }
        return QString::fromStdString(channel_combination_problem(sources, with_lightness, space_));
    }
    return QString::fromStdString(channel_combination_problem(sources, mix(), space_));
}

bool ChannelCombineWindow::lightness_applies() const {
    return !colour_space_info(space_).lightness_component.has_value();
}

bool ChannelCombineWindow::lightness_used() const {
    return lightness_->isChecked() && lightness_applies();
}

void ChannelCombineWindow::update_space_controls() {
    const bool rgb = space_ == ColourSpace::rgb;
    palette_->setEnabled(rgb);
    add_button_->setEnabled(rgb);
    for (std::size_t r = 0; r < rows_.size(); ++r) {
        const Row& row = rows_[r];
        if (!rgb && r < colour_channel_count) {
            row.component->setText(colour_component_label(space_, r));
            row.component->setProperty(help_property, component_help(space_, r));
        }
        // A row of another space stands for a component, not for a filter: a filter shown there,
        // even disabled, would read as the source of the component. It comes back with RGB.
        row.component->setVisible(!rgb);
        row.filter->setVisible(rgb);
        row.filter->setEnabled(rgb);
        row.remove->setEnabled(rgb);
        // A component takes its image as it is: it has no colour.
        for (QWidget* control :
             std::initializer_list<QWidget*>{row.swatch, row.hue, row.hue_slider, row.strength}) {
            control->setVisible(rgb);
        }
        row.hue->setEnabled(row.coloured);
        row.hue_slider->setEnabled(row.coloured);
        row.strength->setEnabled(row.coloured);
    }
    for (const auto& column : weights_) {
        for (DecimalSpinBox* box : column) {
            box->setEnabled(rgb);
        }
    }
    // Outside RGB the weights are the only place that shows which image makes which component.
    weights_toggle_->setEnabled(rgb);
    update_weights_visibility();
    lightness_->setEnabled(lightness_applies());
    lightness_image_->setEnabled(lightness_used());
    strength_->setEnabled(lightness_used());
}

QString ChannelCombineWindow::message() const { return message_->text(); }

void ChannelCombineWindow::update_state() {
    if (filling_) {
        return;
    }
    const QString text = combining_ ? tr("Combining...") : problem();
    message_->setText(text);
    combine_button_->setEnabled(!combining_ && text.isEmpty());
    update_space_controls();
    update_preview();
}

void ChannelCombineWindow::update_preview() {
    if (!problem().isEmpty()) {
        preview_ = QImage();
        picture_->setPixmap(QPixmap());
        picture_->setText(tr("No preview"));
        return;
    }
    // The reduced sources, made on threads of the pool the first time an image is used.
    std::vector<std::shared_ptr<const Image>> full;
    for (const QString& key : chosen_keys()) {
        full.push_back(candidate(key)->image);
    }
    if (lightness_used()) {
        full.push_back(candidate(lightness_image_->currentData().toString())->image);
    }
    std::vector<std::shared_ptr<const ReducedImages>> reduced;
    bool waiting = false;
    for (const std::shared_ptr<const Image>& image : full) {
        const auto found = reduced_.find(image.get());
        const bool known = found != reduced_.end() && found->second.first.lock() == image;
        if (known && found->second.second) {
            reduced.push_back(found->second.second);
            continue;
        }
        waiting = true;
        if (known) {
            continue; // being reduced
        }
        reduced_[image.get()] = {image, nullptr};
        run_in_background<std::shared_ptr<const ReducedImages>>(
            pool_, this,
            [image](const std::function<void(double)>& /*progress*/) {
                return std::shared_ptr<const ReducedImages>(std::make_shared<ReducedImages>(
                    ReducedImages{reduced_image(*image, picture_size),
                                  block_mean_image(*image, picture_size)}));
            },
            [this, image](Outcome<std::shared_ptr<const ReducedImages>> outcome) {
                auto* result = std::get_if<std::shared_ptr<const ReducedImages>>(&outcome);
                if (result == nullptr) {
                    reduced_.erase(image.get());
                    return;
                }
                reduced_[image.get()] = {image, *result};
                update_preview();
            });
    }
    if (waiting) {
        return;
    }
    try {
        // The result from the picked pixels for the display stretch, from the means to be shown.
        const auto made = [&](Image ReducedImages::*which) {
            std::vector<ChannelSource> sources;
            for (std::size_t i = 0; i < rows_.size(); ++i) {
                sources.push_back({&((*reduced[i]).*which), std::string(), ChannelFilter::other});
            }
            Image image = combine_channels(sources, mix(), space_);
            if (lightness_used()) {
                image =
                    replace_lightness(image, {}, (*reduced.back()).*which, {}, strength_->value());
            }
            return image;
        };
        const std::vector<ChannelStatistics> statistics =
            image_statistics(made(&ReducedImages::picked));
        const std::vector<DisplayTransfer> transfers = suggest_display_transfers(statistics);
        const Image result = made(&ReducedImages::mean);
        QImage picture(static_cast<int>(result.width()), static_cast<int>(result.height()),
                       QImage::Format_RGB32);
        const auto stride = static_cast<std::size_t>(picture.bytesPerLine() / 4);
        render_display(
            result, DisplayView{}, transfers,
            DisplayBuffer{std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(picture.bits()),
                                                   stride * result.height()),
                          result.width(), result.height(), stride});
        preview_ = picture;
        picture_->setText(QString());
        picture_->setPixmap(QPixmap::fromImage(picture));
    } catch (const std::exception& error) {
        preview_ = QImage();
        picture_->setPixmap(QPixmap());
        picture_->setText(QString::fromStdString(error.what()));
    }
}

bool ChannelCombineWindow::combine() {
    if (combining_) {
        return false;
    }
    const QString reason = problem();
    if (!reason.isEmpty()) {
        message_->setText(reason);
        return false;
    }
    ChannelCombination combination;
    for (const QString& key : chosen_keys()) {
        const ChannelCandidate* entry = candidate(key);
        combination.images.push_back(entry->image);
        combination.headers.push_back(entry->metadata);
        combination.names << entry->name;
    }
    combination.filters = filters();
    combination.mix = mix();
    combination.space = space_;
    if (lightness_used()) {
        const ChannelCandidate* entry = candidate(lightness_image_->currentData().toString());
        combination.lightness = entry->image;
        combination.lightness_header = entry->metadata;
        combination.lightness_name = entry->name;
        combination.strength = strength_->value();
    }
    combining_ = true;
    update_state();
    combine_channel_images(pool_, this, std::move(combination),
                           [this](std::optional<ChannelResult> result, const QString& problem) {
                               combining_ = false;
                               update_state();
                               if (!result) {
                                   message_->setText(
                                       tr("The channels could not be combined: %1").arg(problem));
                                   return;
                               }
                               if (finished_) {
                                   finished_(std::move(*result));
                               }
                           });
    return true;
}

ChannelCombinationTexts channel_combination_texts(const ChannelCombination& combination) {
    ChannelCombinationTexts texts;
    const QStringList& names = combination.names;
    if (combination.space == ColourSpace::rgb) {
        texts.name =
            QString::fromStdString(channel_mix_letters(combination.filters, combination.mix));
        texts.origin = ChannelCombineWindow::tr("the combination of %1").arg(name_list(names));
    } else {
        // The suffixes of the components, as the split images have them: "HSV", "Lab".
        for (const ColourComponentInfo& component :
             colour_space_info(combination.space).components) {
            texts.name += QString::fromLatin1(component.suffix.data(),
                                              static_cast<qsizetype>(component.suffix.size()));
        }
        texts.origin = ChannelCombineWindow::tr("the combination of %1 as %2")
                           .arg(name_list(names), colour_space_label(combination.space));
    }
    texts.report = mix_text(combination.mix, names, combination.space);
    if (combination.lightness) {
        texts.name = QStringLiteral("L") + texts.name;
        texts.origin = ChannelCombineWindow::tr("%1 with the lightness of %2")
                           .arg(texts.origin, combination.lightness_name);
        texts.report += ChannelCombineWindow::tr(", lightness from %1 at strength %2")
                            .arg(combination.lightness_name,
                                 number_locale().toString(combination.strength, 'g', 6));
    }
    return texts;
}

void combine_channel_images(
    QThreadPool& pool, QObject* context, ChannelCombination combination,
    std::function<void(std::optional<ChannelResult> result, const QString& problem)> done) {
    struct Job {
        ChannelCombination combination;
        std::vector<std::string> names;
        std::string lightness_name;
        /// What the engine said about the header, written by the work and read once it has
        /// ended.
        std::vector<std::string> notes;
    };
    const ChannelCombinationTexts texts = channel_combination_texts(combination);
    const QString english_origin = [&] {
        const SourceTexts source(true, SourceTexts::Reach::everywhere);
        return channel_combination_texts(combination).origin;
    }();
    auto job = std::make_shared<Job>();
    for (const QString& name : combination.names) {
        job->names.push_back(name.toStdString());
    }
    job->lightness_name = combination.lightness_name.toStdString();
    job->combination = std::move(combination);
    const auto start = std::chrono::steady_clock::now();
    run_in_background<std::shared_ptr<RenderedDocument>>(
        pool, context,
        [job](const std::function<void(double)>& progress) {
            const ChannelCombination& made = job->combination;
            std::vector<ChannelSource> sources;
            for (std::size_t i = 0; i < made.images.size(); ++i) {
                sources.push_back({made.images[i].get(), job->names[i], ChannelFilter::other,
                                   made.headers[i].get()});
            }
            ExecutionContext execution;
            execution.progress = progress;
            execution.messages = [&job](std::string_view note) { job->notes.emplace_back(note); };
            Image result = combine_channels(sources, made.mix, made.space, execution);
            if (made.lightness) {
                result = replace_lightness(result, "the combined image", *made.lightness,
                                           job->lightness_name, made.strength, execution,
                                           made.lightness_header.get());
            }
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(result)));
        },
        [job, texts, english_origin, start,
         done = std::move(done)](Outcome<std::shared_ptr<RenderedDocument>> outcome) {
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                done(std::nullopt, failure->message);
                return;
            }
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            QStringList notes;
            for (const std::string& note : job->notes) {
                // The engine's sentences are English, as its messages are everywhere.
                notes << QString::fromStdString(note);
            }
            done(ChannelResult{std::get<std::shared_ptr<RenderedDocument>>(outcome),
                               texts.name,
                               {texts.origin, english_origin},
                               ChannelCombineWindow::tr("%1 in %2 s")
                                   .arg(texts.report)
                                   .arg(seconds, 0, 'f', 2),
                               notes},
                 QString());
        });
}

} // namespace starbench::app
