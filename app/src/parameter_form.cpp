// SPDX-License-Identifier: GPL-3.0-or-later

#include "parameter_form.h"

#include "curve_editor.h"
#include "expression_editor.h"
#include "file_io.h"
#include "fine_adjustment.h"
#include "form_layout.h"
#include "icons.h"
#include "kernel_view.h"
#include "mask_brush_tool.h"
#include "matrix_editor.h"
#include "multiscale_editor.h"
#include "numbers.h"
#include "section_memory.h"
#include "section_title.h"
#include "small_widgets.h"
#include "stretch_editor.h"
#include "style.h"

#include <starbench/convolution_kernel.h>
#include <starbench/point_curve.h>
#include <starbench/sky_mosaic.h>
#include <starbench/tone_range.h>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QVariant>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace starbench::app {

namespace {

/// Name of the property that holds the explanation text of a watched widget.
constexpr const char* help_property = "starbench_help";
/// On the combo box of a choice whose options change: the identifier of a value it shows that is
/// not among the options (a curve that was removed), or an empty text.
constexpr const char* missing_property = "starbench_missing_option";

/// A choice of more options than this, such as the curves of cameras and filters, can be
/// searched: typing a part of a label lists the options that contain it.
constexpr std::size_t searchable_options = 24;

/// Adds the title of a group of options to a combo box: in bold, neither selectable nor enabled,
/// so that the keys, the wheel and the list pass over it.
void add_group_title(QComboBox& combo, const QString& title) {
    combo.addItem(title);
    auto* model = qobject_cast<QStandardItemModel*>(combo.model());
    if (model == nullptr) {
        return;
    }
    QStandardItem* item = model->item(combo.count() - 1);
    item->setFlags(Qt::NoItemFlags);
    QFont font = item->font();
    font.setBold(true);
    item->setFont(font);
}

/// Makes a combo box searchable: its text field takes a part of a label, and a list below it
/// offers the options whose labels contain it, ignoring case; choosing one chooses the option.
/// What is typed is never added as an option, and the field shows the chosen option again when
/// it loses the focus or Return is pressed.
void make_searchable(QComboBox& combo) {
    if (combo.isEditable()) {
        return;
    }
    combo.setEditable(true);
    combo.setInsertPolicy(QComboBox::NoInsert);
    combo.lineEdit()->setPlaceholderText(ParameterForm::tr("Type to search"));
    QCompleter* completer = combo.completer();
    completer->setCompletionMode(QCompleter::PopupCompletion);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setMaxVisibleItems(16);
    QObject::connect(combo.lineEdit(), &QLineEdit::editingFinished, &combo, [&combo] {
        const QString shown = combo.itemText(combo.currentIndex());
        if (combo.currentText() != shown) {
            combo.setEditText(shown);
        }
    });
}

/// The scroll area around the rows of a form. While the rows get the height they need it cannot
/// be seen: no frame, no background of its own, the size hints of the rows, which follow their
/// height for a width. Given less, it shows a scroll bar at the right of the rows, for which its
/// minimum width leaves room once scrolling is allowed.
class RowsArea final : public QScrollArea {
  public:
    RowsArea(QWidget* rows, QWidget* parent) : QScrollArea(parent) {
        setObjectName(QStringLiteral("rows_area"));
        setFrameShape(QFrame::NoFrame);
        // The rows take the keyboard focus, not the area; the area scrolls to the one that has
        // it (QScrollArea::focusNextPrevChild).
        setFocusPolicy(Qt::NoFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        setWidgetResizable(true);
        setWidget(rows);
        // The window's background shows through, as without the area.
        viewport()->setAutoFillBackground(false);
        rows->setAutoFillBackground(false);
        rows->installEventFilter(this);
    }

    /// Whether the rows may scroll: their minimum width then has the scroll bar beside it.
    void set_scrolling(bool on) {
        scrolling_ = on;
        updateGeometry();
    }

    [[nodiscard]] QSize sizeHint() const override {
        QSize hint = widget()->sizeHint();
        hint.setWidth(std::max(hint.width(), minimumSizeHint().width()));
        return hint;
    }

    [[nodiscard]] QSize minimumSizeHint() const override {
        QSize least = widget()->minimumSizeHint();
        if (scrolling_) {
            // Always room for the scroll bar beside the rows at their least width: rows wider
            // than what the bar leaves would be cut at both sides.
            least.setWidth(least.width() + verticalScrollBar()->sizeHint().width());
        }
        return least;
    }

    [[nodiscard]] bool hasHeightForWidth() const override { return widget()->hasHeightForWidth(); }

    [[nodiscard]] int heightForWidth(int width) const override {
        return widget()->heightForWidth(width);
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        // The rows' layout changed, and with it the hints of the area, which the form's layout
        // takes from it: QScrollArea itself only fits the rows into what it has.
        if (watched == widget() && event->type() == QEvent::LayoutRequest) {
            updateGeometry();
            choose_bar();
        }
        return QScrollArea::eventFilter(watched, event);
    }

    void resizeEvent(QResizeEvent* event) override {
        choose_bar();
        QScrollArea::resizeEvent(event);
    }

  private:
    /// No scroll bar where the rows fit without one. QScrollArea measures them at the width the
    /// bar leaves while it is shown, where their texts can take more lines, and would keep it.
    void choose_bar() {
        const QSize most = maximumViewportSize();
        const int rows = widget()->hasHeightForWidth() ? widget()->heightForWidth(most.width())
                                                       : widget()->minimumSizeHint().height();
        setVerticalScrollBarPolicy(rows <= most.height() ? Qt::ScrollBarAlwaysOff
                                                         : Qt::ScrollBarAsNeeded);
    }

    bool scrolling_ = false;
};

/// A spin box for real numbers that keeps any number typed into it, also one outside the range,
/// until editing ends, so that the form can show the engine's reason why it cannot be used.
/// Text that is no number at all is refused as usual. Numbers are written as number_locale does.
class RealSpinBox final : public DecimalSpinBox {
  public:
    using DecimalSpinBox::DecimalSpinBox;
    double minimum_positive = 0.0;

  protected:
    void stepBy(int steps) override {
        if (minimum_positive > 0.0) {
            if (value() == 0.0 && steps > 0) {
                setValue(minimum_positive + (steps - 1) * singleStep());
                return;
            }
            if (steps < 0 && value() + steps * singleStep() < minimum_positive) {
                setValue(value() > minimum_positive ? minimum_positive : 0.0);
                return;
            }
        }
        DecimalSpinBox::stepBy(steps);
    }

    QValidator::State validate(QString& text, int& position) const override {
        const QValidator::State state = DecimalSpinBox::validate(text, position);
        if (minimum_positive > 0.0 && state == QValidator::Acceptable) {
            const double number = valueFromText(text);
            if (number > 0.0 && number < minimum_positive) {
                return QValidator::Intermediate;
            }
        }
        if (state != QValidator::Invalid) {
            return state;
        }
        QString number = text;
        if (!suffix().isEmpty() && number.endsWith(suffix())) {
            number.chop(suffix().size());
        }
        number = number.trimmed();
        // A number being typed may end in the decimal point.
        if (number.endsWith(locale().decimalPoint())) {
            number.append(QLatin1Char('0'));
        }
        bool ok = false;
        (void)locale().toDouble(number, &ok);
        return ok ? QValidator::Intermediate : QValidator::Invalid;
    }
};

/// The same for whole numbers.
class IntegerSpinBox final : public WholeSpinBox {
  public:
    using WholeSpinBox::WholeSpinBox;

  protected:
    QValidator::State validate(QString& text, int& position) const override {
        const QValidator::State state = WholeSpinBox::validate(text, position);
        if (state != QValidator::Invalid) {
            return state;
        }
        QString number = text;
        if (!suffix().isEmpty() && number.endsWith(suffix())) {
            number.chop(suffix().size());
        }
        bool ok = false;
        (void)locale().toLongLong(number.trimmed(), &ok);
        return ok ? QValidator::Intermediate : QValidator::Invalid;
    }
};

/// How slider positions map to values: equal steps, or equal factors for a logarithmic scale.
class SliderScale {
  public:
    SliderScale(double minimum, double maximum, double step, ControlScale scale,
                double minimum_positive = 0.0)
        : minimum_(minimum_positive > 0.0 ? minimum_positive : minimum), maximum_(maximum),
          first_(minimum_positive > 0.0 ? 1 : 0),
          logarithmic_(scale == ControlScale::logarithmic && minimum > 0.0 && maximum > minimum) {
        if (logarithmic_) {
            positions_ = logarithmic_positions;
        } else {
            const double steps = step > 0.0 ? std::round((maximum - minimum_) / step) : 1.0;
            positions_ = static_cast<int>(std::clamp(steps, 1.0, double{most_positions}));
        }
    }

    [[nodiscard]] int positions() const noexcept { return first_ + positions_; }

    [[nodiscard]] double value(int position) const {
        if (position < first_) {
            return 0.0;
        }
        const double fraction = static_cast<double>(position - first_) / positions_;
        if (logarithmic_) {
            return std::clamp(minimum_ * std::pow(maximum_ / minimum_, fraction), minimum_,
                              maximum_);
        }
        return minimum_ + fraction * (maximum_ - minimum_);
    }

    [[nodiscard]] int position(double value) const {
        if (first_ == 1 && value == 0.0) {
            return 0;
        }
        double fraction = 0.0;
        if (maximum_ > minimum_) {
            fraction = logarithmic_ ? std::log(std::max(value, minimum_) / minimum_) /
                                          std::log(maximum_ / minimum_)
                                    : (value - minimum_) / (maximum_ - minimum_);
        }
        return first_ + static_cast<int>(std::lround(std::clamp(fraction, 0.0, 1.0) * positions_));
    }

  private:
    /// Positions of a slider: one per step, but not more than a mouse can tell apart on any
    /// screen. Logarithmic sliders get a fixed number of positions over their whole range.
    static constexpr int most_positions = 10000;
    static constexpr int logarithmic_positions = 2000;

    double minimum_;
    double maximum_;
    int first_; // Position 0 is reserved for switching off a limit with a positive minimum.
    bool logarithmic_;
    int positions_ = 1;
};

QString unit_suffix(const std::string& unit) {
    return unit.empty() ? QString() : QStringLiteral(" ") + to_qstring(unit);
}

int to_int(std::int64_t value) {
    return static_cast<int>(std::clamp<std::int64_t>(value, std::numeric_limits<int>::min(),
                                                     std::numeric_limits<int>::max()));
}

/// The value of an integer parameter nearest to a slider's value among the grid of the
/// parameter's steps, minimum + k step, and the maximum: a logarithmic slider does not move in
/// steps, and a value off that grid would not be one the spin box reaches with its arrows. The
/// maximum counts even where it is off the grid or the step is wider than the range, so that the
/// last position of the slider gives it and the first the minimum. Computed on the bounds of the
/// spin box (to_int), whose difference cannot overflow. A value typed off the grid stays as
/// typed; the first move of the slider after it goes to the nearest of these values, which can
/// lie on the other side of the typed one.
std::int64_t on_step_grid(double value, std::int64_t minimum, std::int64_t maximum,
                          std::int64_t step) {
    const std::int64_t low = to_int(minimum);
    const std::int64_t high = std::max(low, std::int64_t{to_int(maximum)});
    const double clamped =
        std::clamp(value, static_cast<double>(low), static_cast<double>(high));
    if (step <= 1 || high == low) {
        return std::clamp<std::int64_t>(std::llround(clamped), low, high);
    }
    // At most 2^32 - 1, so that neither this nor minimum + k step overflows.
    const std::int64_t span = high - low;
    const std::int64_t width = std::min(step, span);
    const std::int64_t last = span / width;
    const auto k = std::clamp<std::int64_t>(
        std::llround((clamped - static_cast<double>(low)) / static_cast<double>(width)), 0,
        last);
    const std::int64_t on_grid = low + k * width;
    // The maximum, where the grid stops short of it, if it is nearer.
    return std::abs(static_cast<double>(high) - clamped) <
                   std::abs(static_cast<double>(on_grid) - clamped)
               ? high
               : on_grid;
}

/// The group of the section of the advanced parameters that have none, as the memory of folded
/// sections keeps it; its title is translated.
constexpr const char* fine_tuning_group = "Fine tuning";

/// The object name of a section's header: "section_" and the group in lower case, with an
/// underscore for every run of other characters than letters and digits.
QString section_object_name(const QString& group) {
    QString name = QStringLiteral("section_");
    bool gap = false;
    for (const QChar character : group.toLower()) {
        if (character.isLetterOrNumber()) {
            if (gap && !name.endsWith(QLatin1Char('_'))) {
                name += QLatin1Char('_');
            }
            name += character;
            gap = false;
        } else {
            gap = true;
        }
    }
    return name;
}

/// A combo box that asks for its items again just before it opens.
class RefreshingComboBox final : public QComboBox {
  public:
    using QComboBox::QComboBox;
    std::function<void()> before_popup;

