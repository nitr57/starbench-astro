// SPDX-License-Identifier: GPL-3.0-or-later

// Sources. Read as well, nothing taken: Free-Astro Team, Siril documentation, "Main Toolbar"
// (display modes, linked and unlinked AutoStretch), https://siril.readthedocs.io/en/stable/GUI/
// toolbar.html, read 2026-12-12; Siril source, src/filters/mtf.c (find_linked_midtones_balance,
// find_unlinked_midtones_balance; GPL-3.0-or-later), https://gitlab.com/free-astro/siril, read
// 2026-12-12; Franklin Marek, Seti Astro Suite Pro, src/setiastro/saspro/imageops/stretch.py
// (GPL-3.0), https://github.com/setiastro/setiastrosuitepro, read 2026-12-12. The stronger
// settings are derived in starbench/display.h (strong_display_stretch).

#include "display_stretch_window.h"

#include "compute_devices.h"
#include "form_layout.h"
#include "help_tip.h"
#include "histogram_plot.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "numbers.h"
#include "process_icon_handle.h"
#include "source_texts.h"
#include "style.h"

#include <starbench/document.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

constexpr const char* mode_automatic = "automatic";
constexpr const char* mode_by_hand = "by_hand";

/// The ranges of the points, as Histogram Stretch has them.
constexpr double least_midtone = 0.0001;
constexpr double most_midtone = 0.9999;
/// The least distance of black and white point.
constexpr double point_gap = 1e-6;
/// The ranges of the automatic settings: those of Auto Stretch.
constexpr double least_target = 0.01;
constexpr double most_target = 0.5;
constexpr double least_clipping = 0.5;
constexpr double most_clipping = 10.0;
/// The length of an image's name the target line keeps room for, in characters.
constexpr int target_name_characters = 24;

std::string text(const QString& value) { return value.toStdString(); }

ParameterDeclaration real(const char* identifier, const QString& label, const QString& help,
                          RealParameter kind) {
    ParameterDeclaration parameter;
    parameter.identifier = identifier;
    parameter.label = text(label);
    parameter.help = text(help);
    parameter.kind = std::move(kind);
    return parameter;
}

ProcessDeclaration make_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "display_stretch";
    declaration.label = text(DisplayStretchWindow::tr("Display Stretch"));
    declaration.summary = text(
        DisplayStretchWindow::tr("Adjusts how an image window brightens the image for the screen, "
                                 "automatically or by hand; changes no sample."));
    // Never registered as a process: the declaration describes the settings of the window and
    // of its icons only, which nothing applies as a step.
    declaration.keeps_size = true;
    declaration.pointwise = true;
    declaration.reduced_preview = ReducedPreview::exact;
    auto& parameters = declaration.parameters;
    {
        ParameterDeclaration mode;
        mode.identifier = "mode";
        mode.label = text(DisplayStretchWindow::tr("Mode"));
        mode.help =
            text(DisplayStretchWindow::tr("Automatic: the transfers follow the image by its "
                                          "statistics. Set by hand: black point, midtone and white "
                                          "point stay as they are set."));
        mode.kind = ChoiceParameter{
            {ChoiceOption{mode_automatic, text(DisplayStretchWindow::tr("Automatic")),
                          text(DisplayStretchWindow::tr("by the statistics of the image."))},
             ChoiceOption{mode_by_hand, text(DisplayStretchWindow::tr("Set by hand")),
                          text(DisplayStretchWindow::tr("with the points below."))}},
            mode_automatic};
        parameters.push_back(std::move(mode));
    }
    parameters.push_back(
        real("background_target", DisplayStretchWindow::tr("Background target"),
             DisplayStretchWindow::tr(
                 "The brightness the background is shown with, from 0 (black) to 1 (white)."),
             RealParameter{0.25, least_target, most_target, 0.01, ControlScale::linear, "", 2}));
    parameters.push_back(real(
        "shadow_clipping", DisplayStretchWindow::tr("Shadow clipping"),
        DisplayStretchWindow::tr(
            "How far below the background the black point lies, in noise widths."),
        RealParameter{2.8, least_clipping, most_clipping, 0.1, ControlScale::linear, "sigma", 1}));
    {
        ParameterDeclaration together;
        together.identifier = "link_channels";
        together.label = text(DisplayStretchWindow::tr("Channels together"));
        together.help =
            text(DisplayStretchWindow::tr("On: one transfer for all channels of a colour image, "
                                          "which keeps its colour balance. Off: one for each."));
        together.kind = BooleanParameter{.default_value = true};
        parameters.push_back(std::move(together));
    }
    const std::array<const char*, 3> prefixes{"", "green_", "blue_"};
    const std::array<QString, 3> of{DisplayStretchWindow::tr("all channels or red"),
                                    DisplayStretchWindow::tr("green"),
                                    DisplayStretchWindow::tr("blue")};
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string prefix = prefixes[c];
        ParameterDeclaration black =
            real("", DisplayStretchWindow::tr("Black point (%1)").arg(of[c]),
                 DisplayStretchWindow::tr("Shown black: everything at or below it."),
                 RealParameter{0.0, 0.0, 1.0, 0.00001, ControlScale::linear, "", 7});
        black.identifier = prefix + "black_point";
        ParameterDeclaration midtone =
            real("", DisplayStretchWindow::tr("Midtone (%1)").arg(of[c]),
                 DisplayStretchWindow::tr(
                     "Shown middle grey, as a place between black and white point."),
                 RealParameter{0.5, least_midtone, most_midtone, 0.0001, ControlScale::logarithmic,
                               "", 6});
        midtone.identifier = prefix + "midtone";
        ParameterDeclaration white =
            real("", DisplayStretchWindow::tr("White point (%1)").arg(of[c]),
                 DisplayStretchWindow::tr("Shown white: everything at or above it."),
                 RealParameter{1.0, 0.0, 1.0, 0.001, ControlScale::linear, "", 7});
        white.identifier = prefix + "white_point";
        for (ParameterDeclaration* point : {&black, &midtone, &white}) {
            ParameterCondition hand{.parameter = "mode", .options = {mode_by_hand}};
            if (c > 0) {
                hand.all = {ParameterCondition{.parameter = "link_channels", .when_on = false}};
            }
            point->used_when = std::move(hand);
            parameters.push_back(std::move(*point));
        }
    }
    return declaration;
}

