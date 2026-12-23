// SPDX-License-Identifier: GPL-3.0-or-later

#include "stretch_editor.h"

#include "background.h"
#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"
#include "spacing.h"
#include "style.h"

#include <starbench/selection_curve.h>
#include <starbench/stretch_curve.h>

#include <QAction>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <span>
#include <string_view>
#include <variant>

namespace starbench::app {

namespace {

constexpr const char* context = "starbench::app::StretchEditor";

QString translated(const char* text) { return QCoreApplication::translate(context, text); }

} // namespace

/// How a process's parameters map to the handles of the plot, and its curve.
struct StretchEditor::Binding {
    struct HandleSpec {
        /// The explanation of the handle (translated through context).
        const char* help;
        HistogramPlot::Shade shade;
        int priority;
        /// The parameter whose value is the handle's position, or null where the position is
        /// computed (the midtone). A handle of a parameter that the values do not use
        /// (ParameterDeclaration::used_when) is not shown.
        const char* parameter;
    };

    std::string_view process;
    std::vector<HandleSpec> handles;
    /// The positions of the handles, one per handle.
    std::vector<double> (*positions)(const ParameterSet& parameters);
    /// The positions each handle may take.
    std::pair<double, double> (*range)(const ParameterSet& parameters, std::size_t handle);
    /// The parameters for a handle moved to the value (within its range).
    std::vector<StretchEdit> (*edits)(const ParameterSet& parameters, std::size_t handle,
                                      double value);
    /// The curve the process applies to a sample.
    std::vector<double> (*curve)(const ParameterSet& parameters, std::span<const double> xs);
    /// The points at and beyond which the curve clips, or nothing for a curve that clips nothing.
    std::optional<ClipPoints> (*clip_points)(const ParameterSet& parameters);
    /// The parameter a click on the plot sets, or null where a click sets nothing.
    const char* (*click_parameter)(const ParameterSet& parameters);
    /// Whether the symmetry point can be taken from the peak of the histogram ("Peak").
    bool peak;
    /// Whether the form shows a fine adjustment (fine_adjustment.h) below the rows.
    bool fine_adjustment;
    /// For a selection made from a range of values: the values of the image whose histogram is
    /// shown, and a text that differs between parameter sets that give other values; null for a
    /// stretch, whose histogram is that of the image.
    Image (*values)(const Image& image, const ParameterSet& parameters);
    std::string (*values_key)(const ParameterSet& parameters);
    /// Whether the black point and strength can be found from the image (arcsinh_stretch).
    bool finds_settings = false;
    /// The switch of the earlier way of giving each channel its own points, while which the
    /// single channels' stretches are not used (channels_apart of midtone_stretch); null for
    /// none.
    const char* former = nullptr;
};

namespace {

using Binding = StretchEditor::Binding;
using Shade = HistogramPlot::Shade;
using ClipPoints = StretchEditor::ClipPoints;

/// The smallest gap between the black and the white point: the resolution of the black point,
/// seven decimals.
constexpr double point_gap = 1e-7;

// midtone_stretch: black point, midtone, white point. The midtone m is defined on the range from
// black b to white w (midtone_transfer.h): the sample that becomes middle grey is b + m (w - b),
// where its handle sits; it moves with the other two while m stays.
const Binding midtone_binding{
    "midtone_stretch",
    {{QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Black point: everything at or below it becomes black. Drag it to just "
                        "below the foot of the histogram's peak, not into it."),
      Shade::dark, 1, "black_point"},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Midtone: the brightness that becomes middle grey. Drag it left to "
                        "brighten; it keeps its place between black and white when they move."),
      Shade::middle, 2, nullptr},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "White point: everything at or above it becomes white."),
      Shade::light, 0, "white_point"}},
    [](const ParameterSet& parameters) {
        const double black = parameters.real("black_point");
        const double white = parameters.real("white_point");
        return std::vector<double>{black, black + parameters.real("midtone") * (white - black),
                                   white};
    },
    [](const ParameterSet& parameters, std::size_t handle) {
        const double black = parameters.real("black_point");
        const double white = parameters.real("white_point");
        switch (handle) {
        case 0:
            return std::pair{0.0, std::max(0.0, white - point_gap)};
        case 1:
            return std::pair{black + 0.0001 * (white - black), black + 0.9999 * (white - black)};
        default:
            return std::pair{std::min(1.0, black + point_gap), 1.0};
        }
    },
    [](const ParameterSet& parameters, std::size_t handle, double value) {
        if (handle == 1) {
            const double black = parameters.real("black_point");
            const double white = parameters.real("white_point");
            return std::vector<StretchEdit>{{"midtone", (value - black) / (white - black)}};
        }
        return std::vector<StretchEdit>{{handle == 0 ? "black_point" : "white_point", value}};
    },
    [](const ParameterSet& parameters, std::span<const double> xs) {
        return midtone_stretch_values(parameters, xs);
    },
    [](const ParameterSet& parameters) -> std::optional<ClipPoints> {
        return ClipPoints{parameters.real("black_point"), parameters.real("white_point")};
    },
    [](const ParameterSet& /*parameters*/) -> const char* { return nullptr; },
    false,
    false,
    nullptr,
    nullptr,
    false,
    "channels_apart",
};

/// Whether a parameter set of generalised_hyperbolic_stretch chooses the linear curve.
bool linear_curve(const ParameterSet& parameters) { return parameters.choice("curve") == "linear"; }

// generalised_hyperbolic_stretch: shadow protection, symmetry point, highlight protection, in
// this order on the plot, each between its neighbours, for the curves; the black point for the
// linear curve.
const Binding hyperbolic_binding{
    "generalised_hyperbolic_stretch",
    {{QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Shadow protection: below it the curve is a straight line, so that the "
                        "darkest parts are not pressed into black. At most the symmetry point."),
      Shade::dark, 1, "shadow_protection"},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Symmetry point: where the stretch adds the most contrast. Drag it to "
                        "just above the peak of the sky background, or click there."),
      Shade::middle, 2, "symmetry_point"},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Highlight protection: above it the curve is a straight line, so that "
                        "stars keep their size. At least the symmetry point."),
      Shade::light, 0, "highlight_protection"},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Black point: everything at or below it becomes black. Drag it to just "
                        "below the foot of the histogram's peak, or click there."),
      Shade::dark, 3, "black_point"}},
    [](const ParameterSet& parameters) {
        return std::vector<double>{
            parameters.real("shadow_protection"), parameters.real("symmetry_point"),
            parameters.real("highlight_protection"), parameters.real("black_point")};
    },
    [](const ParameterSet& parameters, std::size_t handle) {
        const double low = parameters.real("shadow_protection");
        const double symmetry = parameters.real("symmetry_point");
        const double high = parameters.real("highlight_protection");
        switch (handle) {
        case 0:
            return std::pair{0.0, symmetry};
        case 1:
            return std::pair{low, high};
        case 2:
            return std::pair{symmetry, 1.0};
        default: {
            const auto* black = parameters.declaration().find_parameter("black_point");
            return std::pair{0.0, std::get<RealParameter>(black->kind).maximum};
        }
        }
    },
    [](const ParameterSet& /*parameters*/, std::size_t handle, double value) {
        static constexpr std::array<const char*, 4> names{"shadow_protection", "symmetry_point",
                                                          "highlight_protection", "black_point"};
        return std::vector<StretchEdit>{{names[handle], value}};
    },
    [](const ParameterSet& parameters, std::span<const double> xs) {
        return hyperbolic_stretch_values(parameters, xs);
    },
    [](const ParameterSet& parameters) -> std::optional<ClipPoints> {
        if (!linear_curve(parameters)) {
            return std::nullopt;
        }
        // Only to black: samples up to 1 stay below white, those above it stay above.
        return ClipPoints{parameters.real("black_point"), std::nullopt};
    },
    [](const ParameterSet& parameters) -> const char* {
        return linear_curve(parameters) ? "black_point" : "symmetry_point";
    },
    true,
    true,
    nullptr,
    nullptr,
    false,
};