    void showPopup() override {
        if (before_popup) {
            before_popup();
        }
        QComboBox::showPopup();
    }
};

/// On a widget of a row: whether the values hide the row (ParameterCondition::hide), apart from
/// the folding of its section.
constexpr const char* unused_hidden_property = "starbench_unused_hidden";

/// The data of the first list of a choice in two steps for the options under "Others", and for
/// a value that is not available.
constexpr const char* others_key = "others";
constexpr const char* missing_key = "missing";

/// An entry of the first list of a choice in two steps: a group of options (a maker), an option
/// without a group on its own, the options that do not belong in the list (OptionOffer::
/// on_request) together, or a value that is not available.
struct FirstStep {
    QString key;
    QString label;
    QString help;
    /// The options of the second list, as indices into the options of the choice.
    std::vector<std::size_t> options;
};

/// Whether options of the choice have groups, which a choice in two steps lists first.
bool has_groups(const ChoiceParameter& choice) {
    const std::vector<ChoiceOption> options = choice_options(choice);
    return std::any_of(options.begin(), options.end(),
                       [](const ChoiceOption& option) { return !option.group.empty(); });
}

/// The entries of the first list for the options; an option that is hidden
/// (OptionOffer::hidden) is listed only while it is the value, keep.
std::vector<FirstStep> first_steps(const std::vector<ChoiceOption>& options,
                                   const std::string& keep) {
    std::vector<FirstStep> steps;
    FirstStep others{.key = QString::fromLatin1(others_key),
                     .label = ParameterForm::tr("Others"),
                     .help = ParameterForm::tr("Choices that do not belong in this list, such as "
                                               "a curve of another kind of filter; valid all the "
                                               "same."),
                     .options = {}};
    for (std::size_t i = 0; i < options.size(); ++i) {
        const ChoiceOption& option = options[i];
        if (option.offer == OptionOffer::hidden && option.identifier != keep) {
            continue;
        }
        if (option.offer == OptionOffer::on_request) {
            others.options.push_back(i);
            continue;
        }
        if (option.group.empty()) {
            steps.push_back(
                FirstStep{.key = QStringLiteral("option:") + to_qstring(option.identifier),
                          .label = to_qstring(option.label),
                          .help = to_qstring(option.help),
                          .options = {i}});
            continue;
        }
        const QString key = QStringLiteral("group:") + to_qstring(option.group);
        auto step = std::find_if(steps.begin(), steps.end(),
                                 [&key](const FirstStep& entry) { return entry.key == key; });
        if (step == steps.end()) {
            steps.push_back(FirstStep{
                .key = key, .label = to_qstring(option.group), .help = {}, .options = {}});
            step = steps.end() - 1;
        }
        step->options.push_back(i);
    }
    if (!others.options.empty()) {
        steps.push_back(std::move(others));
    }
    return steps;
}

} // namespace

/// A part of the form: a section of one group with its header, or rows without a section.
struct ParameterForm::Section {
    /// The group, untranslated; empty for rows without a section.
    QString group;
    /// The header; null for rows without a section, which never fold.
    QAbstractButton* header = nullptr;
    bool folded_at_first = false;
    bool folded = false;
    /// Whether the window hides the whole section (hide_section).
    bool hidden = false;
    /// The widgets of the rows, hidden while the section is folded.
    std::vector<QWidget*> widgets;
    /// Editors whose rows take the height the form gets beyond its needs while they are shown.
    std::vector<QWidget*> stretching;
    std::vector<const ParameterDeclaration*> parameters;
};

namespace {

/// Parameters that are the ends of a range, linked by "Link limits": process, lower end, upper
/// end.
struct LinkedRange {
    std::string_view process;
    std::string_view first;
    std::string_view second;
};
constexpr std::array<LinkedRange, 1> linked_ranges{{
    {"brightness_selection", "lower", "upper"},
}};

} // namespace

/// One parameter's control: how to read and set its value, and what is wrong with its text.
struct ParameterForm::Control {
    const ParameterDeclaration* parameter = nullptr;
    std::function<ParameterValue()> value;
    std::function<void(const ParameterValue&)> set_value;
    /// Looks again at the text of a spin box: the spin box puts a value back into its editor
    /// without the editor's signals, after editing ends or when it is set.
    std::function<void()> recheck;
    /// For a choice whose options change while the program runs: lists them again.
    std::function<void()> refresh;
    QString problem;
    /// The editor of a point list or a text parameter, if the parameter has one.
    CurveEditor* curve = nullptr;
    ExpressionEditor* expression = nullptr;
    MatrixEditor* matrix = nullptr;
    /// The widgets of the row, enabled while the values use the parameter (shown, for a
    /// condition that hides the row).
    std::vector<QWidget*> widgets;
};

ParameterForm::ParameterForm(const ProcessDeclaration& declaration, QWidget* parent)
    : QWidget(parent), declaration_(declaration) {
    // From top to bottom the stretch editor, if there is one, and the rows in their scroll area,
    // one row's spacing apart.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(form_layout::row_spacing);
    // Labels in the first column, the number fields in the second and the sliders in the third,
    // which takes the width, so that the numbers of all rows stand in one column and the sliders
    // in another. Other controls start at the column of the numbers and reach across both.
    rows_ = new QWidget(this);
    rows_->setObjectName(QStringLiteral("rows"));
    // The grid in a stack of its own, so that a leading line can stand above it
    // and a part of the window's own below it.
    rows_stack_ = new QVBoxLayout(rows_);
    rows_stack_->setContentsMargins(0, 0, 0, 0);
    rows_stack_->setSpacing(form_layout::section_spacing);
    grid_ = new QGridLayout;
    rows_stack_->addLayout(grid_);
    grid_->setObjectName(QStringLiteral("rows"));
    form_layout::set_grid(*grid_, 2);
    grid_->setVerticalSpacing(form_layout::parameter_row_spacing);
    QGridLayout* const grid = grid_;

    int row = 0;
    // A stretch editor above the rows, which takes the height the window gets beyond its needs.
    stretch_ = StretchEditor::create(declaration_, this);
    if (stretch_ != nullptr) {
        outer->addWidget(stretch_, 1);
        for (const auto& [widget, text] : stretch_->help_texts()) {
            watch_for_help(widget, text);
        }
        connect(stretch_, &StretchEditor::help_requested, this, [this](const QString& text) {
            // Off a handle, the plot explains itself again.
            emit help_requested(
                text.isEmpty() ? stretch_->plot()->property(help_property).toString() : text);
        });
        connect(stretch_, &StretchEditor::edited, this, &ParameterForm::apply_edits);
        connect(stretch_, &StretchEditor::layout_changed, this, &ParameterForm::layout_changed);
        connect(stretch_, &StretchEditor::target_changed, this, [this] {
            // The rows of the target edited, and the fine adjustment on its setting.
            if (fine_ != nullptr) {
                const std::string chosen = fine_->parameter();
                const std::string target =
                    stretch_->target_parameter(stretch_->all_channels_parameter(chosen));
                if (target != chosen) {
                    fine_->set_parameter(target);
                }
            }
            update_dependent_parts();
        });
    }
    // The fine adjustment goes at the end of the section of the parameter it starts on, the
    // point of the curve, the value that most needs a fine hand.
    const std::string fine_start = "symmetry_point";
    const bool wants_fine = StretchEditor::has_fine_adjustment(declaration_.identifier) &&
                            FineAdjustment::applicable(declaration_);
    const auto add_fine_adjustment = [&] {
        fine_ = new FineAdjustment(declaration_, this);
        if (stretch_ != nullptr && stretch_->has_targets()) {
            // The settings of the target the stretch editor edits, by the labels of those of all
            // channels.
            fine_->set_offered(
                [this](const std::string& parameter) {
                    return !stretch_->decides_row(parameter) || stretch_->row_shown(parameter);
                },
                [this](const ParameterDeclaration& parameter) {
                    const ParameterDeclaration* all = declaration_.find_parameter(
                        stretch_->all_channels_parameter(parameter.identifier));
                    return to_qstring((all != nullptr ? *all : parameter).label);
                });
        }
        fine_->set_parameter(fine_start);
        auto* label = new QLabel(tr("Fine adjustment"), this);
        label->setObjectName(QStringLiteral("fine_adjustment_label"));
        label->setBuddy(fine_->slider());
        grid->addWidget(label, row, 0);
        grid->addWidget(fine_, row, 1, 1, 2);
        ++row;
        sections_.back()->widgets.insert(sections_.back()->widgets.end(), {label, fine_});
        watch_for_help(label, tr("Fine adjustment: changes the chosen setting in small steps "
                                 "with a slider that springs back to its centre."));
        watch_fine_adjustment();
        connect(fine_, &FineAdjustment::help_changed, this, &ParameterForm::watch_fine_adjustment);
        connect(fine_, &FineAdjustment::adjusted, this,
                [this](const std::string& parameter, double value) {
                    if (stretch_ != nullptr) {
                        value = stretch_->within_neighbours(parameter, value);
                    }
                    apply_edits({StretchEdit{parameter, value}});
                });
    };
    // Rows are made in the order they are shown, which is the order of the keyboard focus.
    const auto end_section = [&] {
        if (wants_fine && fine_ == nullptr && !sections_.empty() &&
            std::any_of(sections_.back()->parameters.begin(), sections_.back()->parameters.end(),
                        [&](const ParameterDeclaration* parameter) {
                            return parameter->identifier == fine_start;
                        })) {
            add_fine_adjustment();
        }
    };
    const auto linked =
        std::find_if(linked_ranges.begin(), linked_ranges.end(), [&](const LinkedRange& range) {
            return range.process == declaration_.identifier;
        });
    const auto add_parameter = [&](const ParameterDeclaration& parameter) {
        row += add_control(parameter, *grid, row);
        const Control& control = *controls_.back();
        Section& section = *sections_.back();
        section.widgets.insert(section.widgets.end(), control.widgets.begin(),
                               control.widgets.end());
        if (control.curve != nullptr) {
            section.stretching.push_back(control.curve);
        }
        section.parameters.push_back(&parameter);
        if (KernelView::shown_for(declaration_) &&
            parameter.identifier == KernelView::after_parameter) {
            // The view of the kernel below its choice, from the column of the numbers on.
            kernel_view_ = new KernelView(this);
            grid->addWidget(kernel_view_, row, 1, 1, 2);
            ++row;
            section.widgets.push_back(kernel_view_);
            watch_for_help(kernel_view_,
                           tr("Kernel: the weights the computation uses, row 0 at the top, as "
                              "the kernel lies on the image. The larger a weight, the more it "
                              "stands out; a negative weight is drawn in the accent colour with "
                              "a bar across. A large kernel is drawn from weights a few pixels "
                              "apart. For Kernel Image only its size is shown."));
        }
        if (linked != linked_ranges.end() && parameter.identifier == linked->second) {
            // "Link limits" below the second end, from the column of the numbers on.
            auto* box = new QCheckBox(tr("Link limits"), this);
            box->setObjectName(QStringLiteral("link_limits"));
            grid->addWidget(box, row, 1, 1, 2);
            ++row;
            section.widgets.push_back(box);
            watch_for_help(box, tr("Link limits: moving one limit moves the other by as much, "
                                   "so that the width of the range stays. A setting of the "
                                   "window, not kept with the parameters. Off by default."));
            link_ = box;
            link_first_ = std::string(linked->first);
            link_second_ = std::string(linked->second);
        }
        if (targets_ != nullptr && targets_->has_range() &&
            parameter.identifier ==
                std::get<PointListParameter>(targets_->target_parameter(0).kind).range->invert) {
            // Reset Range and Show Range below the last row of the range, from the column of the
            // numbers on.
            QWidget* buttons = targets_->range_row();
            buttons->setParent(this);
            grid->addWidget(buttons, row, 1, 1, 2);
            buttons->show();
            ++row;
            section.widgets.push_back(buttons);
        }
    };
    // Parameters in the order of the declaration, a section for each run of one group; the
    // advanced ones without a group at the end, in a section of their own.
    std::vector<const ParameterDeclaration*> fine_tuning;
    std::vector<const ParameterDeclaration*> settled;
    const bool scales = declaration_.identifier == multiscale_detail_identifier;
    for (const ParameterDeclaration& parameter : declaration_.parameters) {
        if (const auto* text = std::get_if<TextParameter>(&parameter.kind);
            text != nullptr && text->settled) {
            // No row, and so no section.
            settled.push_back(&parameter);
            continue;
        }
        // The three groups of Multiscale Detail become columns of one table below.
        if (scales && parameter.identifier.starts_with("scale_")) {
            continue;
        }
        if (parameter.group.empty() && parameter.advanced) {
            fine_tuning.push_back(&parameter);
            continue;
        }
        const QString group = to_qstring(parameter.group);
        if (sections_.empty() || sections_.back()->group != group) {
            end_section();
            const bool folded =
                parameter.advanced ||
                std::find(declaration_.folded_groups.begin(), declaration_.folded_groups.end(),
                          parameter.group) != declaration_.folded_groups.end();
            row += add_section(group, group, folded, parameter.advanced, *grid, row);
        }
        add_parameter(parameter);
    }
    if (scales) {
        multiscale_ = new MultiscaleEditor(rows_);
        grid->addWidget(multiscale_->plot(), 0, 3, row, 1);
        grid->setColumnStretch(3, 2);
        grid->addWidget(multiscale_, row++, 0, 1, 4);
        for (std::size_t i = 0; i < multiscale_detail_scale_count; ++i) {
            for (const auto key : MultiscaleEditor::settings) {
                add_parameter(*declaration_.find_parameter(multiscale_detail_parameter(i, key)));
            }
        }
        connect(multiscale_, &MultiscaleEditor::enabled_changed, this,
                &ParameterForm::notify_changed);
        connect(multiscale_, &MultiscaleEditor::reset_requested, this, [this](std::size_t index) {
            std::vector<StretchEdit> edits;
            for (const auto key : MultiscaleEditor::settings) {
                edits.push_back({multiscale_detail_parameter(index, key), 0.0});
            }
            apply_edits(edits);
        });
        connect(multiscale_, &MultiscaleEditor::preset_requested, this, [this](std::size_t index) {
            // Switches skipped scales on again too.
            set_parameters(
                MultiscaleEditor::with_preset(parameters(), MultiscaleEditor::presets.at(index)));
        });
    }
    if (!fine_tuning.empty()) {
        const QString group = QString::fromLatin1(fine_tuning_group);
        if (sections_.empty() || sections_.back()->group != group) {
            end_section();
            row += add_section(group, tr("Fine tuning"), true, true, *grid, row);
        }
        for (const ParameterDeclaration* parameter : fine_tuning) {
            add_parameter(*parameter);
        }
    }
    end_section();
    for (const ParameterDeclaration* parameter : settled) {
        row += add_control(*parameter, *grid, row);
    }
    if (wants_fine && fine_ == nullptr) {
        // No section holds the parameter: below the rows.
        if (sections_.empty()) {
            add_section(QString(), QString(), false, false, *grid, row);
        }
        add_fine_adjustment();
    }
    if (declaration_.parameters.empty()) {
        auto* none = new QLabel(tr("This process has no settings."), this);
        QPalette colours = none->palette();
        colours.setColor(QPalette::WindowText, secondary_text_colour());
        none->setPalette(colours);
        grid->addWidget(none, 0, 0, 1, 3);
    }
    area_ = new RowsArea(rows_, this);
    outer->addWidget(area_);
    // Folding by the user is a height transition over the rows in view.
    transition_ = new FoldTransition(*area_->viewport(), this);
    // The number fields before the sliders have one width, the widest any of them asks for to
    // show the longest value of its range, also those of folded sections: their column and the
    // sliders' stay in place whatever a field shows.
    form_layout::set_one_width(number_fields_);
    measure_unfolded_width();
    for (const auto& section : sections_) {
        set_folded(*section, section->folded_at_first);
    }
    rows_changed();
    update_dependent_parts();
}

int ParameterForm::add_section(const QString& group, const QString& title, bool folded_at_first,
                               bool advanced, QGridLayout& grid, int row) {
    auto section = std::make_unique<Section>();
    section->group = group;
    Section* const raw = section.get();
    sections_.push_back(std::move(section));
    if (group.isEmpty()) {
        return 0;
    }
    raw->folded_at_first = folded_at_first;
    auto* header = new SectionTitle(title, this);
    header->setObjectName(section_object_name(group));
    // Across the columns, so that the rows of every section share them.
    grid.addWidget(header, row, 0, 1, 3);
    raw->header = header;
    QString help = tr("%1: a click on the title, or Space or Enter, folds these settings away or "
                      "shows them again. The window remembers it.")
                       .arg(title);
    if (advanced) {
        help += QLatin1Char(' ') + tr("Most images need these settings at their defaults.");
    }
    watch_for_help(header, help);
    connect(header, &QAbstractButton::clicked, this, [this, raw] { toggle_by_user(*raw); });
    return 1;
}

ParameterForm::Section* ParameterForm::find_section(const QString& group) const {
    for (const auto& section : sections_) {
        if (section->header != nullptr && section->group == group) {
            return section.get();
        }
    }
    return nullptr;
}

ParameterForm::Section* ParameterForm::section_of(const std::string& parameter) const {
    for (const auto& section : sections_) {
        for (const ParameterDeclaration* declared : section->parameters) {
            if (declared->identifier == parameter) {
                return section.get();
            }
        }
    }
    return nullptr;
}

int ParameterForm::end_row(const Section& section) const {
    const QGridLayout* grid = grid_;
    int end = -1;
    std::vector<QWidget*> parts = section.widgets;
    if (section.header != nullptr) {
        parts.push_back(section.header);
    }
    for (QWidget* part : parts) {
        const int index = grid->indexOf(part);
        if (index < 0) {
            continue;
        }
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(index, &r, &c, &rs, &cs);
        end = std::max(end, r + rs);
    }
    return end;
}

QStringList ParameterForm::sections() const {
    QStringList list;
    for (const auto& section : sections_) {
        if (section->header != nullptr) {
            list << section->group;
        }
    }
    return list;
}

QAbstractButton* ParameterForm::section_header(const QString& group) const {
    const Section* section = find_section(group);
    return section != nullptr ? section->header : nullptr;
}

bool ParameterForm::section_folded(const QString& group) const {
    const Section* section = find_section(group);
    return section != nullptr && section->folded;
}

void ParameterForm::fold_section(const QString& group, bool folded) {
    if (Section* section = find_section(group); section != nullptr && section->folded != folded) {
        set_folded(*section, folded);
    }
}

QString ParameterForm::section_of_parameter(const QString& identifier) const {
    const Section* section = section_of(identifier.toStdString());
    return section != nullptr && section->header != nullptr ? section->group : QString();
}

void ParameterForm::set_section_summary(const QString& group, const QString& summary) {
    if (Section* section = find_section(group); section != nullptr) {
        static_cast<SectionTitle*>(section->header)->set_summary(summary);
        describe(*section);
    }
}

void ParameterForm::describe(Section& section) {
    // Whether it is folded and how to change that, then what it holds.
    auto* header = static_cast<SectionTitle*>(section.header);
    QString description = section.folded ? tr("Folded; Space or Enter shows its settings.")
                                         : tr("Open; Space or Enter folds its settings away.");
    if (!header->summary().isEmpty()) {
        description += QLatin1Char(' ') + header->summary();
    }
    header->setAccessibleDescription(description);
}

QString ParameterForm::section_summary(const QString& group) const {
    const Section* section = find_section(group);
    return section != nullptr ? static_cast<SectionTitle*>(section->header)->summary() : QString();
}

void ParameterForm::hide_section(const QString& group, bool hidden) {
    Section* section = find_section(group);
    if (section == nullptr || section->hidden == hidden) {
        return;
    }
    section->hidden = hidden;
    section->header->setVisible(!hidden);
    for (QWidget* widget : section->widgets) {
        widget->setVisible(!hidden && !section->folded &&
                           !widget->property(unused_hidden_property).toBool());
    }
    rows_changed();
}

void ParameterForm::hide_parameter(const QString& identifier) {
    for (const auto& control : controls_) {
        if (to_qstring(control->parameter->identifier) != identifier) {
            continue;
        }
        // As a row that the values do not use, which nothing shows again: the parameter has no
        // condition that would.
        for (QWidget* widget : control->widgets) {
            widget->setProperty(unused_hidden_property, true);
            widget->setVisible(false);
        }
        rows_changed();
        emit layout_changed();
        return;
    }
}

bool ParameterForm::section_hidden(const QString& group) const {
    const Section* section = find_section(group);
    return section != nullptr && section->hidden;
}

QStringList ParameterForm::sections_folded_for_room() const {
    QStringList groups;
    const QString process = to_qstring(declaration_.identifier);
    for (const auto& section : sections_) {
        if (section->header == nullptr || !section->folded || !section->folded_at_first) {
            continue;
        }
        const bool advanced =
            std::any_of(section->parameters.begin(), section->parameters.end(),
                        [](const ParameterDeclaration* parameter) { return parameter->advanced; });
        if (!advanced && !(memory_ != nullptr && memory_->folded(process, section->group))) {
            groups.push_back(section->group);
        }
    }
    return groups;
}

void ParameterForm::fold_all_sections(bool folded) {
    for (const auto& section : sections_) {
        if (section->header != nullptr && section->folded != folded) {
            set_folded(*section, folded);
        }
    }
}

void ParameterForm::unfold_changed_sections() {
    const ParameterSet values = parameters();
    const ParameterSet defaults(declaration_);
    for (const auto& section : sections_) {
        if (section->header == nullptr || !section->folded) {
            continue;
        }
        if (std::any_of(section->parameters.begin(), section->parameters.end(),
                        [&](const ParameterDeclaration* parameter) {
                            return values.value(parameter->identifier) !=
                                   defaults.value(parameter->identifier);
                        })) {
            set_folded(*section, false);
        }
    }
}

void ParameterForm::remember_sections(SectionMemory& memory) {
    memory_ = &memory;
    const QString process = to_qstring(declaration_.identifier);
    for (const auto& section : sections_) {
        if (section->header == nullptr) {
            continue;
        }
        if (const std::optional<bool> folded = memory.folded(process, section->group);
            folded && *folded != section->folded) {
            set_folded(*section, *folded);
        }
    }
}

void ParameterForm::toggle_by_user(Section& section) {
    // The rows below the section slide to their new places while it opens or closes; what lies
    // above it stays. Where the rows scroll already, the fold is at once.
    const bool transition = section.header != nullptr && !rows_scroll();
    const int before = rows_->sizeHint().height();
    if (transition) {
        transition_->prepare(
            section.header->mapTo(area_->viewport(), QPoint(0, section.header->height())).y());
    }
    set_folded(section, !section.folded);
    if (transition) {
        transition_->start(std::abs(rows_->sizeHint().height() - before), !section.folded);
    }
    if (memory_ != nullptr) {
        memory_->remember(to_qstring(declaration_.identifier), section.group, section.folded);
    }
    if (scrolling_ && !section.folded) {
        // Where the window has no room left for the section, the rows scroll: the section comes
        // into view once the window has its new height, which its host gives it after this.
        QMetaObject::invokeMethod(
            this, [this, group = section.group] { show_section_rows(group); },
            Qt::QueuedConnection);
    }
}

void ParameterForm::set_folded(Section& section, bool folded) {
    if (section.header == nullptr) {
        return;
    }
    section.folded = folded;
    auto* header = static_cast<SectionTitle*>(section.header);
    // Right while folded, down while open, as the chevrons of the layers panel's groups.
    header->set_open(!folded);
    describe(section);
    for (QWidget* widget : section.widgets) {
        widget->setVisible(!folded && !section.hidden &&
                           !widget->property(unused_hidden_property).toBool());
    }
    // A folded editor gives up the height it would take beyond its needs.
    QGridLayout* grid = grid_;
    for (QWidget* editor : section.stretching) {
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(grid->indexOf(editor), &r, &c, &rs, &cs);
        grid->setRowStretch(r, folded ? 0 : 1);
    }
    rows_changed();
    emit sections_toggled();
}

void ParameterForm::rows_changed() {
    grid_->invalidate();
    // The area grows with the room while an open row does (a curve), as the rows themselves.
    area_->setSizePolicy(QSizePolicy::Preferred, (grid_->expandingDirections() & Qt::Vertical) != 0
                                                     ? QSizePolicy::Expanding
                                                     : QSizePolicy::Preferred);
    area_->updateGeometry();
}

bool ParameterForm::gains_from_room() const {
    return (layout()->expandingDirections() & Qt::Vertical) != 0;
}

void ParameterForm::allow_scrolling() {
    scrolling_ = true;
    static_cast<RowsArea*>(area_)->set_scrolling(true);
    measure_unfolded_width();
    updateGeometry();
}

void ParameterForm::show_section_rows(const QString& group) {
    const Section* section = find_section(group);
    if (section == nullptr || section->folded) {
        return;
    }
    // As much of the section as fits, its header first.
    if (!section->widgets.empty()) {
        area_->ensureWidgetVisible(section->widgets.back(), 0, 0);
    }
    area_->ensureWidgetVisible(section->header, 0, 0);
}

bool ParameterForm::rows_scroll() const { return area_->verticalScrollBar()->maximum() > 0; }

void ParameterForm::set_leading_line(QWidget* line) {
    line->setParent(rows_);
    rows_stack_->insertWidget(0, line);
    rows_changed();
}

void ParameterForm::set_trailing_part(QWidget* part) {
    trailing_part_ = part;
    part->setParent(rows_);
    rows_stack_->addWidget(part);
    rows_changed();
    // The area scrolls to what Tab reaches within it.
    QWidget* last = nullptr;
    std::vector<QWidget*> parts;
    for (QWidget* widget = nextInFocusChain(); widget != this;
         widget = widget->nextInFocusChain()) {
        if ((widget->focusPolicy() & Qt::TabFocus) == 0) {
            continue;
        }
        if (part->isAncestorOf(widget)) {
            parts.push_back(widget);
        } else if (rows_->isAncestorOf(widget)) {
            last = widget;
        }
    }
    for (QWidget* widget : parts) {
        if (last != nullptr) {
            setTabOrder(last, widget);
        }
        last = widget;
    }
}

void ParameterForm::show_trailing_part(QWidget* from) {
    if (trailing_part_ == nullptr || from == nullptr) {
        return;
    }
    if (!isVisible()) {
        awaited_part_ = from;
        return;
    }
    QScrollBar& bar = *area_->verticalScrollBar();
    const int end = trailing_part_->mapTo(rows_, QPoint(0, trailing_part_->height())).y();
    const int start = from->mapTo(rows_, QPoint(0, 0)).y();
    bar.setValue(std::min(std::max(bar.value(), end - area_->viewport()->height()), start));
}

void ParameterForm::show_first_row() {
    awaited_part_ = nullptr;
    area_->verticalScrollBar()->setValue(0);
}

void ParameterForm::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (awaited_part_ != nullptr) {
        // Once the window has the height its host gives it.
        QMetaObject::invokeMethod(
            this, [this] { show_trailing_part(std::exchange(awaited_part_, nullptr)); },
            Qt::QueuedConnection);
    }
}