const std::array<const char*, 3> point_prefixes{"", "green_", "blue_"};

double clamped(double value, double low, double high) {
    return std::isfinite(value) ? std::clamp(value, low, high) : low;
}

/// The midtone of a transfer as the plot places its handle: between black and white point.
double midtone_position(const DisplayTransfer& transfer) {
    return transfer.black + transfer.midtone * (transfer.white - transfer.black);
}

void set_text_colour(QLabel& label, const QColor& colour) {
    QPalette colours = label.palette();
    colours.setColor(QPalette::WindowText, colour);
    label.setPalette(colours);
}

QString number_text(double value, int decimals) { return QString::number(value, 'f', decimals); }

} // namespace

const ProcessDeclaration& display_stretch_declaration() {
    static const ProcessDeclaration declaration = made_translated(make_declaration);
    return declaration;
}

DisplayStretchChoice display_stretch_choice_of(const ParameterSet& parameters) {
    DisplayStretchChoice choice;
    choice.on = true;
    choice.kind = parameters.choice("mode") == mode_by_hand ? DisplayStretchKind::by_hand
                                                            : DisplayStretchKind::automatic;
    choice.automatic.background_target = parameters.real("background_target");
    choice.automatic.shadow_clipping = parameters.real("shadow_clipping");
    const bool together = parameters.boolean("link_channels");
    choice.automatic.link_channels = together;
    choice.by_hand.clear();
    for (std::size_t c = 0; c < (together ? 1U : 3U); ++c) {
        const std::string prefix = point_prefixes[c];
        DisplayTransfer transfer;
        transfer.black = parameters.real(prefix + "black_point");
        transfer.midtone = parameters.real(prefix + "midtone");
        transfer.white = parameters.real(prefix + "white_point");
        if (!transfer.valid()) {
            // A black point at or above the white point shows nothing: the identity instead.
            transfer = DisplayTransfer{};
        }
        choice.by_hand.push_back(transfer);
    }
    return choice;
}

ParameterSet display_stretch_parameters(const DisplayStretchChoice& choice) {
    ParameterSet parameters(display_stretch_declaration());
    parameters.set(
        "mode",
        std::string(choice.kind == DisplayStretchKind::by_hand ? mode_by_hand : mode_automatic));
    parameters.set("background_target",
                   clamped(choice.automatic.background_target, least_target, most_target));
    parameters.set("shadow_clipping",
                   clamped(choice.automatic.shadow_clipping, least_clipping, most_clipping));
    parameters.set("link_channels", choice.linked());
    const std::vector<DisplayTransfer> transfers = hand_transfers(choice, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string prefix = point_prefixes[c];
        const DisplayTransfer& transfer = transfers[c];
        const double black = clamped(transfer.black, 0.0, 1.0 - point_gap);
        parameters.set(prefix + "black_point", black);
        parameters.set(prefix + "midtone", clamped(transfer.midtone, least_midtone, most_midtone));
        parameters.set(prefix + "white_point", clamped(transfer.white, black + point_gap, 1.0));
    }
    return parameters;
}

QString display_stretch_image_note(const ProcessIcon& icon) {
    if (icon.parameters.choice("mode") == mode_by_hand) {
        return DisplayStretchWindow::tr(
            "It sets the display stretch of the image it is dropped on, on and by "
            "hand with these points; no step.");
    }
    return DisplayStretchWindow::tr(
        "It sets the display stretch of the image it is dropped on, on and "
        "automatic with these settings, which follow that image; no step.");
}