// brightness_selection (Range Selection): the lower and the upper limit over the histogram of
// the values they apply to, the weights as the curve.
const Binding range_binding{
    "brightness_selection",
    {{QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Lower limit: pixels with at least this value are selected. Drag it to "
                        "just above the peak of the sky background to select the object."),
      Shade::dark, 1, "lower"},
     {QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Upper limit: pixels with at most this value are selected. Drag it left "
                        "to leave out the brightest parts, such as star cores."),
      Shade::light, 0, "upper"}},
    [](const ParameterSet& parameters) {
        return std::vector<double>{parameters.real("lower"), parameters.real("upper")};
    },
    [](const ParameterSet& parameters, std::size_t handle) {
        return handle == 0 ? std::pair{0.0, parameters.real("upper")}
                           : std::pair{parameters.real("lower"), 1.0};
    },
    [](const ParameterSet& /*parameters*/, std::size_t handle, double value) {
        return std::vector<StretchEdit>{{handle == 0 ? "lower" : "upper", value}};
    },
    [](const ParameterSet& parameters, std::span<const double> xs) {
        return range_selection_weights(parameters, xs);
    },
    [](const ParameterSet& /*parameters*/) -> std::optional<ClipPoints> { return std::nullopt; },
    [](const ParameterSet& /*parameters*/) -> const char* { return nullptr; },
    false,
    false,
    [](const Image& image, const ParameterSet& parameters) {
        return range_selection_values(image, parameters);
    },
    [](const ParameterSet& parameters) {
        return parameters.choice("source") + " " + parameters.choice("brightness");
    },
    false,
};

// arcsinh_stretch: the black point; the curve of each channel, which the colour mode applies to
// the brightness.
const Binding arcsinh_binding{
    "arcsinh_stretch",
    {{QT_TRANSLATE_NOOP("starbench::app::StretchEditor",
                        "Black point: everything at or below it becomes black. Drag it to just "
                        "below the foot of the histogram's peak, or click there."),
      Shade::dark, 1, "black_point"}},
    [](const ParameterSet& parameters) {
        return std::vector<double>{parameters.real("black_point")};
    },
    [](const ParameterSet& parameters, std::size_t /*handle*/) {
        const auto* black = parameters.declaration().find_parameter("black_point");
        return std::pair{0.0, std::get<RealParameter>(black->kind).maximum};
    },
    [](const ParameterSet& /*parameters*/, std::size_t /*handle*/, double value) {
        return std::vector<StretchEdit>{{"black_point", value}};
    },
    [](const ParameterSet& parameters, std::span<const double> xs) {
        return arcsinh_stretch_values(parameters, xs);
    },
    [](const ParameterSet& parameters) -> std::optional<ClipPoints> {
        return ClipPoints{parameters.real("black_point"), 1.0};
    },
    [](const ParameterSet& parameters) -> const char* {
        return parameters.choice("black_point_from") == "given" ? "black_point" : nullptr;
    },
    false,
    false,
    nullptr,
    nullptr,
    true,
};

// No handles. The curve and its end points depend on the input (update_curve).
const Binding balanced_binding{
    "balanced_stretch",
    {},
    [](const ParameterSet&) { return std::vector<double>{}; },
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    [](const ParameterSet&) -> const char* { return nullptr; },
    false,
    false,
    nullptr,
    nullptr,
};

const Binding* binding_for(std::string_view process) {
    for (const Binding* binding : {&midtone_binding, &hyperbolic_binding, &range_binding,
                                   &arcsinh_binding, &balanced_binding}) {
        if (binding->process == process) {
            return binding;
        }
    }
    return nullptr;
}

/// A tool button of the row below the plot.
QToolButton* tool_button(QWidget* parent, const QString& name, const QString& text,
                         bool checkable) {
    auto* button = new QToolButton(parent);
    button->setObjectName(name);
    button->setText(text);
    button->setCheckable(checkable);
    return button;
}

QString number_text(double value) { return number_locale().toString(value, 'g', 4); }

/// A value found from the image, with at most the decimals of its parameter.
QString found_text(double value, int decimals) {
    QString text = number_locale().toString(value, 'f', decimals);
    // Trailing zeros say nothing about a value found.
    const QChar point = number_locale().decimalPoint().front();
    if (text.contains(point)) {
        while (text.endsWith(QLatin1Char('0'))) {
            text.chop(1);
        }
        if (text.endsWith(point)) {
            text.chop(1);
        }
    }
    return text;
}

/// The texts of the line of the settings found, at their longest.
QStringList found_texts() {
    const QString black = number_locale().toString(0.1234567, 'f', 7);
    const QString strength = number_locale().toString(12345.678, 'f', 3);
    return {
        StretchEditor::tr("Finding the settings in the image..."),
        StretchEditor::tr("Found in the image: black point %1, strength %2.").arg(black, strength),
        StretchEditor::tr("Found in the image: black point %1.").arg(black)};
}

/// The targets in the order of their buttons.
constexpr std::array<StretchTarget, 4> all_targets{StretchTarget::all, StretchTarget::red,
                                                   StretchTarget::green, StretchTarget::blue};

/// The text of a target's button, its full name and the name of its object.
struct TargetNames {
    QString short_text;
    QString full;
    QString object;
};

TargetNames target_names(StretchTarget target) {
    switch (target) {
    case StretchTarget::red:
        return {StretchEditor::tr("R"), StretchEditor::tr("Red channel"),
                QStringLiteral("target_red")};
    case StretchTarget::green:
        return {StretchEditor::tr("G"), StretchEditor::tr("Green channel"),
                QStringLiteral("target_green")};
    case StretchTarget::blue:
        return {StretchEditor::tr("B"), StretchEditor::tr("Blue channel"),
                QStringLiteral("target_blue")};
    case StretchTarget::all:
        break;
    }
    return {StretchEditor::tr("RGB"), StretchEditor::tr("RGB, every channel alike"),
            QStringLiteral("target_all")};
}

/// The line about the stretches of single channels that the image does not take.
QString kept_text(const QStringList& targets) {
    return StretchEditor::tr("Kept, not applied to this image: the stretches of %1.")
        .arg(targets.join(QStringLiteral(", ")));
}

/// The texts of the clipped samples at their longest: the counts of an image of a billion
/// samples.
QStringList clipping_texts() {
    const QString most = number_locale().toString(static_cast<qlonglong>(999999999));
    const QString all = number_locale().toString(100.0, 'f', 2);
    return {StretchEditor::tr("Clipped: no histogram yet"),
            StretchEditor::tr("Clipped to black: %1 (%2 %)").arg(most, all),
            StretchEditor::tr("Clipped to black: %1 (%2 %), to white: %3 (%4 %)")
                .arg(most, all, most, all)};
}

/// The image as the stretches before the target leave it (chain: StretchEditor::
/// earlier_stretches). The single channels' stretches (single_channels: the target is that of
/// all channels) go through each channel's own curve alone, as the process gives them, without
/// the stretch of all channels at its defaults, which would clip (Histogram Stretch); the stretch
/// of all channels (the inverse of the hyperbolic stretch) goes through the process with the
/// single channels' at their defaults, which it skips. An image the process refuses (one in data
/// numbers) stays as it is; a single pixel (single_pixel: the marker's) is never refused, as
/// the process decides that on the whole image and one pixel above 1 would look like one.
void apply_earlier_stretches(Image& image, const ParameterSet& chain, const Process& process,
                             bool single_channels, bool single_pixel) {
    if (!single_channels) {
        ExecutionContext run;
        run.composite = single_pixel;
        Image stretched = image;
        try {
            process.apply(stretched, chain, run);
            image = std::move(stretched);
        } catch (const std::exception&) {
            // As it is.
        }
        return;
    }
    const std::size_t channels = image.channels();
    const bool midtone = process.declaration().identifier == "midtone_stretch";
    for (std::size_t c = 0; c < std::min<std::size_t>(channels, 3); ++c) {
        const StretchTarget target = all_targets.at(c + 1);
        if (!stretch_target_applied(chain, target, channels)) {
            continue;
        }
        const auto plane = image.plane(c);
        const std::vector<double> xs(plane.begin(), plane.end());
        try {
            const std::vector<double> values = midtone
                                                   ? midtone_stretch_values(chain, xs, target)
                                                   : hyperbolic_stretch_values(chain, xs, target);
            std::transform(values.begin(), values.end(), plane.begin(),
                           [](double value) { return static_cast<float>(value); });
        } catch (const std::exception&) {
            // Settings the process refuses: the channel as it is.
        }
    }
}

} // namespace