void ParameterForm::measure_unfolded_width() {
    // Widgets hidden by a fold or by the values count, as if the section were open and every
    // row shown, so that the window keeps its width when they show.
    std::vector<QWidget*> folded;
    for (const auto& section : sections_) {
        for (QWidget* widget : section->widgets) {
            if (widget->isHidden() &&
                (section->folded || widget->property(unused_hidden_property).toBool())) {
                folded.push_back(widget);
                widget->setVisible(true);
            }
        }
    }
    // The labels' column as wide as the widest label of any section, so that the controls do not
    // move sideways when a section with a long label folds.
    QGridLayout* grid = grid_;
    int labels = 0;
    for (int index = 0; index < grid->count(); ++index) {
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(index, &r, &c, &rs, &cs);
        QWidget* widget = grid->itemAt(index)->widget();
        if (c == 0 && cs == 1 && widget != nullptr && !widget->isHidden()) {
            labels = std::max(labels, widget->sizeHint().width());
        }
    }
    grid->setColumnMinimumWidth(0, labels);
    grid->invalidate();
    area_->updateGeometry();
    layout()->invalidate();
    unfolded_width_ = layout()->sizeHint().width();
    unfolded_minimum_width_ = layout()->minimumSize().width();
    for (QWidget* widget : folded) {
        widget->setVisible(false);
    }
    grid->invalidate();
    area_->updateGeometry();
    layout()->invalidate();
}