std::optional<ParameterSet> display_stretch_step(const DisplayStretch& stretch, QString* problem) {
    const auto refuse = [&](const QString& reason) -> std::optional<ParameterSet> {
        if (problem != nullptr) {
            *problem = reason;
        }
        return std::nullopt;
    };
    if (!stretch.on) {
        return refuse(
            DisplayStretchWindow::tr("The display stretch is off: the image is shown as it is, and "
                                     "there is nothing to apply."));
    }
    if (stretch.transfers.empty()) {
        return refuse(
            DisplayStretchWindow::tr("The display stretch shows the samples as they are: there is "
                                     "nothing to apply."));
    }
    if (!stretch.by_hand && !stretch.from_file) {
        const Process* process = find_process("auto_stretch");
        if (process == nullptr) {
            return refuse(DisplayStretchWindow::tr("Auto Stretch is not there."));
        }
        const DisplayStretchSettings& settings = stretch.settings;
        if (settings.background_target < least_target || settings.background_target > most_target ||
            settings.shadow_clipping < least_clipping || settings.shadow_clipping > most_clipping) {
            return refuse(
                DisplayStretchWindow::tr("The automatic settings lie beyond the ranges of Auto "
                                         "Stretch."));
        }
        ParameterSet parameters = process->default_parameters();
        parameters.set("background_target", settings.background_target);
        parameters.set("shadow_clipping", settings.shadow_clipping);
        parameters.set("link_channels", settings.link_channels);
        return parameters;
    }
    const Process* process = find_process("midtone_stretch");
    if (process == nullptr) {
        return refuse(DisplayStretchWindow::tr("Histogram Stretch is not there."));
    }
    for (const DisplayTransfer& transfer : stretch.transfers) {
        if (transfer.low != 0.0 || transfer.high != 1.0) {
            return refuse(
                DisplayStretchWindow::tr("The display function of the file widens the range of the "
                                         "picture, which Histogram Stretch cannot do. Move a point "
                                         "to set the display stretch by hand first."));
        }
        if (!transfer.valid() || transfer.black < 0.0 || transfer.white > 1.0 ||
            transfer.midtone < least_midtone || transfer.midtone > most_midtone) {
            return refuse(
                DisplayStretchWindow::tr("A point of the display stretch lies beyond the ranges of "
                                         "Histogram Stretch (black and white point from 0 to 1, "
                                         "midtone from 0.0001 to 0.9999)."));
        }
    }
    ParameterSet parameters = process->default_parameters();
    const bool alike =
        std::all_of(stretch.transfers.begin(), stretch.transfers.end(),
                    [&](const DisplayTransfer& t) { return t == stretch.transfers.front(); });
    const std::size_t channels = alike ? 1 : stretch.transfers.size();
    parameters.set("channels_apart", !alike);
    for (std::size_t c = 0; c < channels; ++c) {
        const std::string prefix = point_prefixes[c];
        const DisplayTransfer& transfer = stretch.transfers[c];
        parameters.set(prefix + "black_point", transfer.black);
        parameters.set(prefix + "midtone", transfer.midtone);
        parameters.set(prefix + "white_point", transfer.white);
    }
    return parameters;
}

void set_display_stretch_from_icon(ImageWindow& window, const ProcessIcon& icon) {
    DisplayStretchChoice choice = display_stretch_choice_of(icon.parameters);
    choice.on = true;
    window.view().set_display_stretch_choice(choice);
}

// --- The window ---------------------------------------------------------------------------------