bool StretchEditor::has_editor(std::string_view process) { return binding_for(process) != nullptr; }

bool StretchEditor::has_fine_adjustment(std::string_view process) {
    const Binding* binding = binding_for(process);
    return binding != nullptr && binding->fine_adjustment;
}

StretchEditor* StretchEditor::create(const ProcessDeclaration& declaration, QWidget* parent) {
    const Binding* binding = binding_for(declaration.identifier);
    return binding == nullptr ? nullptr : new StretchEditor(declaration, *binding, parent);
}

StretchEditor::StretchEditor(const ProcessDeclaration& declaration, const Binding& binding,
                             QWidget* parent)
    : QWidget(parent), declaration_(declaration), binding_(binding), parameters_(declaration),
      target_names_(stretch_target_parameters(declaration.identifier)) {
    const QString identifier = to_qstring(declaration.identifier);
    setObjectName(identifier + QStringLiteral("_stretch"));

    worker_ = new HistogramWorker(0, 0.0, 1.0, this);
    connect(worker_, &HistogramWorker::ready, this, &StretchEditor::histogram_ready);

    plot_ = new HistogramPlot(this);
    plot_->setObjectName(identifier + QStringLiteral("_histogram"));
    result_ = new HistogramPlot(this);
    result_->setObjectName(identifier + QStringLiteral("_result"));
    result_->set_compact(true);

    whole_ = tool_button(this, QStringLiteral("whole_range"), tr("Whole range"), true);
    whole_->setToolTip(tr("Shows the whole range of brightness, or the part zoomed into."));
    logarithmic_ = tool_button(this, QStringLiteral("logarithmic"), tr("Log"), true);
    logarithmic_->setToolTip(tr("Counts on a logarithmic scale."));
    marker_button_ = tool_button(this, QStringLiteral("pointer"), tr("Pointer"), true);
    marker_button_->setToolTip(
        binding_.values != nullptr
            ? tr("Marks the value of the pixel under the pointer in the image window.")
            : tr("Marks the samples of the pixel under the pointer in the image window."));
    if (binding_.peak) {
        peak_ = tool_button(this, QStringLiteral("peak"), tr("Peak"), false);
        peak_->setToolTip(tr("Sets the symmetry point to the peak of the histogram."));
        peak_->setEnabled(false);
        connect(peak_, &QToolButton::clicked, this, &StretchEditor::take_peak);
    }
    if (binding_.finds_settings) {
        find_black_ =
            tool_button(this, QStringLiteral("find_black_point"), tr("Black point"), false);
        find_black_->setToolTip(tr("Finds the black point in the sky background of the image "
                                   "and fills it in."));
        find_strength_ = tool_button(this, QStringLiteral("find_strength"), tr("Strength"), false);
        find_strength_->setToolTip(tr("Finds the strength that brings the background to "
                                      "Background target and fills it in."));
        connect(find_black_, &QToolButton::clicked, this, [this] {
            ParameterSet asked = parameters_;
            asked.set("black_point_from", std::string("sky"));
            asked.set("strength_from", std::string("given"));
            find(asked, true);
        });
        connect(find_strength_, &QToolButton::clicked, this, [this] {
            ParameterSet asked = parameters_;
            asked.set("strength_from", std::string("background"));
            find(asked, true);
        });
        found_label_ = new SteadyText(this);
        found_label_->setObjectName(QStringLiteral("found_settings"));
        found_label_->setTextFormat(Qt::PlainText);
        found_label_->set_possible_texts(found_texts());
        // One line, shown only while it has something to say, so that the editor keeps the
        // least height of the other stretches; a longer message is whole in the tooltip.
        found_label_->set_most_lines(1);
        found_label_->hide();
    }
    // The range takes what room is left; it is cut rather than widen the window, and whole in
    // its tooltip.
    range_ = new ElidedLabel(this);
    range_->setObjectName(QStringLiteral("range"));
    // The clipped samples keep the room of their longest text, so that the window keeps its
    // width and height while the counts change.
    clipping_label_ = new SteadyText(this);
    clipping_label_->setObjectName(QStringLiteral("clipping"));
    clipping_label_->setTextFormat(Qt::PlainText);
    clipping_label_->set_possible_texts(clipping_texts());
    clipping_label_->hide();
    for (QLabel* label : std::initializer_list<QLabel*>{range_, clipping_label_, found_label_}) {
        if (label == nullptr) {
            continue;
        }
        QPalette colours = label->palette();
        colours.setColor(QPalette::WindowText, secondary_text_colour());
        label->setPalette(colours);
    }

    // The targets and their reset lead the row of the view's buttons, so that they take no line
    // of their own and the editor keeps the least height it has without them.
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    if (has_targets()) {
        build_target_row();
        row->addWidget(target_row_);
    }
    row->addWidget(whole_);
    row->addWidget(logarithmic_);
    row->addWidget(marker_button_);
    if (peak_ != nullptr) {
        row->addWidget(peak_);
    }
    if (find_black_ != nullptr) {
        row->addWidget(find_black_);
        row->addWidget(find_strength_);
    }
    row->addWidget(range_, 1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing::tight);
    layout->addWidget(plot_, 4);
    layout->addWidget(result_, 1);
    layout->addSpacing(spacing::related - spacing::tight);
    if (has_targets()) {
        layout->addWidget(kept_note_);
    }
    layout->addLayout(row);
    layout->addWidget(clipping_label_);
    if (found_label_ != nullptr) {
        layout->addWidget(found_label_);
    }

    connect(plot_, &HistogramPlot::handle_moved, this, &StretchEditor::handle_moved);
    connect(plot_, &HistogramPlot::clicked, this, &StretchEditor::plot_clicked);
    if (binding_.finds_settings) {
        plot_->setToolTip(tr("Click to set the black point to the brightness there; drag the "
                             "triangle to move it, drag the plot to move the range shown, the "
                             "wheel zooms."));
    } else if (binding_.click_parameter(parameters_) != nullptr) {
        plot_->setToolTip(tr("Click to set the symmetry point (with the linear curve, the black "
                             "point) to the brightness there; drag a triangle to move it, drag "
                             "the plot to move the range shown, the wheel zooms."));
    }
    connect(plot_, &HistogramPlot::handle_hovered, this, &StretchEditor::help_requested);
    connect(plot_, &HistogramPlot::view_changed, this, [this] {
        view_settled_ = true;
        const QSignalBlocker blocker(whole_);
        whole_->setChecked(plot_->whole_shown());
        update_texts();
    });
    connect(whole_, &QToolButton::toggled, this, [this](bool whole) {
        if (whole) {
            zoomed_ = {plot_->view_low(), plot_->view_high()};
            plot_->show_whole();
        } else if (zoomed_.first == 0.0 && zoomed_.second == 1.0) {
            fit_view();
        } else {
            plot_->set_view(zoomed_.first, zoomed_.second);
        }
        const QSignalBlocker blocker(whole_);
        whole_->setChecked(plot_->whole_shown());
    });
    connect(logarithmic_, &QToolButton::toggled, this, [this](bool on) {
        plot_->set_logarithmic(on);
        result_->set_logarithmic(on);
    });
    connect(marker_button_, &QToolButton::toggled, this, &StretchEditor::update_marker);

    whole_->setChecked(true);
    show_parameters(parameters_);
}