QSize ParameterForm::sizeHint() const {
    QSize size = QWidget::sizeHint();
    size.setWidth(std::max(size.width(), unfolded_width_));
    if (scrolling_ && layout() != nullptr && layout()->hasHeightForWidth() &&
        testAttribute(Qt::WA_Resized)) {
        size.setHeight(layout()->totalHeightForWidth(width()));
    }
    return size;
}

bool ParameterForm::hasHeightForWidth() const {
    return !scrolling_ && QWidget::hasHeightForWidth();
}

void ParameterForm::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // The size hint follows the width while the rows may scroll.
    if (scrolling_ && event->oldSize().width() != event->size().width()) {
        updateGeometry();
    }
}

QSize ParameterForm::minimumSizeHint() const {
    QSize size = QWidget::minimumSizeHint();
    size.setWidth(std::max(size.width(), unfolded_minimum_width_));
    if (scrolling_) {
        // The rows may scroll: the form goes as low as the stretch editor at its least with the
        // rows below it as high as the editor, or as the scroll bar needs if that is more. The
        // form's layout, given less than its own minimum, takes the height from the larger part
        // first, the rows, so that the editor keeps its least height.
        const int rows = area_->minimumSizeHint().height();
        const int editor = stretch_ != nullptr ? stretch_->minimumSizeHint().height() : 0;
        const int least = std::min(
            rows, std::max(editor, area_->verticalScrollBar()->minimumSizeHint().height()));
        size.setHeight(size.height() - rows + least);
    }
    return size;
}

void ParameterForm::watch_fine_adjustment() {
    for (const auto& [widget, text] : fine_->help_texts()) {
        watch_for_help(widget, text);
        if (widget->underMouse()) {
            emit help_requested(text);
        }
    }
}

QLabel* ParameterForm::add_row(const QString& label, QWidget* field,
                               const QString& after_parameter) {
    QGridLayout* grid = grid_;
    Section* target = nullptr;
    for (const auto& section : sections_) {
        if (!section->folded_at_first) {
            target = section.get();
        }
    }
    int at = grid->rowCount();
    // Directly below the row of a parameter, in its section.
    Section* owner =
        after_parameter.isEmpty() ? nullptr : section_of(after_parameter.toStdString());
    QWidget* control = owner != nullptr ? rows_->findChild<QWidget*>(after_parameter) : nullptr;
    while (control != nullptr && control != rows_ && grid->indexOf(control) < 0) {
        control = control->parentWidget();
    }
    if (control != nullptr && control != rows_) {
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(grid->indexOf(control), &r, &c, &rs, &cs);
        target = owner;
        at = r + rs;
    } else if (target != nullptr) {
        at = end_row(*target);
    } else {
        // Every section starts folded: rows of their own above them.
        if (!sections_.empty()) {
            int r = 0;
            int c = 0;
            int rs = 0;
            int cs = 0;
            grid->getItemPosition(grid->indexOf(sections_.front()->header), &r, &c, &rs, &cs);
            at = r;
        }
        sections_.insert(sections_.begin(), std::make_unique<Section>());
        target = sections_.front().get();
    }
    // The rows from there on move down by one.
    struct Placed {
        QLayoutItem* item;
        int row, column, rows, columns;
    };
    std::vector<Placed> moved;
    for (int index = grid->count() - 1; index >= 0; --index) {
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(index, &r, &c, &rs, &cs);
        if (r >= at) {
            moved.push_back(Placed{grid->takeAt(index), r, c, rs, cs});
        }
    }
    for (int r = grid->rowCount(); r > at; --r) {
        grid->setRowStretch(r, grid->rowStretch(r - 1));
    }
    grid->setRowStretch(at, 0);
    for (const Placed& placed : moved) {
        grid->addItem(placed.item, placed.row + 1, placed.column, placed.rows, placed.columns,
                      placed.item->alignment());
    }
    // The keyboard reaches the field after the row above it, where it is shown, although it was
    // made after the form's own rows.
    QWidget* before = nullptr;
    for (int index = 0; index < grid->count(); ++index) {
        int r = 0;
        int c = 0;
        int rs = 0;
        int cs = 0;
        grid->getItemPosition(index, &r, &c, &rs, &cs);
        QWidget* widget = grid->itemAt(index)->widget();
        if (widget == nullptr || r >= at || (widget->focusPolicy() & Qt::TabFocus) == 0) {
            continue;
        }
        int before_row = -1;
        int before_column = -1;
        if (before != nullptr) {
            grid->getItemPosition(grid->indexOf(before), &before_row, &before_column, &rs, &cs);
        }
        if (r > before_row || (r == before_row && c > before_column)) {
            before = widget;
        }
    }
    auto* text = new QLabel(label, this);
    text->setBuddy(field);
    field->setParent(rows_);
    grid->addWidget(text, at, 0);
    grid->addWidget(field, at, 1, 1, 2);
    target->widgets.insert(target->widgets.end(), {text, field});
    text->setVisible(!target->folded);
    field->setVisible(!target->folded);
    // Only a field without parts of its own that take the focus moves as a whole.
    const QList<QWidget*> parts = field->findChildren<QWidget*>();
    if (before != nullptr && std::none_of(parts.begin(), parts.end(), [](const QWidget* part) {
            return !part->isWindow() && (part->focusPolicy() & Qt::TabFocus) != 0;
        })) {
        setTabOrder(before, field);
    }
    measure_unfolded_width();
    return text;
}

