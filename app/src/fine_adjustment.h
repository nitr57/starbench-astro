// SPDX-License-Identifier: GPL-3.0-or-later

// The fine adjustment of a process window: a choice of one of the real parameters of the
// process, a slider that springs back to its centre, and a choice of how far a full throw of the
// slider reaches.
//
// Dragging the slider away from its centre changes the chosen parameter relative to the value it
// had when the drag began, in proportion to the displacement: a full throw to either end changes
// it by the chosen share of its range (maximum minus minimum), from 10 % down to 0.001 % in
// decades. Letting go keeps the value and returns the slider to its centre, so that the next drag
// starts from there. Left and Right (and Down and Up) on the focused slider nudge the value by a
// hundredth of the throw; a click on the groove beside the handle does nothing. The value stays
// within the parameter's range and is rounded to seven decimals or the parameter's own, whichever
// is finer.
//
// Everything comes from the declaration: the parameters offered are its real parameters, by their
// labels, in their order; one that the current values do not use (ParameterDeclaration::used_when)
// cannot be chosen, and while the chosen one is not used, the slider is disabled. The form may
// narrow the parameters offered (set_offered), as the stretch editor does to those of the target
// it edits, which are listed by the labels the form gives. The control knows no parameter by
// name. It reports values (adjusted); the parameter form sets them, so that
// its fields, the stretch editor and the preview follow as with any other change.

#pragma once

#include <starbench/process.h>

#include <QSlider>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class QComboBox;

namespace starbench::app {

/// A slider from -half_range to half_range that the fine adjustment springs back to 0; the arrow
/// keys report nudges instead of moving it, and the wheel is left to the window.
class SpringSlider final : public QSlider {
    Q_OBJECT

  public:
    static constexpr int half_range = 1000;

    explicit SpringSlider(QWidget* parent = nullptr);

  signals:
    /// An arrow key asked for a change by the fraction (of a full throw) in its direction.
    void nudged(double fraction);

  protected:
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
};

class FineAdjustment : public QWidget {
    Q_OBJECT

  public:
    /// How far a full throw reaches, as shares of a parameter's range, largest first.
    static constexpr std::array<double, 5> throws{0.1, 0.01, 0.001, 0.0001, 0.00001};
    /// The throw chosen at first: a ten-thousandth of the range.
    static constexpr std::size_t default_throw = 3;
    /// The share of the throw by which an arrow key nudges.
    static constexpr double nudge = 0.01;
    /// Values are rounded to at least these decimals.
    static constexpr int least_decimals = 7;

    /// Whether the declaration has a real parameter to adjust.
    [[nodiscard]] static bool applicable(const ProcessDeclaration& declaration);

    explicit FineAdjustment(const ProcessDeclaration& declaration, QWidget* parent = nullptr);

    /// The values of the parameters: the start of the next change, and which can be chosen.
    void show_parameters(const ParameterSet& parameters);

    /// The identifier of the chosen parameter.
    [[nodiscard]] std::string parameter() const;
    /// Chooses a parameter by its identifier; does nothing for one that is not offered.
    void set_parameter(std::string_view identifier);
    /// Offers only the parameters for which offered is true (the others are neither listed nor
    /// chosen), each by the label that label gives; ask again with update_offered.
    void set_offered(std::function<bool(const std::string&)> offered,
                     const std::function<QString(const ParameterDeclaration&)>& label);
    /// Asks set_offered's function again.
    void update_offered();
    /// The chosen throw, as an index of throws.
    [[nodiscard]] std::size_t throw_index() const;
    void set_throw_index(std::size_t index);
    /// How far a full throw changes the chosen parameter.
    [[nodiscard]] double throw_amount() const;
    /// Whether a drag of the slider is under way.
    [[nodiscard]] bool dragging() const noexcept { return start_.has_value(); }

    /// The explanations of the parts, shown in their tooltips, for the current choices; they
    /// change with them (help_changed).
    [[nodiscard]] std::vector<std::pair<QWidget*, QString>> help_texts() const;

    [[nodiscard]] QComboBox* parameter_box() const noexcept { return parameter_box_; }
    [[nodiscard]] SpringSlider* slider() const noexcept { return slider_; }
    [[nodiscard]] QComboBox* throw_box() const noexcept { return throw_box_; }

  signals:
    /// The user changed the parameter to the value.
    void adjusted(const std::string& parameter, double value);
    /// The explanations changed with the choices.
    void help_changed();

  private:
    /// The declaration of the chosen parameter and its range.
    [[nodiscard]] const ParameterDeclaration* chosen() const;
    [[nodiscard]] double amount(const ParameterDeclaration& parameter, std::size_t index) const;
    /// Reports the chosen parameter at start plus the fraction of the throw, within its range.
    void report(double start, double fraction);
    void slider_changed(int position);
    void spring_back();
    void update_state();
    [[nodiscard]] QString slider_help(const ParameterDeclaration& parameter,
                                      std::size_t index) const;
    [[nodiscard]] QString throw_help(const ParameterDeclaration& parameter,
                                     std::size_t index) const;

    const ProcessDeclaration& declaration_;
    /// The real parameters, in the order of the declaration.
    std::vector<const ParameterDeclaration*> parameters_;
    std::optional<ParameterSet> values_;
    std::function<bool(const std::string&)> offered_;
    QComboBox* parameter_box_;
    SpringSlider* slider_;
    QComboBox* throw_box_;
    /// The value of the parameter when the drag began.
    std::optional<double> start_;
    bool springing_ = false;
};

} // namespace starbench::app