StretchEditor::~StretchEditor() {
    if (balance_cancel_) {
        balance_cancel_->store(true);
    }
    // The parts are destroyed after the members; what they signal on the way must not reach the
    // editor any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

std::vector<std::pair<QWidget*, QString>> StretchEditor::help_texts() const {
    const QString plot_help =
        &binding_ == &balanced_binding
            ? tr("The curve shows how the stretch maps the brightness of each channel. "
                 "Use the wheel to zoom and drag to move along the histogram.")
        : binding_.finds_settings
            ? tr("Histogram: how many samples have each brightness, under the curve. A click "
                 "sets the black point there; drag the triangle; the wheel zooms, a drag moves "
                 "the range. Ctrl+Left and Ctrl+Right choose the triangle, the arrow keys move it "
                 "(with Shift finely), + and - zoom.")
        : binding_.click_parameter(parameters_) != nullptr
            ? tr("Histogram: how many samples have each brightness, under the curve. A click "
                 "sets the symmetry point there (with the linear curve the black point); drag the "
                 "triangles; the wheel zooms, a drag moves the range. Ctrl+Left and Ctrl+Right "
                 "choose a triangle, the arrow keys move it (with Shift finely), + and - zoom.")
            : tr("Histogram: how many samples have each brightness, the channels of a colour "
                 "image in their colours, with the curve of the stretch over it. Drag the "
                 "triangles below it; the wheel zooms, a drag moves the range shown. With the "
                 "keyboard: Ctrl+Left and Ctrl+Right choose a triangle, the arrow keys move it "
                 "(with Shift in fine steps), + and - zoom.");
    if (binding_.values != nullptr) {
        return {
            {plot_, tr("Histogram: how many pixels have each value that the limits apply to, as "
                       "Select by and Measured on choose it, with the weights of the selection "
                       "over it. Drag the triangles below it; the wheel zooms, a drag moves the "
                       "range shown. Ctrl+Left and Ctrl+Right choose a triangle, the arrow keys "
                       "move it (with Shift finely), + and - zoom.")},
            {result_, tr("Weights: how many pixels get each weight before the blur, from the "
                         "histogram above through the curve: at the right the selected ones, at "
                         "the left the protected ones.")},
            {whole_, tr("Whole range: shows the whole range of values from 0 to 1; off, the part "
                        "zoomed into.")},
            {logarithmic_, tr("Log: counts on a logarithmic scale, so that a few pixels show "
                              "beside the many of the background.")},
            {marker_button_, tr("Pointer: marks the value of the pixel under the pointer in the "
                                "image window, so that a limit can be set just below or above "
                                "it.")},
            {range_, tr("The range of values shown.")},
        };
    }
    std::vector<std::pair<QWidget*, QString>> texts{
        {plot_, plot_help},
        {result_, tr("Result: the histogram the image will have, computed from the histogram "
                     "above through the curve.")},
        {whole_, tr("Whole range: shows the whole range of brightness from black to white; off, "
                    "the part zoomed into.")},
        {logarithmic_, tr("Log: counts on a logarithmic scale, so that the few samples of faint "
                          "nebulae and stars show beside the peak of the background.")},
        {marker_button_, tr("Pointer: marks the samples of the pixel under the pointer in the "
                            "image window, a line per channel.")},
        {range_, tr("The range of brightness shown.")},
        {clipping_label_, tr("Clipped: how many samples lie at or below the black point and at or "
                             "above the white point, counted over all channels, from the "
                             "histogram.")},
    };
    if (has_targets()) {
        texts.emplace_back(target_row_,
                           tr("Targets: the stretch of every channel alike (RGB) or of the red, "
                              "green or blue channel alone (R, G, B), which acts before it. The "
                              "plot and the settings are those of the target chosen; the changed "
                              "stretches of the others are drawn pale. Underlined: changed."));
        for (QToolButton* button : target_buttons_) {
            texts.emplace_back(button, tr("Targets: the stretch of every channel alike (RGB) or "
                                          "of the red, green or blue channel alone (R, G, B), "
                                          "which acts before it. The plot and the settings are "
                                          "those of the target chosen; the changed stretches of "
                                          "the others are drawn pale. Underlined: changed."));
        }
        texts.emplace_back(reset_target_, tr("Reset: sets the stretch of the target chosen back "
                                             "to its defaults. Its menu: Reset Stretch, the "
                                             "same, and Reset All Stretches, every target's; the "
                                             "other settings stay."));
        texts.emplace_back(kept_note_, tr("The stretches of single channels that this image, "
                                          "which has no colour channels, does not take: they "
                                          "are kept with the settings but not applied."));
    }
    if (peak_ != nullptr) {
        texts.emplace_back(peak_, tr("Peak: sets the symmetry point to the brightness of the "
                                     "histogram's highest peak, usually the sky background. "
                                     "Move it a little to the right from there."));
    }
    if (find_black_ != nullptr) {
        texts.emplace_back(find_black_,
                           tr("Black point: finds the black point Shadow clipping noise widths "
                              "below the sky background and fills it in as a given value."));
        texts.emplace_back(find_strength_,
                           tr("Strength: finds the strength that brings the median brightness "
                              "to Background target and fills it in as a given value."));
        texts.emplace_back(found_label_, tr("What was found in the image: the settings the "
                                            "process finds when it runs with these values."));
    }
    return texts;
}

void StretchEditor::show_parameters(const ParameterSet& parameters) {
    parameters_ = parameters;
    update_targets();
    update_found();
    if (has_targets() && binding_.values == nullptr && earlier_stretches() != input_chain_) {
        request_input();
    }
    update_curve();
    const bool clips = points_.has_value() || &binding_ == &balanced_binding;
    if (clips != !clipping_label_->isHidden()) {
        clipping_label_->setVisible(clips);
        emit layout_changed();
    }
    if (peak_ != nullptr) {
        peak_->setEnabled(worker_->histogram() != nullptr && used("symmetry_point"));
    }
    update_handles();
    if (binding_.values != nullptr && image_ && binding_.values_key(parameters_) != values_key_) {
        request_histogram();
    }
    update_result();
    update_texts();
}

void StretchEditor::update_curve() {
    if (&binding_ == &balanced_binding) {
        points_.reset();
        curve_ = {};
        if (balance_) {
            const auto curve = balanced_stretch_curve(*balance_, parameters_);
            points_ = ClipPoints{curve.black, curve.white};
            curve_ = [curve](std::span<const double> xs) { return curve.values(xs); };
        }
    } else {
        const ParameterSet copy = drawn_parameters();
        points_ = binding_.clip_points(copy);
        curve_ = [copy, curve = binding_.curve](std::span<const double> xs) {
            return curve(copy, xs);
        };
    }
    plot_->set_curve(curve_);
}

bool StretchEditor::used(const char* parameter) const {
    const ParameterDeclaration* declaration = declaration_.find_parameter(parameter);
    return declaration == nullptr || parameter_used(*declaration, target_values(target_));
}

double StretchEditor::within_neighbours(const std::string& parameter, double value) const {
    // The handles are those of the target edited; a parameter of another target has none.
    if (target_of(parameter).value_or(target_) != target_) {
        return value;
    }
    const std::string all = all_channels_parameter(parameter);
    for (const std::size_t spec : shown_) {
        const char* name = binding_.handles[spec].parameter;
        if (name != nullptr && all == name) {
            const auto [low, high] = binding_.range(target_values(target_), spec);
            return std::clamp(value, low, std::max(low, high));
        }
    }
    return value;
}

void StretchEditor::update_handles() {
    const ParameterSet values = target_values(target_);
    const auto positions = binding_.positions(values);
    std::vector<HistogramPlot::Handle> handles;
    std::vector<std::size_t> shown;
    for (std::size_t i = 0; i < binding_.handles.size(); ++i) {
        const auto& spec = binding_.handles[i];
        if (spec.parameter != nullptr && !used(spec.parameter)) {
            continue;
        }
        const auto [low, high] = binding_.range(values, i);
        handles.push_back(HistogramPlot::Handle{positions[i], low, std::max(low, high), spec.shade,
                                                spec.priority, translated(spec.help)});
        shown.push_back(i);
    }
    if (shown != shown_) {
        // Other handles: none is chosen with the keyboard any more.
        plot_->set_current_handle(std::nullopt);
        shown_ = std::move(shown);
    }
    plot_->set_handles(std::move(handles));
}

void StretchEditor::set_image(std::shared_ptr<const Image> image, bool composite) {
    if (binding_.values == nullptr) {
        const bool other = image != image_ || composite != composite_;
        composite_ = composite;
        image_ = image;
        if (has_targets()) {
            if (other) {
                update_targets();
                input_chain_.reset();
                request_input();
                show_parameters(parameters_);
            }
            return;
        }
        if (&binding_ == &balanced_binding && other) {
            // The new measurement must never be shown against the previous histogram.
            worker_->set_image(nullptr);
            measure_balance();
        }
        worker_->set_image(std::move(image));
        if (binding_.finds_settings && other) {
            // Found for another image.
            found_.reset();
            found_key_.reset();
            ++find_generation_;
            finding_ = false;
            filling_ = false;
            show_parameters(parameters_);
        }
        return;
    }
    if (image == image_) {
        return;
    }
    image_ = std::move(image);
    request_histogram();
}

void StretchEditor::measure_balance() {
    if (balance_cancel_) {
        balance_cancel_->store(true);
    }
    balance_.reset();
    left_as_it_is_ = false;
    measuring_ = image_ != nullptr;
    show_parameters(parameters_);
    if (!image_) {
        return;
    }
    balance_cancel_ = std::make_shared<std::atomic<bool>>(false);
    run_in_background<BalancedStretchMeasurement>(
        *QThreadPool::globalInstance(), this,
        [image = image_, cancel = balance_cancel_,
         composite = composite_](const std::function<void(double)>&) {
            ExecutionContext run;
            run.cancel = cancel.get();
            run.composite = composite;
            return measure_balanced_stretch(*image, run);
        },
        [this, cancel = balance_cancel_](Outcome<BalancedStretchMeasurement> result) {
            if (cancel->load()) {
                return;
            }
            measuring_ = false;
            if (const auto* measured = std::get_if<BalancedStretchMeasurement>(&result)) {
                // Only a composite gives such a median; there is no curve for it.
                left_as_it_is_ = measured->median >= 1.0;
                if (!left_as_it_is_) {
                    balance_ = *measured;
                }
            }
            show_parameters(parameters_);
        });
}

void StretchEditor::request_histogram() {
    // The values of the image for the current parameters, on a worker thread; a newer request
    // leaves the outcome of an older one unused.
    ++values_generation_;
    values_.reset();
    values_key_ = binding_.values_key(parameters_);
    if (!image_) {
        measuring_ = false;
        worker_->set_image(nullptr);
        update_marker();
        return;
    }
    measuring_ = true;
    const std::uint64_t generation = values_generation_;
    const auto values = binding_.values;
    run_in_background<std::shared_ptr<const Image>>(
        *QThreadPool::globalInstance(), this,
        [image = image_, parameters = parameters_,
         values](const std::function<void(double)>& /*progress*/) {
            return std::make_shared<const Image>(values(*image, parameters));
        },
        [this, generation](Outcome<std::shared_ptr<const Image>> outcome) {
            if (generation != values_generation_) {
                return;
            }
            measuring_ = false;
            if (auto* measured = std::get_if<0>(&outcome)) {
                values_ = std::move(*measured);
            }
            worker_->set_image(values_);
            update_marker();
        });
}

ParameterSet StretchEditor::drawn_parameters() const {
    if (!binding_.finds_settings || !found_ || pointwise_with(parameters_)) {
        return target_values(target_);
    }
    ParameterSet drawn = parameters_;
    drawn.set("black_point", found_->black_point);
    drawn.set("strength", found_->strength);
    return drawn;
}

ParameterSet StretchEditor::finding_key(const ParameterSet& parameters) const {
    ParameterSet key(declaration_);
    for (const char* identifier : {"strength_from", "black_point_from", "background_target",
                                   "shadow_clipping", "black_point", "strength", "brightness"}) {
        key.set(identifier, parameters.value(identifier));
    }
    return key;
}

void StretchEditor::update_found() {
    // While a button fills in values, those values decide what is found next.
    if (!binding_.finds_settings || filling_) {
        return;
    }
    if (pointwise_with(parameters_) || !image_) {
        // Nothing to find, or nothing to find it in: a search under way is dropped.
        found_.reset();
        found_key_.reset();
        ++find_generation_;
        finding_ = false;
        update_find_controls();
        return;
    }
    if (found_key_ && *found_key_ == finding_key(parameters_)) {
        return;
    }
    find(parameters_, false);
}

void StretchEditor::find(const ParameterSet& asked, bool fill) {
    if (!image_) {
        return;
    }
    const std::uint64_t generation = ++find_generation_;
    finding_ = true;
    filling_ = fill;
    if (!fill) {
        found_.reset();
        found_key_ = finding_key(asked);
    }
    update_find_controls();
    const std::shared_ptr<const Image> image = image_;
    run_in_background<ArcsinhSettings>(
        *QThreadPool::globalInstance(), this,
        [image, asked](const std::function<void(double)>& /*progress*/) {
            return arcsinh_stretch_settings(*image, asked);
        },
        [this, generation, asked, fill](Outcome<ArcsinhSettings> outcome) {
            if (generation != find_generation_) {
                return;
            }
            finding_ = false;
            filling_ = false;
            const auto* settings = std::get_if<0>(&outcome);
            if (settings == nullptr) {
                found_.reset();
                update_find_controls();
                show_found_text(std::get<1>(outcome).message);
                return;
            }
            if (!fill) {
                found_ = *settings;
                update_find_controls();
                show_parameters(parameters_);
                return;
            }
            std::vector<StretchEdit> edits;
            if (asked.choice("black_point_from") == "sky") {
                edits.push_back({"black_point_from", 0.0, "given"});
                edits.push_back({"black_point", settings->black_point});
            }
            if (asked.choice("strength_from") == "background") {
                edits.push_back({"strength_from", 0.0, "given"});
                edits.push_back({"strength", settings->strength});
            }
            update_find_controls();
            emit edited(edits);
        });
}

void StretchEditor::show_found_text(const QString& text) {
    found_label_->setText(text);
    if (text.isEmpty() != found_label_->isHidden()) {
        found_label_->setHidden(text.isEmpty());
        emit layout_changed();
    }
}

void StretchEditor::update_find_controls() {
    if (!binding_.finds_settings) {
        return;
    }
    find_black_->setEnabled(image_ != nullptr && !finding_);
    find_strength_->setEnabled(image_ != nullptr && !finding_);
    if (finding_) {
        // A button's search ends in values filled in, which the fields show.
        if (!filling_) {
            show_found_text(tr("Finding the settings in the image..."));
        }
        return;
    }
    if (!found_) {
        show_found_text(QString());
        return;
    }
    const auto decimals = [this](const char* identifier) {
        return std::get<RealParameter>(declaration_.find_parameter(identifier)->kind).decimals;
    };
    const QString black = found_text(found_->black_point, decimals("black_point"));
    show_found_text(parameters_.choice("strength_from") == "background"
                        ? tr("Found in the image: black point %1, strength %2.")
                              .arg(black, found_text(found_->strength, decimals("strength")))
                        : tr("Found in the image: black point %1.").arg(black));
}

void StretchEditor::histogram_ready() {
    plot_->set_histogram(worker_->histogram());
    // The values of a selection are shown over the whole range, which the limits span.
    if (!view_settled_ && worker_->histogram() && binding_.values == nullptr) {
        fit_view();
        view_settled_ = false;
    }
    if (peak_ != nullptr) {
        peak_->setEnabled(worker_->histogram() != nullptr && used("symmetry_point"));
    }
    update_result();
    update_texts();
}

void StretchEditor::fit_view() {
    const auto& histogram = worker_->histogram();
    if (!histogram) {
        return;
    }
    // The quartiles of the samples above the first bin (0 and what rounds to it), over all
    // channels.
    const std::size_t bins = histogram->edges.size() - 1;
    std::vector<double> sums(bins + 1, 0.0);
    for (std::size_t k = 1; k < bins; ++k) {
        double count = 0.0;
        for (const auto& channel : histogram->counts) {
            count += static_cast<double>(channel[k]);
        }
        sums[k + 1] = sums[k] + count;
    }
    const double total = sums[bins];
    if (!(total > 0.0)) {
        return;
    }
    const auto quantile = [&](double share) {
        const double wanted = share * total;
        const auto above = std::lower_bound(sums.begin(), sums.end(), wanted);
        const auto k =
            static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, (above - sums.begin()) - 1));
        const double inside = sums[k + 1] - sums[k];
        const double fraction = inside > 0.0 ? (wanted - sums[k]) / inside : 0.0;
        return histogram->edges[k] + fraction * (histogram->edges[k + 1] - histogram->edges[k]);
    };
    const double median = quantile(0.5);
    const double spread = std::max(quantile(0.75) - quantile(0.25), 1e-6);
    const double low = std::max(0.0, median - 10.0 * spread);
    const double high = std::min(1.0, median + 20.0 * spread);
    if (high - low >= 0.5) {
        plot_->show_whole();
    } else {
        plot_->set_view(low, high);
    }
    const QSignalBlocker blocker(whole_);
    whole_->setChecked(plot_->whole_shown());
}