ParameterForm::~ParameterForm() {
    // The controls are destroyed after the members of the form; what they signal on the way
    // (losing the focus ends editing) must not reach the form any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

int ParameterForm::add_control(const ParameterDeclaration& parameter, QGridLayout& grid, int row) {
    int rows = 1;
    auto control = std::make_unique<Control>();
    control->parameter = &parameter;
    Control* const raw = control.get();
    const QString identifier = to_qstring(parameter.identifier);
    // A row of a single channel's stretch, which shows only while the stretch editor edits that
    // channel, has the label and help of the row of all channels in its place, so that the
    // labels' column and the window keep their size; its own label is its accessible name, its
    // own help its accessible description.
    const ParameterDeclaration& row_parameter = shown_parameter(parameter);
    const bool percent = multiscale_ && parameter.identifier.ends_with("_reduction");
    const QString help = percent ? tr("Noise reduction at %1. Removes up to 100 % of the "
                                      "noise below the threshold and protects stars. "
                                      "Requires a threshold above zero.")
                                       .arg(to_qstring(parameter.label))
                                 : help_text(row_parameter);
    const QString label_text = to_qstring(row_parameter.label);
    const auto add_label = [&](QWidget* buddy) {
        auto* label = new QLabel(label_text, this);
        label->setAccessibleName(to_qstring(parameter.label));
        label->setObjectName(identifier + QStringLiteral("_label"));
        label->setBuddy(buddy);
        grid.addWidget(label, row, 0);
        watch_for_help(label, help);
        raw->widgets.push_back(label);
    };
    // A label on a row of its own, above an editor that takes the whole width.
    const auto add_label_above = [&](QWidget* buddy) {
        auto* label = new QLabel(label_text, this);
        label->setAccessibleName(to_qstring(parameter.label));
        label->setObjectName(identifier + QStringLiteral("_label"));
        label->setBuddy(buddy);
        grid.addWidget(label, row, 0, 1, 3);
        watch_for_help(label, help);
        raw->widgets.push_back(label);
        return label;
    };

    std::visit(
        [&](const auto& kind) {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, RealParameter>) {
                auto* spin = new RealSpinBox(this);
                spin->setObjectName(identifier);
                const double factor = percent ? 100.0 : 1.0;
                spin->minimum_positive = kind.minimum_positive * factor;
                spin->setDecimals(percent ? 0 : kind.decimals);
                spin->setRange(kind.minimum * factor, kind.maximum * factor);
                spin->setSingleStep(kind.step * factor);
                spin->setSuffix(percent ? QStringLiteral(" %") : unit_suffix(kind.unit));
                if (kind.scale == ControlScale::logarithmic) {
                    spin->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
                }
                spin->setValue(kind.default_value * factor);
                // The digits of all rows line up at the right of their column.
                spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                const SliderScale scale(kind.minimum, kind.maximum, kind.step, kind.scale,
                                        kind.minimum_positive);
                auto* slider = new QSlider(Qt::Horizontal, this);
                slider->setObjectName(identifier + QStringLiteral("_slider"));
                slider->setRange(0, scale.positions());
                slider->setValue(scale.position(kind.default_value));
                if (multiscale_) {
                    multiscale_->add_field(parameter, spin, slider);
                    rows = 0;
                } else {
                    add_label(spin);
                    grid.addWidget(spin, row, 1);
                    grid.addWidget(slider, row, 2);
                    number_fields_.push_back(spin);
                }
                raw->widgets.insert(raw->widgets.end(), {slider, spin});
                watch_for_help(slider, help);
                watch_for_help(spin, help);
                // The spin box holds the value. A slider move sets it (rounded to the declared
                // decimals) and the slider stays where it was put; a change in the spin box
                // moves the slider without sending the value back, which would round it to a
                // slider position.
                auto from_slider = std::make_shared<bool>(false);
                connect(slider, &QSlider::valueChanged, spin,
                        [spin, scale, from_slider, factor](int p) {
                            *from_slider = true;
                            spin->setValue(scale.value(p) * factor);
                            *from_slider = false;
                        });
                connect(spin, &QDoubleSpinBox::valueChanged, this,
                        [this, slider, scale, from_slider, factor](double v) {
                            if (!*from_slider) {
                                const QSignalBlocker blocker(slider);
                                slider->setValue(scale.position(v / factor));
                            }
                            notify_changed();
                        });
                // The editor's own signal: the spin box reports only text it accepts. A window may
                // name the least value with a word (setSpecialValueText), such as "Automatic" for
                // 0: that word is the value.
                raw->recheck = [this, raw, spin] {
                    const bool named = !spin->specialValueText().isEmpty() &&
                                       spin->cleanText() == spin->specialValueText();
                    update_problem(*raw, named ? number_locale().toString(spin->minimum())
                                               : spin->cleanText());
                };
                connect(spin->findChild<QLineEdit*>(), &QLineEdit::textChanged, this,
                        [raw] { raw->recheck(); });
                connect(spin, &QAbstractSpinBox::editingFinished, this, [raw] { raw->recheck(); });
                // A value set from outside, exactly, with the rounded value the spin box shows
                // for it: the parameter keeps the exact value while the spin box shows that.
                auto exact = std::make_shared<std::optional<std::pair<double, double>>>();
                // Once the spin box shows another value the exact one is gone for good, also
                // when the user comes back to the value it was shown as.
                connect(spin, &QDoubleSpinBox::valueChanged, this, [exact](double shown) {
                    if (*exact && shown != (*exact)->second) {
                        exact->reset();
                    }
                });
                raw->value = [spin, kind, exact, factor] {
                    if (*exact && spin->value() == (*exact)->second) {
                        return ParameterValue((*exact)->first);
                    }
                    // The spin box may round its range to the decimals it shows.
                    return ParameterValue(
                        std::clamp(spin->value() / factor, kind.minimum, kind.maximum));
                };
                raw->set_value = [this, raw, spin, exact, factor](const ParameterValue& value) {
                    const ParameterValue before = raw->value();
                    const double number = std::get<double>(value);
                    spin->setValue(number * factor);
                    *exact = std::pair{number, spin->value()};
                    if (raw->value() != before) {
                        notify_changed();
                    }
                };
            } else if constexpr (std::is_same_v<Kind, IntegerParameter>) {
                auto* spin = new IntegerSpinBox(this);
                spin->setObjectName(identifier);
                spin->setRange(to_int(kind.minimum), to_int(kind.maximum));
                spin->setSingleStep(to_int(kind.step));
                spin->setSuffix(unit_suffix(kind.unit));
                spin->setValue(to_int(kind.default_value));
                const SliderScale scale(static_cast<double>(kind.minimum),
                                        static_cast<double>(kind.maximum),
                                        static_cast<double>(kind.step), kind.scale);
                auto* slider = new QSlider(Qt::Horizontal, this);
                slider->setObjectName(identifier + QStringLiteral("_slider"));
                slider->setRange(0, scale.positions());
                slider->setValue(scale.position(static_cast<double>(kind.default_value)));
                spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                add_label(spin);
                grid.addWidget(spin, row, 1);
                grid.addWidget(slider, row, 2);
                number_fields_.push_back(spin);
                raw->widgets.insert(raw->widgets.end(), {slider, spin});
                watch_for_help(slider, help);
                watch_for_help(spin, help);
                auto from_slider = std::make_shared<bool>(false);
                connect(slider, &QSlider::valueChanged, spin,
                        [spin, scale, from_slider, minimum = kind.minimum, maximum = kind.maximum,
                         step = kind.step](int p) {
                            *from_slider = true;
                            spin->setValue(
                                to_int(on_step_grid(scale.value(p), minimum, maximum, step)));
                            *from_slider = false;
                        });
                connect(spin, &QSpinBox::valueChanged, this,
                        [this, slider, scale, from_slider](int v) {
                            if (!*from_slider) {
                                const QSignalBlocker blocker(slider);
                                slider->setValue(scale.position(static_cast<double>(v)));
                            }
                            notify_changed();
                        });
                // A window may name the least value with a word (setSpecialValueText), such as
                // "whole frame" for 0: that word is the value.
                raw->recheck = [this, raw, spin] {
                    const bool named = !spin->specialValueText().isEmpty() &&
                                       spin->cleanText() == spin->specialValueText();
                    update_problem(*raw,
                                   named ? QString::number(spin->minimum()) : spin->cleanText());
                };
                connect(spin->findChild<QLineEdit*>(), &QLineEdit::textChanged, this,
                        [raw] { raw->recheck(); });
                connect(spin, &QAbstractSpinBox::editingFinished, this, [raw] { raw->recheck(); });
                // As for reals: a value beyond what the spin box holds stays exact.
                auto exact = std::make_shared<std::optional<std::pair<std::int64_t, int>>>();
                raw->value = [spin, exact] {
                    if (*exact && spin->value() == (*exact)->second) {
                        return ParameterValue((*exact)->first);
                    }
                    return ParameterValue(std::int64_t{spin->value()});
                };
                raw->set_value = [this, raw, spin, exact](const ParameterValue& value) {
                    const ParameterValue before = raw->value();
                    const std::int64_t number = std::get<std::int64_t>(value);
                    spin->setValue(to_int(number));
                    *exact = std::pair{number, spin->value()};
                    if (raw->value() != before) {
                        notify_changed();
                    }
                };
            } else if constexpr (std::is_same_v<Kind, BooleanParameter>) {
                auto* box = new QCheckBox(to_qstring(parameter.label), this);
                box->setObjectName(identifier);
                box->setChecked(kind.default_value);
                // From the column of the numbers on; the box carries its label.
                grid.addWidget(box, row, 1, 1, 2);
                raw->widgets.push_back(box);
                watch_for_help(box, help);
                connect(box, &QCheckBox::toggled, this, [this] { notify_changed(); });
                raw->value = [box] { return ParameterValue(box->isChecked()); };
                raw->set_value = [box](const ParameterValue& value) {
                    box->setChecked(std::get<bool>(value));
                };
            } else if constexpr (std::is_same_v<Kind, PointListParameter>) {
                if (kind.stage) {
                    rows = add_target_control(*raw, grid, row);
                    return;
                }
                auto* editor = new CurveEditor(parameter, this);
                raw->curve = editor;
                QLabel* label = add_label_above(editor->plot());
                grid.addWidget(editor, row + 1, 0, 1, 3);
                grid.setRowStretch(row + 1, 1);
                raw->widgets.push_back(editor);
                rows = 2;
                watch_for_help(editor, help);
                watch_for_help(editor->plot(), help);
                watch_for_help(editor->x_box(),
                               tr("x: the x of the selected point; it stays between the x of "
                                  "the points beside it."));
                watch_for_help(editor->y_box(), tr("y: the y of the selected point."));
                watch_for_help(editor->examples_button(),
                               tr("Examples: replaces the points with one of these curves."));
                watch_for_help(editor->reset_button(),
                               tr("Default: sets the points back to their default."));
                watch_for_help(editor->marker_button(),
                               tr("Pointer: marks the samples of the pixel under the pointer in "
                                  "the image window on the curve, a line per channel."));
                connect(editor, &CurveEditor::changed, this, [this] { notify_changed(); });
                connect(editor, &CurveEditor::refused, this, [this, label](const QString& reason) {
                    emit help_requested(label->text() + QStringLiteral(": ") + reason);
                });
                raw->value = [editor] { return ParameterValue(editor->value()); };
                raw->set_value = [this, editor](const ParameterValue& value) {
                    const PointList& points = std::get<PointList>(value);
                    if (editor->value() != points) {
                        editor->set_value(points);
                        notify_changed();
                    }
                };
            } else if constexpr (std::is_same_v<Kind, TextParameter>) {
                if (kind.settled) {
                    // What the process settled itself (the imported curves kept with the
                    // settings): no row; the value given is kept as it is.
                    rows = 0;
                    auto text = std::make_shared<std::string>(kind.default_value);
                    raw->value = [text] { return ParameterValue(*text); };
                    raw->set_value = [this, text](const ParameterValue& value) {
                        if (*text != std::get<std::string>(value)) {
                            *text = std::get<std::string>(value);
                            notify_changed();
                        }
                    };
                    return;
                }
                if (kind.names_image) {
                    add_image_chooser(*raw, help, grid, row);
                    return;
                }
                if (kind.names_images) {
                    add_image_list(*raw, help, grid, row);
                    rows = 2;
                    return;
                }
                if (kind.holds_matrix) {
                    add_matrix_editor(*raw, help, grid, row);
                    rows = 2;
                    return;
                }
                auto* editor = new ExpressionEditor(parameter, this);
                raw->expression = editor;
                add_label_above(editor->text_edit());
                grid.addWidget(editor, row + 1, 0, 1, 3);
                raw->widgets.push_back(editor);
                rows = 2;
                watch_for_help(editor, help);
                watch_for_help(editor->text_edit(), help);
                watch_for_help(editor->examples_button(),
                               tr("Examples: replaces the text with one of these."));
                if (editor->reference_button() != nullptr) {
                    watch_for_help(editor->reference_button(),
                                   tr("Reference: lists the names, functions and operators the "
                                      "text can use. A double click on a name or function "
                                      "writes it into the text."));
                    watch_for_help(editor->reference(),
                                   tr("Reference: a double click on a name or function writes "
                                      "it into the text at the cursor."));
                }
                connect(editor, &ExpressionEditor::layout_changed, this,
                        &ParameterForm::layout_changed);
                // The last text the parameter accepts, which a text the engine refuses (such as
                // one that is too long) leaves as the value.
                auto accepted = std::make_shared<std::string>(kind.default_value);
                raw->value = [this, editor, accepted, &parameter] {
                    std::string text = editor->text();
                    if (text != *accepted && value_problem(parameter, text).isEmpty()) {
                        *accepted = std::move(text);
                    }
                    return ParameterValue(*accepted);
                };
                raw->recheck = [this, raw, editor, &parameter] {
                    const QString problem = value_problem(parameter, editor->text());
                    if (problem != raw->problem) {
                        raw->problem = problem;
                        notify_changed();
                    }
                };
                connect(editor, &ExpressionEditor::changed, this, [this, raw] {
                    raw->recheck();
                    notify_changed();
                });
                raw->set_value = [this, editor](const ParameterValue& value) {
                    const std::string& text = std::get<std::string>(value);
                    if (editor->text() != text) {
                        editor->set_text(text);
                        notify_changed();
                    }
                };
            } else if (targets_ != nullptr && targets_input_choice() == parameter.identifier) {
                // The choice of the target whose curve the first list gives: the editor's
                // buttons take its place. It is always given as its default; a set that names
                // another target has its first list's points moved to that target's list.
                rows = 0;
                raw->value = [default_value = kind.default_value] {
                    return ParameterValue(default_value);
                };
                raw->set_value = [this,
                                  default_value = kind.default_value](const ParameterValue& value) {
                    const std::string& option = std::get<std::string>(value);
                    if (option != default_value) {
                        targets_->move_first_to(option);
                        notify_changed();
                    }
                };
            } else if (has_groups(kind)) {
                add_label(add_two_step_choice(*raw, kind, help, grid, row));
            } else {
                static_assert(std::is_same_v<Kind, ChoiceParameter>);
                auto* combo = new QComboBox(this);
                combo->setObjectName(identifier);
                // The options as they are now; a value that is not among them (a curve that was
                // removed) stays shown, marked, until another is chosen.
                const auto fill = [this, combo, choice = kind, raw](const QString& keep) {
                    const QSignalBlocker blocker(combo);
                    combo->clear();
                    // Options of a long list under the titles of their groups (such as the
                    // makers of cameras), and a search for a part of a label.
                    const std::vector<ChoiceOption> options = choice_options(choice);
                    for (const ChoiceOption& option : options) {
                        // A hidden option only while it is the value.
                        if (!option_offered(option) && to_qstring(option.identifier) != keep) {
                            continue;
                        }
                        combo->addItem(to_qstring(option.label), to_qstring(option.identifier));
                        combo->setItemData(combo->count() - 1, to_qstring(option.help),
                                           Qt::ToolTipRole);
                    }
                    if (options.size() > searchable_options) {
                        make_searchable(*combo);
                    }
                    int index = combo->findData(keep);
                    raw->problem.clear();
                    combo->setProperty(missing_property, QString());
                    // A value that is valid without being listed shows as a hidden option does.
                    if (index < 0 && !keep.isEmpty() && choice.unlisted_option) {
                        if (const auto unlisted = choice.unlisted_option(keep.toStdString())) {
                            combo->addItem(to_qstring(unlisted->label), keep);
                            combo->setItemData(combo->count() - 1, to_qstring(unlisted->help),
                                               Qt::ToolTipRole);
                            index = combo->count() - 1;
                        }
                    }
                    if (index < 0 && !keep.isEmpty() && choice.current_options) {
                        combo->addItem(tr("%1 (not available)").arg(keep), keep);
                        index = combo->count() - 1;
                        combo->setProperty(missing_property, keep);
                        raw->problem =
                            value_problem(*raw->parameter, ParameterValue(keep.toStdString()));
                    }
                    combo->setCurrentIndex(index);
                };
                fill(to_qstring(kind.default_value));
                add_label(combo);
                grid.addWidget(combo, row, 1, 1, 2);
                raw->widgets.push_back(combo);
                watch_for_help(combo, help);
                connect(combo, &QComboBox::currentIndexChanged, this, [this, combo, raw] {
                    // Another option chosen in place of one that is not available.
                    if (!raw->problem.isEmpty() &&
                        combo->currentData().toString() !=
                            combo->property(missing_property).toString()) {
                        raw->problem.clear();
                    }
                    // The user chose an option meant with other values (ChoiceOption::also_sets).
                    if (!setting_) {
                        set_companions(*raw->parameter, combo->currentData().toString());
                    }
                    notify_changed();
                });
                raw->value = [combo, raw] {
                    // An option that is not available gives the last value that is: the default.
                    if (!raw->problem.isEmpty()) {
                        return raw->parameter->default_value();
                    }
                    return ParameterValue(combo->currentData().toString().toStdString());
                };
                raw->set_value = [this, raw, fill](const ParameterValue& value) {
                    const ParameterValue before = raw->value();
                    fill(QString::fromStdString(std::get<std::string>(value)));
                    if (raw->value() != before) {
                        notify_changed();
                    }
                };
                if (kind.current_options) {
                    raw->refresh = [fill, combo] { fill(combo->currentData().toString()); };
                }
            }
        },
        parameter.kind);
    if (&row_parameter != &parameter) {
        for (QWidget* widget : raw->widgets) {
            widget->setAccessibleDescription(help_text(parameter));
        }
    }
    controls_.push_back(std::move(control));
    return rows;
}