DisplayStretchWindow::DisplayStretchWindow(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("display_stretch_window"));
    setWindowTitle(tr("Display Stretch"));

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);
    outer->setSizeConstraint(QLayout::SetMinimumSize);

    // The texts that change keep their room (steady_text.h): nothing moves as they change.
    target_label_ = new SteadyText(this);
    target_label_->setObjectName(QStringLiteral("display_stretch_target"));
    target_label_->setTextFormat(Qt::PlainText);
    target_label_->set_possible_texts(
        {tr("Activate an image to adjust its display stretch."),
         tr("Display stretch of %1").arg(QString(target_name_characters, QLatin1Char('x')))});
    outer->addWidget(target_label_);

    auto* top = new QHBoxLayout;
    form_layout::set_row(*top);
    on_box_ = new QCheckBox(tr("On"), this);
    on_box_->setObjectName(QStringLiteral("display_stretch_switch"));
    on_box_->setToolTip(tr("Whether the image window brightens the image for the screen, as "
                           "View › Display Stretch and Ctrl+A switch it."));
    top->addWidget(on_box_);
    auto* mode_label = new QLabel(tr("Mode"), this);
    mode_box_ = new QComboBox(this);
    mode_box_->setObjectName(QStringLiteral("display_stretch_mode"));
    mode_box_->addItem(tr("Automatic"));
    mode_box_->addItem(tr("Set by hand"));
    mode_box_->setToolTip(tr("Automatic: the transfers follow the image by its statistics, after "
                             "every step and undo. Set by hand: black point, midtone and white "
                             "point stay as they are set whatever the image becomes. Moving a "
                             "point sets the stretch by hand."));
    mode_label->setBuddy(mode_box_);
    top->addSpacing(form_layout::column_spacing);
    top->addWidget(mode_label);
    top->addWidget(mode_box_);
    top->addStretch(1);
    outer->addLayout(top);

    state_label_ = new SteadyText(this);
    state_label_->setObjectName(QStringLiteral("display_stretch_state"));
    state_label_->setTextFormat(Qt::PlainText);
    state_label_->set_possible_texts(
        {tr("Off: the image is shown as it is."),
         tr("Automatic: follows the image; the points show what it gives now."),
         tr("Automatic, from the display function of the file while the image is as the file "
            "holds it."),
         tr("Set by hand: stays as set while the image changes."),
         tr("Automatic: this image needs no brightening.")});
    set_text_colour(*state_label_, secondary_text_colour());
    outer->addWidget(state_label_);

    plot_ = new HistogramPlot(this);
    plot_->setObjectName(QStringLiteral("display_stretch_plot"));
    plot_->setToolTip(tr("The histogram of what the image window shows, with the transfer curve "
                         "of the channel edited over it. Drag the handles below it for black "
                         "point, midtone and white point; the wheel zooms."));
    outer->addWidget(plot_);
    worker_ = new HistogramWorker(0, 0.0, 1.0, this);

    auto* grid = new QGridLayout;
    form_layout::set_grid(*grid);
    int row = 0;
    const auto add_row = [&](QLabel* label, QWidget* field, int column = 0) {
        label->setBuddy(field);
        grid->addWidget(label, row, column);
        grid->addWidget(field, row, column + 1);
    };

    channel_box_ = new QComboBox(this);
    channel_box_->setObjectName(QStringLiteral("display_stretch_channel"));
    channel_box_->addItem(tr("Red"));
    channel_box_->addItem(tr("Green"));
    channel_box_->addItem(tr("Blue"));
    channel_box_->setToolTip(tr("The channel whose points the handles and the fields set, while "
                                "the channels of a colour image are apart."));
    add_row(new QLabel(tr("Channel"), this), channel_box_);
    together_box_ = new QCheckBox(tr("Channels together"), this);
    together_box_->setObjectName(QStringLiteral("display_stretch_together"));
    together_box_->setToolTip(tr("On: one transfer for all channels of a colour image, which "
                                 "keeps its colour balance. Off: red, green and blue each by "
                                 "itself, which shows a background with a colour cast grey but "
                                 "hides the cast. As View › Stretch Channels Together."));
    grid->addWidget(together_box_, row, 2, 1, 2);
    ++row;

    const auto point_box = [this](const char* name, double low, double high, int decimals,
                                  double step, const QString& tip) {
        auto* field = new DecimalSpinBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setRange(low, high);
        field->setDecimals(decimals);
        field->setSingleStep(step);
        field->setKeyboardTracking(false);
        field->setToolTip(tip);
        return field;
    };
    black_field_ = point_box("display_stretch_black", 0.0, 1.0, 7, 0.0001,
                             tr("Black point: what is at or below it is shown black."));
    midtone_field_ = point_box("display_stretch_midtone", least_midtone, most_midtone, 6, 0.001,
                               tr("Midtone: the place between black and white point that is "
                                  "shown middle grey; below 0.5 brightens."));
    white_field_ = point_box("display_stretch_white", 0.0, 1.0, 7, 0.001,
                             tr("White point: what is at or above it is shown white."));
    add_row(new QLabel(tr("Black point"), this), black_field_);
    add_row(new QLabel(tr("Midtone"), this), midtone_field_, 2);
    ++row;
    add_row(new QLabel(tr("White point"), this), white_field_);
    ++row;

    target_field_ = point_box("display_stretch_background", least_target, most_target, 2, 0.01,
                              tr("Automatic: the brightness the background is shown with (0.25 by "
                                 "default)."));
    clipping_field_ = point_box("display_stretch_clipping", least_clipping, most_clipping, 1, 0.1,
                                tr("Automatic: how far below the background the black point "
                                   "lies, in noise widths (2.8 by default)."));
    add_row(new QLabel(tr("Background target"), this), target_field_);
    add_row(new QLabel(tr("Shadow clipping"), this), clipping_field_, 2);
    ++row;
    form_layout::set_one_width(
        {black_field_, midtone_field_, white_field_, target_field_, clipping_field_, channel_box_});
    outer->addLayout(grid);

    auto* strong_row = new QHBoxLayout;
    form_layout::set_row(*strong_row);
    stronger_button_ = new QPushButton(tr("Stronger"), this);
    stronger_button_->setObjectName(QStringLiteral("display_stretch_stronger"));
    stronger_button_->setToolTip(
        tr("Automatic with the background at %1 and the black point %2 noise widths below it, "
           "for looking for faint structure and gradients: about %3 times the contrast of the "
           "defaults (%4 and %5) in the background, with about 2 % of its samples shown black.")
            .arg(number_text(strong_display_stretch.background_target, 2),
                 number_text(strong_display_stretch.shadow_clipping, 1), number_text(1.8, 1),
                 number_text(DisplayStretchSettings{}.background_target, 2),
                 number_text(DisplayStretchSettings{}.shadow_clipping, 1)));
    strong_row->addWidget(stronger_button_);
    strong_row->addStretch(1);
    outer->addLayout(strong_row);

    message_ = new SteadyText(this);
    message_->setObjectName(QStringLiteral("display_stretch_message"));
    message_->setTextFormat(Qt::PlainText);
    message_->set_least_lines(2);
    message_->set_most_lines(3);
    outer->addWidget(message_);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(tr("Keeps this display stretch as an icon on the workspace."),
                            ProcessIconHandle::Drops::display_stretch);
    connect(keep_button_, &QToolButton::clicked, this,
            &DisplayStretchWindow::keep_as_icon_requested);
    buttons->addWidget(keep_button_);
    copy_button_ = new QToolButton(this);
    copy_button_->setObjectName(QStringLiteral("display_stretch_copy"));
    copy_button_->setText(tr("Copy To"));
    copy_button_->setPopupMode(QToolButton::InstantPopup);
    copy_button_->setToolTip(tr("Gives this display stretch to every other image window, or to "
                                "one of them: the switch, and automatic with its settings or "
                                "set by hand with its points."));
    auto* copy_menu = new QMenu(copy_button_);
    copy_menu->setObjectName(QStringLiteral("display_stretch_copy_menu"));
    copy_button_->setMenu(copy_menu);
    connect(copy_menu, &QMenu::aboutToShow, this, &DisplayStretchWindow::fill_copy_menu);
    buttons->addWidget(copy_button_);
    buttons->addStretch(1);
    reset_button_ = new QPushButton(tr("Reset"), this);
    reset_button_->setObjectName(QStringLiteral("display_stretch_reset"));
    reset_button_->setToolTip(tr("Automatic with the defaults, on."));
    buttons->addWidget(reset_button_);
    apply_button_ = new QPushButton(tr("Apply to the Image"), this);
    apply_button_->setObjectName(QStringLiteral("display_stretch_apply"));
    apply_button_->setToolTip(tr("Stretches the image as it is shown now, as a step of the "
                                 "history (Auto Stretch for an automatic stretch, Histogram "
                                 "Stretch for one set by hand), and switches the display stretch "
                                 "off, so that the picture stays."));
    set_button_look(*apply_button_, ButtonLook::primary);
    buttons->addWidget(apply_button_);
    const int row_height =
        std::max(apply_button_->sizeHint().height(), keep_button_->sizeHint().height());
    for (QWidget* part : std::initializer_list<QWidget*>{keep_button_, copy_button_, reset_button_,
                                                         apply_button_}) {
        part->setFixedHeight(row_height);
    }
    outer->addLayout(buttons);

    // The controls say what they do in their tooltips; a label says what its field does, and
    // where nothing explains itself the tooltip says what the window does.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("display_stretch_explanation"));
    explanation_->set_fallback(QString::fromStdString(display_stretch_declaration().summary));
    for (QLabel* label : findChildren<QLabel*>()) {
        if (label->buddy() != nullptr) {
            label->installEventFilter(this);
        }
    }

    connect(worker_, &HistogramWorker::ready, this, &DisplayStretchWindow::update_plot);
    connect(on_box_, &QCheckBox::toggled, this, [this](bool on) {
        if (!refreshing_ && target_ != nullptr) {
            target_->view().set_display_stretch(on);
        }
    });
    connect(mode_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (refreshing_ || target_ == nullptr) {
            return;
        }
        if (index == 1) {
            set_choice(by_hand_now());
        } else {
            DisplayStretchChoice choice = target_->view().display_stretch_choice();
            choice.on = true;
            choice.kind = DisplayStretchKind::automatic;
            set_choice(choice);
        }
    });
    connect(together_box_, &QCheckBox::toggled, this, [this](bool together) {
        if (refreshing_ || target_ == nullptr) {
            return;
        }
        DisplayStretchChoice choice = target_->view().display_stretch_choice();
        if (choice.kind == DisplayStretchKind::automatic) {
            choice.automatic.link_channels = together;
        } else if (together) {
            // The values of the channel the fields show become those of all.
            choice.by_hand = {hand_transfers(choice, 3)[edited_channel()]};
        } else {
            choice.by_hand = hand_transfers(choice, 3);
        }
        set_choice(choice);
    });
    connect(channel_box_, &QComboBox::currentIndexChanged, this, [this] {
        if (!refreshing_) {
            refresh();
        }
    });
    const std::array<std::pair<DecimalSpinBox*, Point>, 3> points{{{black_field_, Point::black},
                                                                   {midtone_field_, Point::midtone},
                                                                   {white_field_, Point::white}}};
    for (const auto& [field, point] : points) {
        connect(field, &QDoubleSpinBox::valueChanged, this, [this, point = point](double value) {
            if (refreshing_) {
                return;
            }
            if (point == Point::midtone) {
                // The field holds the midtone itself; set_point takes it as its place.
                const DisplayTransfer transfer = edited_transfer();
                set_point(edited_channel(), point,
                          transfer.black + value * (transfer.white - transfer.black));
            } else {
                set_point(edited_channel(), point, value);
            }
        });
    }
    for (DecimalSpinBox* field : {target_field_, clipping_field_}) {
        connect(field, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!refreshing_) {
                set_automatic(target_field_->value(), clipping_field_->value());
            }
        });
    }
    connect(plot_, &HistogramPlot::handle_moved, this, [this](std::size_t index, double value) {
        set_point(edited_channel(),
                  index == 0   ? Point::black
                  : index == 1 ? Point::midtone
                               : Point::white,
                  value);
    });
    connect(stronger_button_, &QPushButton::clicked, this, &DisplayStretchWindow::use_stronger);
    connect(reset_button_, &QPushButton::clicked, this, &DisplayStretchWindow::reset);
    connect(apply_button_, &QPushButton::clicked, this, [this] { apply_to_image(); });
    refresh();
}