std::optional<double> StretchEditor::peak() const {
    const auto& histogram = worker_->histogram();
    if (!histogram || histogram->counts.empty()) {
        return std::nullopt;
    }
    // The bin of the highest density (count by width), summed over the channels.
    const std::vector<double>& edges = histogram->edges;
    double best = 0.0;
    std::optional<std::size_t> at;
    const std::optional<std::size_t> only = channel_of(target_);
    for (std::size_t bin = 1; bin + 2 < edges.size(); ++bin) {
        double sum = 0.0;
        for (std::size_t c = 0; c < histogram->counts.size(); ++c) {
            if (!only || *only == c) {
                sum += static_cast<double>(histogram->counts[c][bin]);
            }
        }
        const double density = sum / (edges[bin + 1] - edges[bin]);
        if (density > best) {
            best = density;
            at = bin;
        }
    }
    if (!at) {
        return std::nullopt;
    }
    return (edges[*at] + edges[*at + 1]) / 2.0;
}

void StretchEditor::take_peak() {
    const auto value = peak();
    if (!value) {
        return;
    }
    set_point("symmetry_point", *value);
}

void StretchEditor::plot_clicked(double value) {
    const char* parameter = binding_.click_parameter(target_values(target_));
    if (parameter != nullptr) {
        set_point(parameter, value);
    }
}