const ParameterDeclaration&
ParameterForm::shown_parameter(const ParameterDeclaration& parameter) const {
    if (stretch_ != nullptr && stretch_->has_targets() &&
        stretch_->target_of(parameter.identifier).value_or(StretchTarget::all) !=
            StretchTarget::all) {
        if (const ParameterDeclaration* all =
                declaration_.find_parameter(stretch_->all_channels_parameter(parameter.identifier));
            all != nullptr) {
            return *all;
        }
    }
    return parameter;
}

std::string ParameterForm::targets_input_choice() const {
    if (targets_ == nullptr) {
        return {};
    }
    const auto& first = std::get<PointListParameter>(targets_->target_parameter(0).kind);
    return first.input_choice ? first.input_choice->parameter : std::string();
}

int ParameterForm::add_target_control(Control& control, QGridLayout& grid, int row) {
    const ParameterDeclaration& parameter = *control.parameter;
    int rows = 0;
    if (targets_ == nullptr) {
        // One editor for the lists of all targets, made at the first of them, which follow each
        // other; no label above it, since its buttons name what it edits.
        std::vector<const ParameterDeclaration*> lists;
        bool started = false;
        for (const ParameterDeclaration& declared : declaration_.parameters) {
            const auto* points = std::get_if<PointListParameter>(&declared.kind);
            if (&declared == &parameter) {
                started = true;
            }
            if (!started) {
                continue;
            }
            if (points == nullptr || !points->stage) {
                break;
            }
            lists.push_back(&declared);
        }
        auto* editor = new CurveEditor(declaration_, std::move(lists), this);
        targets_ = editor;
        if (auto* brush = editor->mask_brush()) {
            connect(brush, &MaskBrushTool::edited, this, [this, brush] {
                if (auto* strokes = control_of(mask_strokes_key)) {
                    strokes->set_value(ParameterValue(brush->value()));
                }
            });
            connect(brush, &MaskBrushTool::layout_changed, this, [this] {
                rows_changed();
                emit layout_changed();
            });
        }
        control.curve = editor;
        grid.addWidget(editor, row, 0, 1, 3);
        grid.setRowStretch(row, 1);
        control.widgets.push_back(editor);
        rows = 1;
        const QString plot_help =
            tr("The curve of the target chosen below: a click adds a point, a drag moves it, a "
               "double click removes it. The changed curves of the other targets are drawn pale "
               "behind it.");
        watch_for_help(editor, plot_help);
        watch_for_help(editor->plot(), plot_help);
        watch_for_help(editor->x_box(), tr("x: the x of the selected point; it stays between "
                                           "the x of the points beside it."));
        watch_for_help(editor->y_box(), tr("y: the y of the selected point."));
        watch_for_help(editor->examples_button(),
                       tr("Examples: replaces the points of this curve with one of these."));
        watch_for_help(editor->reset_button(),
                       tr("Reset Curve: sets the curve being edited back to the straight line."));
        watch_for_help(editor->reset_all_button(),
                       tr("Reset All Curves: sets the curves of every target back to the "
                          "straight line; the curve shape stays."));
        watch_for_help(editor->marker_button(),
                       tr("Pointer: marks the samples of the pixel under the pointer in the "
                          "image window on the curve, as the curves before this one leave "
                          "them."));
        connect(editor, &CurveEditor::changed, this, [this] { notify_changed(); });
        if (editor->has_range()) {
            // The handles of the range set its rows; Show Range asks the window for a view.
            connect(editor, &CurveEditor::range_edited, this, &ParameterForm::apply_range);
            connect(editor, &CurveEditor::range_view_changed, this,
                    &ParameterForm::range_view_changed);
            watch_for_help(editor->reset_range_button(),
                           tr("Reset Range keeps manual mask edits and clears the automatic limits."));
            watch_for_help(editor->show_range_button(),
                           tr("Show Range: tints on the image what the range leaves as it is, "
                              "as the selection overlay tints what a selection protects; the "
                              "preview shows the range meanwhile."));
        }
        // Named by the curve being edited, as the label above names a single list.
        connect(editor, &CurveEditor::refused, this, [this, editor](const QString& reason) {
            emit help_requested(to_qstring(editor->target_parameter(editor->target()).label) +
                                QStringLiteral(": ") + reason);
        });
    }
    CurveEditor* const editor = targets_;
    std::size_t index = 0;
    while (index < editor->target_count() && &editor->target_parameter(index) != &parameter) {
        ++index;
    }
    watch_for_help(editor->target_button(index), help_text(parameter));
    // The points the process gets: the straight line for a target the image does not take.
    control.value = [editor, index] { return ParameterValue(editor->applied_value(index)); };
    control.set_value = [this, editor, index](const ParameterValue& value) {
        const PointList& points = std::get<PointList>(value);
        if (editor->target_value(index) != points) {
            editor->set_target_value(index, points);
            notify_changed();
        }
    };
    return rows;
}

QComboBox* ParameterForm::add_two_step_choice(Control& control, const ChoiceParameter& choice,
                                              const QString& help, QGridLayout& grid, int row) {
    const QString identifier = to_qstring(control.parameter->identifier);
    const QString label = to_qstring(control.parameter->label);
    auto* field = new QWidget(this);
    auto* layout = new QHBoxLayout(field);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* first = new QComboBox(field);
    first->setObjectName(identifier + QStringLiteral("_maker"));
    first->setAccessibleName(tr("%1: maker").arg(label));
    first->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    first->setMinimumContentsLength(12);
    auto* second = new QComboBox(field);
    second->setObjectName(identifier);
    second->setAccessibleName(tr("%1: model").arg(label));
    second->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    second->setMinimumContentsLength(18);
    layout->addWidget(first, 2);
    layout->addWidget(second, 3);
    grid.addWidget(field, row, 1, 1, 2);
    control.widgets.push_back(field);
    watch_for_help(first, help);
    watch_for_help(second, help);

    // The options and entries of the latest fill, and the option last chosen per entry, so that
    // going back to a maker finds the model chosen there.
    struct State {
        std::vector<ChoiceOption> options;
        std::vector<FirstStep> steps;
        std::map<QString, QString> last;
    };
    auto state = std::make_shared<State>();
    Control* raw = &control;
    // The second list for the entry of the first, with the value keep chosen, or the entry's
    // option last chosen, or its first.
    const auto fill_second = [this, state, second](int step_index, const QString& keep) {
        const QSignalBlocker blocker(second);
        second->clear();
        if (step_index < 0 || static_cast<std::size_t>(step_index) >= state->steps.size()) {
            return;
        }
        const FirstStep& step = state->steps[static_cast<std::size_t>(step_index)];
        if (step.key == QLatin1String(missing_key)) {
            second->addItem(step.label, keep);
        }
        const bool titles = step.key == QLatin1String(others_key);
        std::optional<std::string> group;
        for (const std::size_t i : step.options) {
            const ChoiceOption& option = state->options[i];
            if (titles && option.group != group) {
                group = option.group;
                add_group_title(*second, option.group.empty() ? tr("Without maker")
                                                              : to_qstring(option.group));
            }
            second->addItem(to_qstring(option.label), to_qstring(option.identifier));
            second->setItemData(second->count() - 1, to_qstring(option.help), Qt::ToolTipRole);
        }
        if (second->count() > static_cast<int>(searchable_options)) {
            make_searchable(*second);
        }
        int index = second->findData(keep);
        if (index < 0) {
            const auto last = state->last.find(step.key);
            index = last != state->last.end() ? second->findData(last->second) : -1;
        }
        for (int i = 0; index < 0 && i < second->count(); ++i) {
            if (second->itemData(i).isValid()) {
                index = i;
            }
        }
        second->setCurrentIndex(index);
        // An option on its own needs no second list.
        second->setVisible(step.options.size() > 1 || titles);
    };
    const auto fill = [this, state, first, raw, choice, fill_second](const QString& keep) {
        const QSignalBlocker blocker(first);
        first->clear();
        state->options = choice_options(choice);
        state->steps = first_steps(state->options, keep.toStdString());
        raw->problem.clear();
        first->setProperty(missing_property, QString());
        int index = -1;
        for (std::size_t s = 0; s < state->steps.size(); ++s) {
            const FirstStep& step = state->steps[s];
            first->addItem(step.label, step.key);
            if (!step.help.isEmpty()) {
                first->setItemData(first->count() - 1, step.help, Qt::ToolTipRole);
            }
            for (const std::size_t i : step.options) {
                if (to_qstring(state->options[i].identifier) == keep) {
                    index = static_cast<int>(s);
                }
            }
        }
        if (index < 0 && !keep.isEmpty() && choice.current_options) {
            // A value that is not among the options (a curve that was removed) stays shown,
            // marked, until another is chosen.
            state->steps.push_back(FirstStep{.key = QString::fromLatin1(missing_key),
                                             .label = tr("%1 (not available)").arg(keep),
                                             .help = {},
                                             .options = {}});
            first->addItem(state->steps.back().label, state->steps.back().key);
            index = first->count() - 1;
            first->setProperty(missing_property, keep);
            raw->problem = value_problem(*raw->parameter, ParameterValue(keep.toStdString()));
        }
        if (first->count() > static_cast<int>(searchable_options)) {
            make_searchable(*first);
        }
        first->setCurrentIndex(index);
        fill_second(index, keep);
    };
    fill(to_qstring(choice.default_value));

    const auto chosen = [this, raw, first, second, state] {
        // Another option chosen in place of one that is not available.
        if (!raw->problem.isEmpty() &&
            second->currentData().toString() != first->property(missing_property).toString()) {
            raw->problem.clear();
        }
        const int step = first->currentIndex();
        if (step >= 0 && static_cast<std::size_t>(step) < state->steps.size() &&
            second->currentData().isValid()) {
            state->last[state->steps[static_cast<std::size_t>(step)].key] =
                second->currentData().toString();
        }
        notify_changed();
    };
    connect(first, &QComboBox::currentIndexChanged, this, [first, fill_second, chosen](int index) {
        fill_second(index, first->property(missing_property).toString());
        chosen();
    });
    connect(second, &QComboBox::currentIndexChanged, this, [chosen] { chosen(); });
    raw->value = [raw, second] {
        // An option that is not available gives the last value that is: the default.
        if (!raw->problem.isEmpty()) {
            return raw->parameter->default_value();
        }
        return ParameterValue(second->currentData().toString().toStdString());
    };
    raw->set_value = [this, raw, fill](const ParameterValue& value) {
        const ParameterValue before = raw->value();
        fill(QString::fromStdString(std::get<std::string>(value)));
        if (raw->value() != before) {
            notify_changed();
        }
    };
    if (choice.current_options) {
        raw->refresh = [fill, first, second] {
            const QString missing = first->property(missing_property).toString();
            fill(missing.isEmpty() ? second->currentData().toString() : missing);
        };
    }
    return first;
}