DisplayStretchWindow::~DisplayStretchWindow() {
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
}

DecimalSpinBox* DisplayStretchWindow::point_field(Point point) const {
    switch (point) {
    case Point::black:
        return black_field_;
    case Point::midtone:
        return midtone_field_;
    case Point::white:
        return white_field_;
    }
    return nullptr;
}

ImageWindow* DisplayStretchWindow::target() const noexcept { return target_.data(); }

void DisplayStretchWindow::set_target(ImageWindow* window) {
    if (window == target_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    target_ = window;
    framed_ = nullptr;
    if (window != nullptr) {
        connections_.push_back(connect(&window->view(), &ImageView::view_changed, this,
                                       &DisplayStretchWindow::refresh));
        connections_.push_back(
            connect(&window->session(), &ImageSession::shown_changed, this, [this] {
                update_histogram();
                refresh();
            }));
        connections_.push_back(connect(&window->session(), &ImageSession::busy_changed, this,
                                       &DisplayStretchWindow::refresh));
        connections_.push_back(connect(&window->session(), &ImageSession::history_changed, this,
                                       &DisplayStretchWindow::refresh));
        connections_.push_back(connect(&window->session(), &ImageSession::name_changed, this,
                                       &DisplayStretchWindow::refresh));
    }
    update_histogram();
    refresh();
}

std::size_t DisplayStretchWindow::edited_channel() const {
    if (target_ == nullptr || target_->view().link_channels() ||
        display_channel_count(*target_->session().shown().image) != 3) {
        return 0;
    }
    return static_cast<std::size_t>(std::max(0, channel_box_->currentIndex()));
}

bool DisplayStretchWindow::histogram_pending() const { return worker_->pending(); }

DisplayStretch DisplayStretchWindow::stretch_with(const DisplayStretchChoice& choice) const {
    if (target_ == nullptr) {
        return {};
    }
    DisplayStretchChoice on = choice;
    on.on = true;
    return target_->view().document_display_stretch(on);
}

DisplayStretchChoice DisplayStretchWindow::by_hand_now() const {
    if (target_ == nullptr) {
        return {};
    }
    const DisplayStretchChoice& choice = target_->view().display_stretch_choice();
    if (choice.kind == DisplayStretchKind::by_hand) {
        DisplayStretchChoice on = choice;
        on.on = true;
        return on;
    }
    const std::size_t channels = display_channel_count(*target_->session().document_shown().image);
    return choice_set_by_hand(choice, stretch_with(choice), channels);
}

DisplayTransfer DisplayStretchWindow::edited_transfer() const {
    if (target_ == nullptr) {
        return {};
    }
    const DisplayStretch stretch = stretch_with(target_->view().display_stretch_choice());
    const std::size_t channel = edited_channel();
    return channel < stretch.transfers.size() ? stretch.transfers[channel] : DisplayTransfer{};
}

void DisplayStretchWindow::set_choice(const DisplayStretchChoice& choice) {
    if (target_ != nullptr) {
        message_->clear();
        target_->view().set_display_stretch_choice(choice);
    }
}

void DisplayStretchWindow::set_point(std::size_t channel, Point point, double value) {
    if (target_ == nullptr || !std::isfinite(value)) {
        return;
    }
    DisplayStretchChoice choice = by_hand_now();
    std::vector<DisplayTransfer> transfers = hand_transfers(choice, 3);
    const std::size_t index = choice.by_hand.size() == 1 ? 0 : std::min<std::size_t>(channel, 2);
    DisplayTransfer& transfer = transfers[index];
    // The midtone keeps its value when a point moves; its handle keeps its place between them.
    const double most = std::max(1.0, transfer.white);
    switch (point) {
    case Point::black:
        transfer.black = std::clamp(value, 0.0, transfer.white - point_gap);
        break;
    case Point::white:
        transfer.white = std::clamp(value, transfer.black + point_gap, most);
        break;
    case Point::midtone:
        transfer.midtone = std::clamp((value - transfer.black) / (transfer.white - transfer.black),
                                      least_midtone, most_midtone);
        break;
    }
    if (choice.by_hand.size() == 1) {
        choice.by_hand = {transfers[0]};
    } else {
        choice.by_hand = transfers;
    }
    set_choice(choice);
}

void DisplayStretchWindow::set_automatic(double background_target, double shadow_clipping) {
    if (target_ == nullptr) {
        return;
    }
    DisplayStretchChoice choice = target_->view().display_stretch_choice();
    choice.on = true;
    choice.kind = DisplayStretchKind::automatic;
    choice.automatic.background_target = std::clamp(background_target, least_target, most_target);
    choice.automatic.shadow_clipping = std::clamp(shadow_clipping, least_clipping, most_clipping);
    set_choice(choice);
}

void DisplayStretchWindow::use_stronger() {
    set_automatic(strong_display_stretch.background_target, strong_display_stretch.shadow_clipping);
}

void DisplayStretchWindow::reset() {
    if (target_ == nullptr) {
        return;
    }
    DisplayStretchChoice choice;
    choice.on = true;
    set_choice(choice);
}

void DisplayStretchWindow::copy_to(ImageWindow& window) {
    if (target_ != nullptr && &window != target_.data()) {
        window.view().set_display_stretch_choice(target_->view().display_stretch_choice());
        message_->setText(tr("The display stretch of %1 was copied to %2.")
                              .arg(target_->session().name(), window.session().name()));
    }
}

void DisplayStretchWindow::copy_to_all() {
    if (target_ == nullptr || !windows_) {
        return;
    }
    int copied = 0;
    for (ImageWindow* window : windows_()) {
        if (window != nullptr && window != target_.data()) {
            window->view().set_display_stretch_choice(target_->view().display_stretch_choice());
            ++copied;
        }
    }
    message_->setText(
        tr("The display stretch of %1 was copied to %n other image window(s).", nullptr, copied)
            .arg(target_->session().name()));
}

void DisplayStretchWindow::fill_copy_menu() {
    auto* menu = copy_button_->menu();
    menu->clear();
    const std::vector<ImageWindow*> windows = windows_ ? windows_() : std::vector<ImageWindow*>{};
    QAction* all =
        menu->addAction(tr("All Other Image Windows"), this, &DisplayStretchWindow::copy_to_all);
    all->setObjectName(QStringLiteral("display_stretch_copy_all"));
    menu->addSeparator();
    bool others = false;
    for (ImageWindow* window : windows) {
        if (window == nullptr || window == target_.data()) {
            continue;
        }
        others = true;
        QString name = window->session().name();
        name.replace(QLatin1Char('&'), QStringLiteral("&&"));
        const QPointer<ImageWindow> guarded(window);
        menu->addAction(name, this, [this, guarded] {
            if (guarded != nullptr) {
                copy_to(*guarded);
            }
        });
    }
    all->setEnabled(others && target_ != nullptr);
}

QString DisplayStretchWindow::apply_problem() const {
    if (target_ == nullptr) {
        return tr("No image is active.");
    }
    if (applying_ != nullptr) {
        return tr("The display stretch is being applied.");
    }
    ImageSession& session = target_->session();
    if (session.busy()) {
        return tr("A step runs on the image; wait until it has finished.");
    }
    const Document& document = session.document();
    if (document.layer_count() > 1) {
        return tr("The image has several layers: a step would stretch one of them while the "
                  "picture shows them all. Flatten the image first, or use Histogram Stretch on "
                  "the layer.");
    }
    if (chosen_mask(document) != nullptr) {
        return tr("Processes act on a layer's mask now; choose the layer's pixels in the layers "
                  "panel first.");
    }
    const SelectionView selection = selection_view(document);
    if (selection.weights && selection.enabled) {
        return tr("The image has a selection that is on: the step would stretch only what it "
                  "selects. Switch the selection off first.");
    }
    const DisplayStretch& stretch = target_->view().document_display_stretch();
    QString problem;
    if (!display_stretch_step(stretch, &problem)) {
        return problem;
    }
    if (!stretch.by_hand && !stretch.from_file && session.statistics() != nullptr) {
        // What Auto Stretch refuses in the image itself, whose shown channels it measures.
        const std::span<const ChannelStatistics> statistics = *session.statistics();
        const std::size_t channels = display_channel_count(*session.image());
        for (const ChannelStatistics& channel :
             statistics.first(std::min(statistics.size(), channels))) {
            if (channel.finite_count == 0) {
                continue;
            }
            if (channel.median >= 1.0) {
                return tr("The median of a channel is 1 or more, which Auto Stretch refuses. Bring "
                          "the image to the range 0 to 1 first.");
            }
            if (!stretch.settings.link_channels && channel.median <= 0.0) {
                return tr("The median of a channel is at or below 0, which Auto Stretch refuses "
                          "with the channels stretched apart. Stretch the channels together, or "
                          "raise the channel above 0 first.");
            }
        }
    }
    return {};
}

bool DisplayStretchWindow::apply_to_image() {
    const QString problem = apply_problem();
    if (!problem.isEmpty()) {
        message_->setText(problem);
        return false;
    }
    const std::optional<ParameterSet> parameters =
        display_stretch_step(target_->view().document_display_stretch());
    const Process* process = find_process(parameters->declaration().identifier);
    ImageSession& session = target_->session();
    applying_ = &session;
    connect(&session, &ImageSession::step_finished, this, &DisplayStretchWindow::step_finished,
            Qt::UniqueConnection);
    connect(&session, &ImageSession::step_refused, this, &DisplayStretchWindow::step_refused,
            Qt::UniqueConnection);
    // On the CPU, which gives the picture shown exactly.
    if (!session.apply(this, *process, *parameters, ComputeChoice{})) {
        applying_ = nullptr;
        return false;
    }
    message_->setText(
        tr("Applying %1 to %2.")
            .arg(QString::fromStdString(process->declaration().label), session.name()));
    refresh();
    return true;
}

void DisplayStretchWindow::step_finished(QObject* owner, const StepResult& result) {
    if (owner != this) {
        return;
    }
    ImageSession* session = applying_.data();
    if (session != nullptr) {
        disconnect(session, nullptr, this, nullptr);
        if (target_ != nullptr && &target_->session() == session) {
            // Watched again for the target.
            ImageWindow* window = target_;
            target_ = nullptr;
            set_target(window);
        }
    }
    // The image is now as it was shown. The step, a stretch, has switched the display stretch
    // of the window off, which would brighten it again, and its message says so
    // (display_stretch.h, "Stretches").
    message_->setText(result.message);
    applying_ = nullptr;
    refresh();
}

void DisplayStretchWindow::step_refused(QObject* owner, const QString& reason) {
    if (owner != this) {
        return;
    }
    applying_ = nullptr;
    message_->setText(reason);
    refresh();
}

void DisplayStretchWindow::update_histogram() {
    worker_->set_image(target_ != nullptr ? target_->session().shown().image : nullptr);
    update_plot();
}

void DisplayStretchWindow::update_plot() {
    plot_->set_histogram(target_ != nullptr ? worker_->histogram()
                                            : std::shared_ptr<const SampleHistogram>{});
    const DisplayTransfer transfer = edited_transfer();
    if (target_ == nullptr) {
        plot_->set_curve({});
        plot_->set_handles({});
        return;
    }
    plot_->set_curve([transfer](std::span<const double> xs) {
        std::vector<float> samples(xs.begin(), xs.end());
        std::vector<float> values(samples.size());
        display_values(transfer, samples, values);
        return std::vector<double>(values.begin(), values.end());
    });
    const double most = std::max(1.0, transfer.white);
    std::vector<HistogramPlot::Handle> handles{
        {transfer.black, 0.0, std::max(0.0, transfer.white - point_gap), HistogramPlot::Shade::dark,
         1, tr("Black point: what is at or below it is shown black.")},
        {midtone_position(transfer),
         transfer.black + least_midtone * (transfer.white - transfer.black),
         transfer.black + most_midtone * (transfer.white - transfer.black),
         HistogramPlot::Shade::middle, 2,
         tr("Midtone: what is shown middle grey; it keeps its place between black and white.")},
        {transfer.white, transfer.black + point_gap, most, HistogramPlot::Shade::light, 0,
         tr("White point: what is at or above it is shown white.")}};
    plot_->set_handles(std::move(handles));
    // A new image is framed once around its background: from 0 to a few times the midtone.
    const void* image = target_->session().shown().image.get();
    if (image != framed_ && plot_->has_counts()) {
        framed_ = image;
        const double high = std::clamp(4.0 * midtone_position(transfer), 0.02, 1.0);
        if (high >= 1.0) {
            plot_->show_whole();
        } else {
            plot_->set_view(0.0, high);
        }
    }
}

void DisplayStretchWindow::refresh() {
    refreshing_ = true;
    const bool has_target = target_ != nullptr;
    if (!has_target) {
        target_label_->setText(tr("Activate an image to adjust its display stretch."));
        state_label_->clear();
    } else {
        target_label_->setText(tr("Display stretch of %1").arg(target_->session().name()));
    }
    for (QWidget* part : std::initializer_list<QWidget*>{
             on_box_, mode_box_, plot_, together_box_, black_field_, midtone_field_, white_field_,
             target_field_, clipping_field_, stronger_button_, reset_button_, keep_button_,
             copy_button_}) {
        part->setEnabled(has_target);
    }
    if (has_target) {
        const ImageView& view = target_->view();
        const DisplayStretchChoice& choice = view.display_stretch_choice();
        const DisplayStretch shown = view.document_display_stretch();
        const bool colour = display_channel_count(*target_->session().shown().image) == 3;
        on_box_->setChecked(choice.on);
        mode_box_->setCurrentIndex(choice.kind == DisplayStretchKind::by_hand ? 1 : 0);
        together_box_->setChecked(choice.linked());
        together_box_->setEnabled(colour);
        channel_box_->setEnabled(colour && !choice.linked());
        target_field_->setValue(choice.automatic.background_target);
        clipping_field_->setValue(choice.automatic.shadow_clipping);
        const bool automatic = choice.kind == DisplayStretchKind::automatic;
        const DisplayTransfer transfer = edited_transfer();
        black_field_->setMaximum(std::max(1.0, transfer.white));
        white_field_->setMaximum(std::max(1.0, transfer.white));
        black_field_->setValue(transfer.black);
        midtone_field_->setValue(transfer.midtone);
        white_field_->setValue(transfer.white);
        QString state;
        if (!choice.on) {
            state = tr("Off: the image is shown as it is.");
        } else if (!automatic) {
            state = tr("Set by hand: stays as set while the image changes.");
        } else if (shown.from_file) {
            state = tr("Automatic, from the display function of the file while the image is as "
                       "the file holds it.");
        } else if (shown.transfers.empty()) {
            state = tr("Automatic: this image needs no brightening.");
        } else {
            state = tr("Automatic: follows the image; the points show what it gives now.");
        }
        state_label_->setText(state);
    } else {
        channel_box_->setEnabled(false);
    }
    const QString problem = apply_problem();
    apply_button_->setEnabled(problem.isEmpty());
    apply_button_->setToolTip(
        problem.isEmpty()
            ? tr("Stretches the image as it is shown now, as a step of the history (Auto "
                 "Stretch for an automatic stretch, Histogram Stretch for one set by hand), and "
                 "switches the display stretch off, so that the picture stays.")
            : problem);
    update_plot();
    refreshing_ = false;
}

bool DisplayStretchWindow::eventFilter(QObject* watched, QEvent* event) {
    if (const auto* label = qobject_cast<QLabel*>(watched);
        label != nullptr && label->buddy() != nullptr) {
        if (event->type() == QEvent::Enter) {
            explanation_->set_text(label->buddy()->toolTip());
        } else if (event->type() == QEvent::Leave) {
            explanation_->set_text(QString());
        }
    }
    return QWidget::eventFilter(watched, event);
}

// --- Icons --------------------------------------------------------------------------------------

const IconCommand& DisplayStretchWindow::icon_command() const {
    return *find_icon_command("display_stretch");
}

ProcessIcon DisplayStretchWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    if (target_ != nullptr) {
        DisplayStretchChoice choice = target_->view().display_stretch_choice();
        if (choice.kind == DisplayStretchKind::by_hand) {
            choice = by_hand_now();
        }
        kept.parameters = display_stretch_parameters(choice);
    }
    return kept;
}

bool DisplayStretchWindow::load_icon(const ProcessIcon& icon, IconMissing& /*missing*/) {
    if (icon.command != &icon_command()) {
        return false;
    }
    if (target_ == nullptr) {
        message_->setText(tr("Activate an image to give it the display stretch of an icon."));
        return true;
    }
    set_display_stretch_from_icon(*target_, icon);
    return true;
}

} // namespace starbench::app