void StretchEditor::set_point(const std::string& parameter, double value) {
    const ParameterSet values = target_values(target_);
    const double point = rounded(parameter, value, -1.0);
    std::vector<StretchEdit> edits{{parameter, point}};
    if (parameter == "symmetry_point") {
        if (values.real("shadow_protection") > point) {
            edits.push_back({"shadow_protection", point});
        }
        if (values.real("highlight_protection") < point) {
            edits.push_back({"highlight_protection", point});
        }
    }
    emit edited(for_target(std::move(edits)));
}

double StretchEditor::rounded(const std::string& parameter, double value, double before) const {
    const ParameterDeclaration* declaration = declaration_.find_parameter(parameter);
    if (declaration == nullptr) {
        return value;
    }
    const auto* kind = std::get_if<RealParameter>(&declaration->kind);
    if (kind == nullptr) {
        return value;
    }
    const double scale = std::pow(10.0, std::clamp(kind->decimals, 0, 12));
    double result = std::round(value * scale) / scale;
    if (result == before && value != before) {
        result = value > before ? before + 1.0 / scale : before - 1.0 / scale;
        result = std::round(result * scale) / scale;
    }
    return std::clamp(result, kind->minimum, kind->maximum);
}

void StretchEditor::handle_moved(std::size_t index, double value) {
    if (index >= shown_.size()) {
        return;
    }
    const std::size_t spec = shown_[index];
    const ParameterSet values = target_values(target_);
    std::vector<StretchEdit> edits = binding_.edits(values, spec, value);
    const auto [low, high] = binding_.range(values, spec);
    for (StretchEdit& edit : edits) {
        const double before = values.real(edit.parameter);
        edit.value = rounded(edit.parameter, edit.value, before);
        if (binding_.handles[spec].parameter != nullptr) {
            // A position kept within its neighbours also after rounding.
            edit.value = std::clamp(edit.value, low, std::max(low, high));
        }
    }
    std::erase_if(edits, [&values](const StretchEdit& edit) {
        return edit.value == values.real(edit.parameter);
    });
    if (!edits.empty()) {
        emit edited(for_target(std::move(edits)));
    }
}

void StretchEditor::update_result() {
    const auto& histogram = worker_->histogram();
    if (!histogram || !curve_) {
        result_->set_counts({});
        return;
    }
    std::vector<std::vector<double>> edges;
    try {
        if (has_targets()) {
            edges = rest_of_step(histogram->edges, histogram->counts.size());
        } else {
            edges.assign(histogram->counts.size(), curve_(histogram->edges));
        }
    } catch (const std::exception&) {
        // Parameters that are no valid combination have no result.
        result_->set_counts({});
        return;
    }
    result_->set_counts(transferred_histogram(*histogram, edges, result_bins, 0.0, 1.0));
}

std::optional<StretchEditor::Clipping> StretchEditor::clipping() const {
    const auto& histogram = worker_->histogram();
    const auto& points = points_;
    if (!points || !histogram) {
        return std::nullopt;
    }
    const double black = points->black;
    const double white = points->white.value_or(1.0);
    Clipping clipping;
    clipping.white_point = points->white.has_value();
    const std::optional<std::size_t> only = channel_of(target_);
    for (std::size_t c = 0; c < histogram->counts.size(); ++c) {
        if (only && *only != c) {
            continue;
        }
        const auto below = static_cast<double>(histogram->below[c]);
        const auto above = static_cast<double>(histogram->above[c]);
        clipping.total += plot_->count_between(c, 0.0, 1.0) + below + above;
        // At the ends of the range the samples exactly there are known; between them the bin
        // that holds a point counts with its part beyond it.
        clipping.black += below + (black <= 0.0 ? static_cast<double>(histogram->at_low[c])
                                                : plot_->count_between(c, 0.0, black));
        if (clipping.white_point) {
            clipping.white += above + (white >= 1.0 ? static_cast<double>(histogram->at_high[c])
                                                    : plot_->count_between(c, white, 1.0));
        }
    }
    if (balance_ && white < 1.0) {
        // Automatic white can land exactly on the brightest sample. Splitting its bin
        // would count only a fraction of those samples. A weaker stretch leaves them below.
        clipping.white = white == balance_->peak ? static_cast<double>(balance_->at_peak) : 0.0;
    }
    return clipping;
}

void StretchEditor::update_texts() {
    range_->setText(
        tr("Shown: %1 to %2").arg(number_text(plot_->view_low()), number_text(plot_->view_high())));
    if (&binding_ == &balanced_binding && image_ && !measuring_ && !balance_) {
        clipping_label_->setText(
            left_as_it_is_ ? tr("The sky is at or above white, so the image stays as it is.")
                           : tr("Cannot measure the sky. Check the image range."));
        return;
    }
    if (!points_ && &binding_ != &balanced_binding) {
        return;
    }
    const auto clipped = clipping();
    if (!clipped || !(clipped->total > 0.0)) {
        clipping_label_->setText(tr("Clipped: no histogram yet"));
        return;
    }
    const auto share = [&](double count) {
        return number_locale().toString(100.0 * count / clipped->total, 'f', 2);
    };
    const auto count = [](double value) {
        return number_locale().toString(static_cast<qlonglong>(std::llround(value)));
    };
    if (!clipped->white_point) {
        clipping_label_->setText(
            tr("Clipped to black: %1 (%2 %)").arg(count(clipped->black), share(clipped->black)));
        return;
    }
    clipping_label_->setText(tr("Clipped to black: %1 (%2 %), to white: %3 (%4 %)")
                                 .arg(count(clipped->black), share(clipped->black),
                                      count(clipped->white), share(clipped->white)));
}

void StretchEditor::set_pointer_samples(std::optional<std::vector<float>> samples,
                                        std::optional<std::pair<std::size_t, std::size_t>> pixel) {
    pointer_samples_ = std::move(samples);
    pointer_pixel_ = pixel;
    update_marker();
}