void ParameterForm::add_image_chooser(Control& control, const QString& help, QGridLayout& grid,
                                      int row) {
    const ParameterDeclaration& parameter = *control.parameter;
    const QString identifier = to_qstring(parameter.identifier);
    auto* combo = new RefreshingComboBox(this);
    combo->setObjectName(identifier);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(16);
    Control* raw = &control;
    // The open images as they are now, and the value kept: "None" for no name (always offered
    // for an image the process can do without), a name that is not open marked.
    const auto* text = std::get_if<TextParameter>(&parameter.kind);
    const bool optional = text != nullptr && text->image_optional;
    const auto fill = [this, combo, optional](const QString& keep) {
        const QSignalBlocker blocker(combo);
        combo->clear();
        if (keep.isEmpty() || optional) {
            combo->addItem(tr("None"), QString());
        }
        const QStringList names = image_names_ ? image_names_() : QStringList();
        for (const QString& name : names) {
            combo->addItem(name, name);
        }
        int index = combo->findData(keep);
        if (index < 0) {
            combo->addItem(tr("%1 (not open)").arg(keep), keep);
            index = combo->count() - 1;
        }
        combo->setCurrentIndex(index);
    };
    fill(QString());
    combo->before_popup = [fill, combo] { fill(combo->currentData().toString()); };
    auto* label = new QLabel(to_qstring(parameter.label), this);
    label->setObjectName(identifier + QStringLiteral("_label"));
    label->setBuddy(combo);
    grid.addWidget(label, row, 0);
    grid.addWidget(combo, row, 1, 1, 2);
    control.widgets.insert(control.widgets.end(), {label, combo});
    watch_for_help(label, help);
    watch_for_help(combo, help);
    connect(combo, &QComboBox::currentIndexChanged, this, [this] { notify_changed(); });
    control.value = [combo] {
        return ParameterValue(combo->currentData().toString().toStdString());
    };
    control.set_value = [this, raw, fill](const ParameterValue& value) {
        const ParameterValue before = raw->value();
        fill(QString::fromStdString(std::get<std::string>(value)));
        if (raw->value() != before) {
            notify_changed();
        }
    };
    control.refresh = [fill, combo] { fill(combo->currentData().toString()); };
}

void ParameterForm::add_image_list(Control& control, const QString& help, QGridLayout& grid,
                                   int row) {
    const ParameterDeclaration& parameter = *control.parameter;
    const QString identifier = to_qstring(parameter.identifier);
    auto* list = new QListWidget(this);
    list->setObjectName(identifier);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    // About six names show at once; more scroll.
    list->setFixedHeight(list->fontMetrics().height() * 6 + 2 * list->frameWidth() + 8);
    // Of a fixed height, so that the window keeps the size of its contents.
    list->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    Control* raw = &control;
    // The names of the value first, ticked, in their order (a name that is not open marked),
    // then the other open images, not ticked.
    const auto fill = [this, list](const std::vector<std::string>& ticked) {
        const QSignalBlocker blocker(list);
        list->clear();
        const QStringList open = image_names_ ? image_names_() : QStringList();
        for (const std::string& name : ticked) {
            const QString text = QString::fromStdString(name);
            auto* item = new QListWidgetItem(
                open.contains(text) ? text : tr("%1 (not open)").arg(text), list);
            item->setData(Qt::UserRole, text);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Checked);
        }
        for (const QString& name : open) {
            if (std::find(ticked.begin(), ticked.end(), name.toStdString()) != ticked.end()) {
                continue;
            }
            auto* item = new QListWidgetItem(name, list);
            item->setData(Qt::UserRole, name);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Unchecked);
        }
    };
    const auto ticked = [list] {
        std::vector<std::string> names;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                names.push_back(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        return names;
    };
    fill({});
    auto* label = new QLabel(to_qstring(parameter.label), this);
    label->setObjectName(identifier + QStringLiteral("_label"));
    label->setBuddy(list);
    grid.addWidget(label, row, 0, 1, 3);
    grid.addWidget(list, row + 1, 0, 1, 3);
    control.widgets.insert(control.widgets.end(), {label, list});
    watch_for_help(label, help);
    watch_for_help(list, help);
    connect(list, &QListWidget::itemChanged, this, [this] { notify_changed(); });
    control.value = [ticked] { return ParameterValue(field_names_text(ticked())); };
    control.set_value = [this, raw, fill](const ParameterValue& value) {
        const ParameterValue before = raw->value();
        fill(field_names(std::get<std::string>(value)));
        if (raw->value() != before) {
            notify_changed();
        }
    };
    control.refresh = [fill, ticked] { fill(ticked()); };
}

void ParameterForm::add_matrix_editor(Control& control, const QString& help, QGridLayout& grid,
                                      int row) {
    const ParameterDeclaration& parameter = *control.parameter;
    const QString identifier = to_qstring(parameter.identifier);
    auto* editor = new MatrixEditor(parameter, this);
    control.matrix = editor;
    auto* label = new QLabel(to_qstring(parameter.label), this);
    label->setObjectName(identifier + QStringLiteral("_label"));
    label->setBuddy(editor->rows_box());
    grid.addWidget(label, row, 0, 1, 3);
    grid.addWidget(editor, row + 1, 0, 1, 3);
    control.widgets.insert(control.widgets.end(), {label, editor});
    watch_for_help(label, help);
    watch_for_help(editor, help);
    watch_for_help(editor->rows_box(),
                   tr("Rows: the number of rows of the matrix, odd. More rows add zeros above "
                      "and below, fewer cut as many above as below, so that the centre stays."));
    watch_for_help(editor->columns_box(),
                   tr("Columns: the number of columns of the matrix, odd. More columns add zeros "
                      "left and right, fewer cut as many left as right, so that the centre "
                      "stays."));
    watch_for_help(editor->templates_button(),
                   tr("Templates: replaces the matrix with one of these well-known filters."));
    watch_for_help(editor->text_switch(),
                   tr("Text: shows the matrix as text, a row per line and the numbers separated "
                      "by spaces, and back as a grid. A text with a mistake can only be shown as "
                      "text."));
    const QString field_help =
        tr("A weight of the matrix; the framed field in bold is the centre. Tab and the arrow "
           "keys go from field to field; a table pasted into a field replaces the matrix.");
    for (std::size_t r = 0; r < convolution_matrix_largest_side; ++r) {
        for (std::size_t c = 0; c < convolution_matrix_largest_side; ++c) {
            watch_for_help(editor->cell(r, c), field_help);
        }
    }
    watch_for_help(editor->text_editor()->text_edit(), help);
    watch_for_help(editor->sum_label(),
                   tr("Sum of the weights: with Keep brightness the weights are divided by it, "
                      "unless it is about 0, as for an edge filter."));
    Control* raw = &control;
    // The last text the parameter accepts, which a text the engine refuses (such as one that is
    // too long) leaves as the value.
    auto accepted =
        std::make_shared<std::string>(std::get<TextParameter>(parameter.kind).default_value);
    control.value = [this, editor, accepted, &parameter] {
        std::string text = editor->text();
        if (text != *accepted && value_problem(parameter, text).isEmpty()) {
            *accepted = std::move(text);
        }
        return ParameterValue(*accepted);
    };
    control.recheck = [this, raw, editor, &parameter] {
        const QString problem = value_problem(parameter, editor->text());
        if (problem != raw->problem) {
            raw->problem = problem;
            notify_changed();
        }
    };
    connect(editor, &MatrixEditor::changed, this, [this, raw] {
        raw->recheck();
        notify_changed();
    });
    control.set_value = [this, editor](const ParameterValue& value) {
        const std::string& text = std::get<std::string>(value);
        if (editor->text() != text) {
            editor->set_text(text);
            notify_changed();
        }
    };
}

void ParameterForm::set_image_source(
    std::function<std::shared_ptr<const Image>(const QString&)> source) {
    if (kernel_view_ != nullptr) {
        kernel_view_->set_image_source(std::move(source));
        kernel_view_->show_parameters(parameters());
    }
}

void ParameterForm::set_image_names(std::function<QStringList()> names) {
    image_names_ = std::move(names);
    for (const auto& control : controls_) {
        const auto* text = std::get_if<TextParameter>(&control->parameter->kind);
        if (text != nullptr && (text->names_image || text->names_images) && control->refresh) {
            control->refresh();
        }
    }
}

QStringList ParameterForm::image_names() const {
    return image_names_ ? image_names_() : QStringList();
}

void ParameterForm::set_inserted_entries(const QString& title,
                                         const QList<InsertedEntry>& entries) {
    for (const auto& control : controls_) {
        if (control->expression != nullptr) {
            control->expression->set_inserted_entries(title, entries);
        }
    }
}

QString ParameterForm::help_text(const ParameterDeclaration& parameter) {
    const QString start =
        to_qstring(parameter.label) + QStringLiteral(": ") + to_qstring(parameter.help);
    const auto text = [&](const ParameterValue& value) {
        return to_qstring(parameter_value_text(parameter, value));
    };
    return std::visit(
        [&](const auto& kind) -> QString {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, BooleanParameter>) {
                return start + QLatin1Char(' ') +
                       (kind.default_value ? tr("On by default.") : tr("Off by default."));
            } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                return start;
            } else if constexpr (std::is_same_v<Kind, PointListParameter>) {
                return start + QLatin1Char(' ') +
                       tr("Click to add a point and drag it; double-click or Delete removes "
                          "it. The arrow keys move the selected point (with Shift in fine "
                          "steps), Ctrl+Left and Ctrl+Right select another.");
            } else if constexpr (std::is_same_v<Kind, TextParameter>) {
                if (kind.names_image) {
                    return start + QLatin1Char(' ') + tr("The list holds the images open now.");
                }
                if (kind.names_images) {
                    return start + QLatin1Char(' ') +
                           tr("Tick the images in the list, which holds those open now.");
                }
                return start + QLatin1Char(' ') +
                       tr("Mistakes are underlined as you type, and the line below says what "
                          "is wrong.");
            } else {
                const QString unit = unit_suffix(kind.unit);
                if constexpr (std::is_same_v<Kind, RealParameter>) {
                    if (kind.minimum_positive > 0.0) {
                        return start + QLatin1Char(' ') +
                               tr("0 or a real number from %1 to %2, default %3.")
                                   .arg(text(kind.minimum_positive) + unit,
                                        text(kind.maximum) + unit, text(kind.default_value) + unit);
                    }
                }
                return start + QLatin1Char(' ') +
                       tr("From %1 to %2, default %3.")
                           .arg(text(kind.minimum) + unit, text(kind.maximum) + unit,
                                text(kind.default_value) + unit);
            }
        },
        parameter.kind);
}