void StretchEditor::update_marker() {
    if (!marker_on()) {
        plot_->set_marker(std::nullopt);
        return;
    }
    if (binding_.values == nullptr) {
        if (!input_chain_ || !pointer_samples_ || pointer_samples_->empty()) {
            plot_->set_marker(pointer_samples_);
            return;
        }
        // The pixel as the stretches before the target leave it, as the histogram shows it.
        std::vector<float> samples = *pointer_samples_;
        if (const Process* process = find_process(declaration_.identifier); process != nullptr) {
            Image pixel(1, 1, samples.size());
            for (std::size_t c = 0; c < samples.size(); ++c) {
                pixel.at(0, 0, c) = samples[c];
            }
            apply_earlier_stretches(pixel, *input_chain_, *process, target_ == StretchTarget::all,
                                    true);
            for (std::size_t c = 0; c < samples.size(); ++c) {
                samples[c] = pixel.at(0, 0, c);
            }
        }
        plot_->set_marker(std::move(samples));
        return;
    }
    // A selection: the value at the pixel, once the values are there.
    std::optional<std::vector<float>> value;
    if (values_ && pointer_pixel_ && pointer_pixel_->first < values_->width() &&
        pointer_pixel_->second < values_->height()) {
        value = std::vector<float>{values_->at(pointer_pixel_->first, pointer_pixel_->second, 0)};
    }
    plot_->set_marker(value);
}

bool StretchEditor::marker_on() const { return marker_button_->isChecked(); }

void StretchEditor::set_marker_on(bool on) { marker_button_->setChecked(on); }

// --- Targets ----------------------------------------------------------------------------------

std::optional<std::size_t> StretchEditor::channel_of(StretchTarget target) {
    switch (target) {
    case StretchTarget::red:
        return 0;
    case StretchTarget::green:
        return 1;
    case StretchTarget::blue:
        return 2;
    case StretchTarget::all:
        break;
    }
    return std::nullopt;
}

std::size_t StretchEditor::image_channels() const { return image_ ? image_->channels() : 3; }

void StretchEditor::build_target_row() {
    target_row_ = new QWidget(this);
    target_row_->setObjectName(QStringLiteral("targets"));
    auto* row = new QHBoxLayout(target_row_);
    form_layout::set_row(*row);
    row->setContentsMargins(0, 0, 0, 0);
    target_group_ = new QButtonGroup(this);
    target_group_->setExclusive(true);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(spacing::tight);
    for (std::size_t i = 0; i < all_targets.size(); ++i) {
        const TargetNames names = target_names(all_targets[i]);
        auto* button = new TargetButton(target_row_);
        button->setObjectName(names.object);
        button->setText(names.short_text);
        button->setAccessibleName(names.full);
        button->setCheckable(true);
        button->setMinimumWidth(button->sizeHint().height());
        target_group_->addButton(button, static_cast<int>(i));
        buttons->addWidget(button);
        target_buttons_.push_back(button);
    }
    connect(target_group_, &QButtonGroup::idClicked, this,
            [this](int id) { set_target(all_targets.at(static_cast<std::size_t>(id))); });
    row->addLayout(buttons);
    // One button for the resets, so that the row of the view's buttons keeps room: a click sets
    // the stretch of the target chosen back, its menu offers that and every target's.
    reset_target_ = tool_button(target_row_, QStringLiteral("reset_target"), tr("Reset"), false);
    reset_target_->setAccessibleName(tr("Reset Stretch"));
    reset_target_->setPopupMode(QToolButton::MenuButtonPopup);
    auto* menu = new QMenu(reset_target_);
    reset_one_ = menu->addAction(tr("Reset Stretch"));
    reset_one_->setObjectName(QStringLiteral("reset_one_target"));
    reset_all_ = menu->addAction(tr("Reset All Stretches"));
    reset_all_->setObjectName(QStringLiteral("reset_all_targets"));
    reset_all_->setToolTip(tr("Sets the stretches of every target back to their defaults; the "
                              "other settings stay."));
    reset_target_->setMenu(menu);
    const auto reset_one = [this] {
        const std::vector<StretchEdit> edits = reset_edits(target_);
        if (!edits.empty()) {
            emit edited(edits);
        }
    };
    connect(reset_target_, &QToolButton::clicked, this, reset_one);
    connect(reset_one_, &QAction::triggered, this, reset_one);
    connect(reset_all_, &QAction::triggered, this, [this] {
        std::vector<StretchEdit> edits;
        for (const StretchTarget target : all_targets) {
            const std::vector<StretchEdit> more = reset_edits(target);
            edits.insert(edits.end(), more.begin(), more.end());
        }
        if (!edits.empty()) {
            emit edited(edits);
        }
    });
    row->addWidget(reset_target_);

    // Below the buttons, while it has something to say: the stretches kept but not applied.
    kept_note_ = new SteadyText(this);
    kept_note_->setObjectName(QStringLiteral("kept_stretches"));
    kept_note_->setTextFormat(Qt::PlainText);
    QPalette colours = kept_note_->palette();
    colours.setColor(QPalette::WindowText, secondary_text_colour());
    kept_note_->setPalette(colours);
    kept_note_->set_possible_texts({kept_text({target_names(StretchTarget::red).short_text,
                                               target_names(StretchTarget::green).short_text,
                                               target_names(StretchTarget::blue).short_text})});
    kept_note_->set_most_lines(1);
    kept_note_->hide();
}

QToolButton* StretchEditor::target_button(StretchTarget target) const {
    const auto at = static_cast<std::size_t>(target);
    return at < target_buttons_.size() ? target_buttons_[at] : nullptr;
}

std::optional<StretchTarget> StretchEditor::target_of(std::string_view parameter) const {
    for (const std::string& name : target_names_) {
        if (!parameter.starts_with(name)) {
            continue;
        }
        const std::string_view rest = parameter.substr(name.size());
        for (const StretchTarget target : all_targets) {
            if (rest == stretch_target_suffix(target)) {
                return target;
            }
        }
    }
    return std::nullopt;
}

std::string StretchEditor::target_parameter(std::string_view parameter) const {
    const std::string name(parameter);
    if (std::find(target_names_.begin(), target_names_.end(), name) == target_names_.end()) {
        return name;
    }
    return name + std::string(stretch_target_suffix(target_));
}

std::string StretchEditor::all_channels_parameter(std::string_view parameter) const {
    const std::optional<StretchTarget> target = target_of(parameter);
    if (!target) {
        return std::string(parameter);
    }
    return std::string(
        parameter.substr(0, parameter.size() - stretch_target_suffix(*target).size()));
}

ParameterSet StretchEditor::target_values(StretchTarget target) const {
    if (target == StretchTarget::all || !has_targets()) {
        return parameters_;
    }
    ParameterSet values = parameters_;
    const std::string suffix(stretch_target_suffix(target));
    for (const std::string& name : target_names_) {
        values.set(name, parameters_.value(name + suffix));
    }
    return values;
}

bool StretchEditor::decides_row(std::string_view parameter) const {
    return target_of(parameter).has_value() ||
           (binding_.former != nullptr && parameter == binding_.former);
}

bool StretchEditor::row_shown(std::string_view parameter) const {
    if (const std::optional<StretchTarget> target = target_of(parameter)) {
        return *target == target_;
    }
    if (binding_.former != nullptr && parameter == binding_.former) {
        return parameters_.boolean(binding_.former);
    }
    return true;
}

bool StretchEditor::target_enabled(StretchTarget target) const {
    if (target == StretchTarget::all) {
        return true;
    }
    if (binding_.former != nullptr && parameters_.boolean(binding_.former)) {
        return false;
    }
    return image_channels() >= 3;
}

bool StretchEditor::stretch_changed(StretchTarget target) const {
    if (!has_targets()) {
        return false;
    }
    if (target != StretchTarget::all) {
        return stretch_target_applied(parameters_, target, 3);
    }
    return std::any_of(target_names_.begin(), target_names_.end(), [this](const std::string& name) {
        return parameters_.value(name) != declaration_.find_parameter(name)->default_value();
    });
}