void ParameterForm::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool ParameterForm::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Enter) {
        QString text = watched->property(help_property).toString();
        if (auto* combo = qobject_cast<QComboBox*>(watched); combo != nullptr) {
            const QString option_help = combo->currentData(Qt::ToolTipRole).toString();
            if (!option_help.isEmpty()) {
                text +=
                    QLatin1Char(' ') + combo->currentText() + QStringLiteral(": ") + option_help;
            }
        }
        emit help_requested(text);
    } else if (event->type() == QEvent::Leave) {
        emit help_requested(QString());
    }
    return QWidget::eventFilter(watched, event);
}

void ParameterForm::update_problem(Control& control, const QString& text) {
    const auto* spin = qobject_cast<const QAbstractSpinBox*>(
        findChild<QWidget*>(to_qstring(control.parameter->identifier)));
    QString problem;
    if (spin != nullptr && !spin->hasAcceptableInput()) {
        // Ask the engine what is wrong with the value, so that the message is the same as on
        // the command line.
        ParameterSet scratch(declaration_);
        const std::string& identifier = control.parameter->identifier;
        try {
            bool is_number = false;
            const QString typed = typed_number(text.trimmed());
            if (control.parameter->type() == ParameterType::integer) {
                const qlonglong number = number_locale().toLongLong(typed, &is_number);
                if (is_number) {
                    scratch.set(identifier, std::int64_t{number});
                }
            } else {
                const double number = number_locale().toDouble(typed, &is_number);
                if (is_number && multiscale_ && identifier.ends_with("_reduction")) {
                    if (number < 0 || number > 100) {
                        problem = tr("Noise reduction at %1 must be between 0 and 100 %.")
                                      .arg(to_qstring(control.parameter->label));
                    }
                } else if (is_number) {
                    scratch.set(identifier, number);
                }
            }
            if (!is_number) {
                scratch.set_from_text(identifier, typed.toStdString());
            }
        } catch (const ParameterError& error) {
            problem = to_qstring(control.parameter->label) + QStringLiteral(": ") +
                      to_qstring(error.problem());
        }
    }
    if (problem != control.problem) {
        control.problem = problem;
        notify_changed();
    }
}

QString ParameterForm::value_problem(const ParameterDeclaration& parameter,
                                     const ParameterValue& value) const {
    try {
        ParameterSet scratch(declaration_);
        scratch.set(parameter.identifier, value);
    } catch (const ParameterError& error) {
        return to_qstring(parameter.label) + QStringLiteral(": ") + to_qstring(error.problem());
    }
    return {};
}

void ParameterForm::set_target_image(std::shared_ptr<const Image> image, bool composite) {
    if (stretch_ != nullptr) {
        stretch_->set_image(image, composite);
    }
    for (const auto& control : controls_) {
        if (control->curve != nullptr) {
            control->curve->set_image(image);
        }
    }
}

void ParameterForm::show_pointer_samples(const std::optional<std::vector<float>>& samples,
                                         std::optional<std::pair<std::size_t, std::size_t>> pixel) {
    if (stretch_ != nullptr) {
        stretch_->set_pointer_samples(samples, pixel);
    }
    for (const auto& control : controls_) {
        if (control->curve != nullptr) {
            control->curve->set_pointer_samples(samples);
        }
    }
}

void ParameterForm::mark_problem(const std::optional<ParameterProblem>& problem) {
    for (const auto& control : controls_) {
        if (control->expression == nullptr && control->matrix == nullptr) {
            continue;
        }
        const bool here = problem && problem->position &&
                          problem->position->parameter == control->parameter->identifier;
        const std::optional<std::size_t> offset =
            here ? std::optional<std::size_t>(problem->position->offset) : std::nullopt;
        const std::string checked = here ? std::get<std::string>(control->value()) : std::string();
        if (control->expression != nullptr) {
            control->expression->mark(offset, checked);
        } else {
            control->matrix->mark(offset, checked);
        }
    }
}

void ParameterForm::flush_pending_changes() {
    for (const auto& control : controls_) {
        if (control->expression != nullptr) {
            control->expression->flush();
        }
        if (control->matrix != nullptr) {
            control->matrix->flush();
        }
    }
}

ParameterSet ParameterForm::parameters() const {
    ParameterSet parameters(declaration_);
    for (const auto& control : controls_) {
        parameters.set(control->parameter->identifier, control->value());
    }
    if (multiscale_) {
        multiscale_->omit_disabled(parameters);
    }
    return parameters;
}

void ParameterForm::set_parameters(const ParameterSet& parameters) {
    // One notification for all controls.
    setting_ = true;
    changed_while_setting_ = false;
    if (multiscale_) {
        multiscale_->reset_switches();
    }
    for (const auto& control : controls_) {
        control->set_value(parameters.value(control->parameter->identifier));
        if (control->recheck) {
            control->recheck();
        }
    }
    setting_ = false;
    update_dependent_parts();
    if (changed_while_setting_) {
        setting_all_ = true;
        emit changed();
        setting_all_ = false;
    }
    emit parameters_set();
}

void ParameterForm::notify_changed() {
    if (setting_) {
        changed_while_setting_ = true;
    } else {
        follow_link();
        update_dependent_parts();
        emit changed();
    }
}

void ParameterForm::set_companions(const ParameterDeclaration& parameter, const QString& option) {
    const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind);
    if (choice == nullptr) {
        return;
    }
    const std::string chosen = option.toStdString();
    for (const ChoiceOption& candidate : choice->options) {
        if (candidate.identifier != chosen) {
            continue;
        }
        setting_ = true;
        for (const auto& [identifier, value] : candidate.also_sets) {
            if (Control* control = control_of(identifier); control != nullptr) {
                control->set_value(value);
                if (control->recheck) {
                    control->recheck();
                }
            }
        }
        setting_ = false;
    }
}

ParameterForm::Control* ParameterForm::control_of(std::string_view parameter) const {
    for (const auto& control : controls_) {
        if (control->parameter->identifier == parameter) {
            return control.get();
        }
    }
    return nullptr;
}

void ParameterForm::follow_link() {
    if (link_ == nullptr || !link_->isChecked() || !linked_values_) {
        return;
    }
    Control* first = control_of(link_first_);
    Control* second = control_of(link_second_);
    const auto* first_kind = std::get_if<RealParameter>(&first->parameter->kind);
    const auto* second_kind = std::get_if<RealParameter>(&second->parameter->kind);
    const double a = std::get<double>(first->value());
    const double b = std::get<double>(second->value());
    const auto [a_before, b_before] = *linked_values_;
    if ((a != a_before) == (b != b_before)) {
        // Neither moved, or both (values set together).
        return;
    }
    const double width = b_before - a_before;
    double new_a = a;
    double new_b = b;
    if (a != a_before) {
        new_b = a + width;
        if (new_b > second_kind->maximum) {
            new_b = second_kind->maximum;
            new_a = new_b - width;
        }
    } else {
        new_a = b - width;
        if (new_a < first_kind->minimum) {
            new_a = first_kind->minimum;
            new_b = new_a + width;
        }
    }
    // To the decimals of the parameters, so that a sum does not leave a trace of its rounding.
    const auto rounded = [](double value, const RealParameter& kind) {
        const double scale = std::pow(10.0, std::clamp(kind.decimals, 0, 12));
        return std::clamp(std::round(value * scale) / scale, kind.minimum, kind.maximum);
    };
    new_a = new_a == a ? a : rounded(new_a, *first_kind);
    new_b = new_b == b ? b : rounded(new_b, *second_kind);
    const bool before = setting_;
    setting_ = true;
    for (auto [control, value] : {std::pair{first, new_a}, std::pair{second, new_b}}) {
        if (std::get<double>(control->value()) != value) {
            control->set_value(ParameterValue(value));
            if (control->recheck) {
                control->recheck();
            }
        }
    }
    setting_ = before;
}

void ParameterForm::apply_edits(const std::vector<StretchEdit>& edits) {
    // One notification for all values, as in set_parameters.
    setting_ = true;
    changed_while_setting_ = false;
    for (const StretchEdit& edit : edits) {
        for (const auto& control : controls_) {
            if (control->parameter->identifier == edit.parameter) {
                control->set_value(edit.option.empty() ? ParameterValue(edit.value)
                                                       : ParameterValue(edit.option));
                if (control->recheck) {
                    control->recheck();
                }
            }
        }
    }
    follow_link();
    setting_ = false;
    update_dependent_parts();
    if (changed_while_setting_) {
        emit changed();
    }
}

void ParameterForm::apply_range(const ToneRange& range) {
    if (targets_ == nullptr) {
        return;
    }
    const auto& kind = std::get<PointListParameter>(targets_->target_parameter(0).kind);
    if (!kind.range) {
        return;
    }
    // One notification for all values, as in apply_edits.
    setting_ = true;
    changed_while_setting_ = false;
    const std::array<std::pair<const std::string*, ParameterValue>, 6> values{{
        {&kind.range->lower, ParameterValue(range.lower)},
        {&kind.range->upper, ParameterValue(range.upper)},
        {&kind.range->softness, ParameterValue(range.softness)},
        {&kind.range->invert, ParameterValue(range.invert)},
        {&kind.range->inward, ParameterValue(range.inward)},
        {&kind.range->blur, ParameterValue(range.blur)},
    }};
    for (const auto& [identifier, value] : values) {
        if (Control* control = control_of(*identifier); control != nullptr) {
            control->set_value(value);
            if (control->recheck) {
                control->recheck();
            }
        }
    }
    setting_ = false;
    update_dependent_parts();
    if (changed_while_setting_) {
        emit changed();
    }
}

std::optional<ParameterSet> ParameterForm::range_selection() const {
    if (targets_ == nullptr || !targets_->range_shown()) {
        return std::nullopt;
    }
    const auto& kind = std::get<PointListParameter>(targets_->target_parameter(0).kind);
    return range_selection_of(*kind.range, parameters());
}

void ParameterForm::set_range_view_available(bool available) {
    if (targets_ != nullptr) {
        targets_->set_range_view_available(available);
    }
}

void ParameterForm::update_dependent_parts() {
    const ParameterSet values = parameters();
    if (link_ != nullptr) {
        linked_values_ = std::pair{values.real(link_first_), values.real(link_second_)};
    }
    if (multiscale_) {
        multiscale_->show_parameters(values, *control_of("protect_stars")->widgets.front());
    }
    if (targets_ != nullptr) {
        targets_->show_range(values);
    }
    if (stretch_ != nullptr) {
        stretch_->show_parameters(values);
    }
    if (fine_ != nullptr) {
        fine_->show_parameters(values);
    }
    if (kernel_view_ != nullptr) {
        kernel_view_->show_parameters(values);
    }
    bool shown_changed = false;
    for (const auto& control : controls_) {
        const std::string& identifier = control->parameter->identifier;
        const auto& condition = control->parameter->used_when;
        const bool used = !condition || parameter_used(*control->parameter, values);
        // The stretch editor shows the rows of the target it edits.
        const bool decided = stretch_ != nullptr && stretch_->decides_row(identifier);
        if ((condition && condition->hide) || decided) {
            // A row that means nothing for the values, or belongs to another target, is not
            // shown at all; it keeps its value.
            const bool shown = (!condition || !condition->hide || used) &&
                               (!decided || stretch_->row_shown(identifier));
            const Section* section = section_of(identifier);
            const bool folded = section != nullptr && (section->folded || section->hidden);
            for (QWidget* widget : control->widgets) {
                if (widget->property(unused_hidden_property).toBool() == shown) {
                    widget->setProperty(unused_hidden_property, !shown);
                    widget->setVisible(shown && !folded);
                    shown_changed = true;
                }
            }
        }
        if (condition && !condition->hide) {
            for (QWidget* widget : control->widgets) {
                widget->setEnabled(used);
            }
        }
        if (control->curve != nullptr) {
            control->curve->set_curve(point_curve_of(*control->parameter, values));
            if (control->curve != targets_) {
                // The editor of the targets knows the input of each.
                control->curve->set_input(point_input_of(*control->parameter, values));
            }
        }
    }
    if (shown_changed) {
        rows_changed();
        emit layout_changed();
    }
}

void ParameterForm::reset() { set_parameters(ParameterSet(declaration_)); }

void ParameterForm::refresh_choices() {
    bool refreshed = false;
    for (const auto& control : controls_) {
        if (control->refresh) {
            control->refresh();
            refreshed = true;
        }
    }
    if (refreshed) {
        notify_changed();
    }
}

QStringList ParameterForm::problems() const {
    QStringList list;
    for (const auto& control : controls_) {
        if (!control->problem.isEmpty()) {
            list << control->problem;
        }
    }
    return list;
}

} // namespace starbench::app