void StretchEditor::set_target(StretchTarget target) {
    if (!has_targets() || !target_enabled(target)) {
        update_targets();
        return;
    }
    if (target == target_) {
        update_targets();
        return;
    }
    target_ = target;
    // Other handles: none is chosen with the keyboard any more.
    plot_->set_current_handle(std::nullopt);
    show_parameters(parameters_);
    update_marker();
    emit target_changed();
}

std::vector<StretchEdit> StretchEditor::reset_edits(StretchTarget target) const {
    std::vector<StretchEdit> edits;
    const std::string suffix(stretch_target_suffix(target));
    for (const std::string& name : target_names_) {
        const std::string identifier = name + suffix;
        const ParameterDeclaration* parameter = declaration_.find_parameter(identifier);
        if (parameter == nullptr || parameters_.value(identifier) == parameter->default_value()) {
            continue;
        }
        if (const auto* choice = std::get_if<ChoiceParameter>(&parameter->kind)) {
            edits.push_back({identifier, 0.0, choice->default_value});
        } else if (const auto* real = std::get_if<RealParameter>(&parameter->kind)) {
            edits.push_back({identifier, real->default_value});
        }
    }
    return edits;
}

std::vector<StretchEdit> StretchEditor::for_target(std::vector<StretchEdit> edits) const {
    for (StretchEdit& edit : edits) {
        edit.parameter = target_parameter(edit.parameter);
    }
    return edits;
}

void StretchEditor::update_targets() {
    if (!has_targets()) {
        return;
    }
    if (!target_enabled(target_)) {
        // The image or the switch took the single channels away: all channels.
        target_ = StretchTarget::all;
        plot_->set_current_handle(std::nullopt);
        emit target_changed();
    }
    std::vector<HistogramPlot::OtherCurve> others;
    QStringList kept;
    for (std::size_t i = 0; i < all_targets.size(); ++i) {
        const StretchTarget target = all_targets[i];
        const TargetNames names = target_names(target);
        const bool changed = stretch_changed(target);
        const bool enabled = target_enabled(target);
        auto* button = static_cast<TargetButton*>(target_buttons_[i]);
        {
            const QSignalBlocker blocker(button);
            button->setChecked(target == target_);
        }
        button->set_changed(changed);
        button->setEnabled(enabled);
        QString tip = names.full;
        if (changed) {
            tip += QLatin1Char('\n') + (target == StretchTarget::all
                                            ? tr("Changed: not the defaults.")
                                            : tr("Changed: a stretch of its own."));
        }
        if (!enabled) {
            if (binding_.former != nullptr && parameters_.boolean(binding_.former)) {
                tip += QLatin1Char('\n') +
                       tr("Not with Each channel by itself, the earlier way of giving each "
                          "channel its own points: switch it off to give the channels stretches "
                          "of their own.");
            } else {
                const QString image = image_channels() == 1
                                          ? tr("a grey image")
                                          : tr("an image of %1 channels").arg(image_channels());
                tip += QLatin1Char('\n') + tr("Not for %1, which has no colour channels: the "
                                              "stretch is kept but not applied.")
                                               .arg(image);
                if (changed) {
                    kept << names.short_text;
                }
            }
        }
        button->setToolTip(tip);
        if (target != target_ && changed) {
            const ParameterSet values = target_values(target);
            const auto curve = binding_.curve;
            others.push_back(HistogramPlot::OtherCurve{
                [values, curve](std::span<const double> xs) { return curve(values, xs); },
                channel_of(target)});
        }
    }
    plot_->set_other_curves(std::move(others));
    plot_->set_emphasis(image_channels() >= 3 ? channel_of(target_) : std::nullopt);
    result_->set_emphasis(image_channels() >= 3 ? channel_of(target_) : std::nullopt);
    reset_target_->setToolTip(
        tr("Sets the stretch of %1 back to its defaults.").arg(target_names(target_).full));
    reset_one_->setEnabled(!reset_edits(target_).empty());
    reset_all_->setEnabled(
        std::any_of(all_targets.begin(), all_targets.end(),
                    [this](StretchTarget target) { return !reset_edits(target).empty(); }));
    // The button stays usable while its menu has something to do.
    reset_target_->setEnabled(reset_all_->isEnabled());
    const QString note = kept.isEmpty() ? QString() : kept_text(kept);
    if (note != kept_note_->text()) {
        kept_note_->setText(note);
        if (note.isEmpty() != kept_note_->isHidden()) {
            kept_note_->setHidden(note.isEmpty());
            emit layout_changed();
        }
    }
}

std::optional<ParameterSet> StretchEditor::earlier_stretches() const {
    if (!has_targets() || !image_) {
        return std::nullopt;
    }
    const bool all_first = stretch_all_channels_first(parameters_);
    const bool editing_all = target_ == StretchTarget::all;
    if (editing_all == all_first) {
        // The target is in the first pass.
        return std::nullopt;
    }
    const std::size_t channels = image_->channels();
    bool any = false;
    if (editing_all) {
        for (const StretchTarget target :
             {StretchTarget::red, StretchTarget::green, StretchTarget::blue}) {
            any = any || stretch_target_applied(parameters_, target, channels);
        }
    } else {
        any = stretch_target_applied(parameters_, StretchTarget::all, channels);
    }
    if (!any) {
        return std::nullopt;
    }
    // The pass of the target at its defaults: the stretch of all channels, or those of every
    // single channel.
    ParameterSet earlier = parameters_;
    for (const std::string& name : target_names_) {
        for (const StretchTarget target : all_targets) {
            if ((target == StretchTarget::all) == editing_all) {
                const std::string identifier = name + std::string(stretch_target_suffix(target));
                earlier.set(identifier, declaration_.find_parameter(identifier)->default_value());
            }
        }
    }
    return earlier;
}

std::vector<std::vector<double>> StretchEditor::rest_of_step(std::span<const double> xs,
                                                             std::size_t channels) const {
    const bool all_first = stretch_all_channels_first(parameters_);
    const int all_pass = all_first ? 0 : 1;
    const int own_pass = 1 - all_pass;
    const int from = target_ == StretchTarget::all ? all_pass : own_pass;
    std::vector<std::vector<double>> values(channels, std::vector<double>(xs.begin(), xs.end()));
    for (int pass = from; pass < 2; ++pass) {
        for (std::size_t c = 0; c < channels; ++c) {
            StretchTarget target = StretchTarget::all;
            if (pass == own_pass) {
                if (c >= 3) {
                    continue;
                }
                target = all_targets.at(c + 1);
            }
            if (!stretch_target_applied(parameters_, target, channels)) {
                continue;
            }
            values[c] = binding_.curve(target_values(target), values[c]);
        }
    }
    return values;
}

void StretchEditor::request_input() {
    // A newer request leaves the outcome of an older one unused.
    ++input_generation_;
    input_chain_ = earlier_stretches();
    if (!input_chain_ || !image_) {
        deriving_ = false;
        worker_->set_image(image_);
        update_marker();
        return;
    }
    deriving_ = true;
    const std::uint64_t generation = input_generation_;
    const Process* process = find_process(declaration_.identifier);
    run_in_background<std::shared_ptr<const Image>>(
        *QThreadPool::globalInstance(), this,
        [image = image_, chain = *input_chain_, process,
         single_channels =
             target_ == StretchTarget::all](const std::function<void(double)>& /*progress*/) {
            // What the stretches before the target leave of the image, at most chain_pixels of
            // it: the process is pointwise, so that the pixels taken are exact.
            const std::size_t step = chain_step(image->width() * image->height());
            Image before = step > 1 ? every_step(*image, step) : *image;
            if (process != nullptr) {
                apply_earlier_stretches(before, chain, *process, single_channels, false);
            }
            return std::make_shared<const Image>(std::move(before));
        },
        [this, generation](Outcome<std::shared_ptr<const Image>> outcome) {
            if (generation != input_generation_) {
                return;
            }
            deriving_ = false;
            std::shared_ptr<const Image> derived;
            if (auto* image = std::get_if<0>(&outcome); image != nullptr && !(*image)->empty()) {
                derived = std::move(*image);
            }
            worker_->set_image(derived ? derived : image_);
        });
    update_marker();
}

} // namespace starbench::app
