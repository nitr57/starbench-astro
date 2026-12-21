// SPDX-License-Identifier: GPL-3.0-or-later

// The rules of Frame Review (frame_review_window.h) beside its plots: the list of the rules
// (frame_review_rules.h), each with its box that switches it on and off and the frames it
// rejects (in its tip also those only it rejects); below it the rule being edited (measure,
// above or below, the kind of limit and its amount) with Add and Remove; then Per filter, Drop
// Hand Marks and Clear Rules, and the line that says how many frames the rules reject and how
// many are not measured yet.
//
// A rule chosen in the list is edited in place: every change of its measure, side, kind or amount
// applies at once. A change of the kind keeps the limit where it was where the window can say
// (keep_limit). Add adds a rule as the editor shows it; with no rule chosen the editor prepares
// the next. The panel holds no rules of its own beyond the copy the window gives it
// (set_rules): every change goes to the window (rules_changed), which applies it and gives the
// rules back with their outcome.

#pragma once

#include "frame_review_rules.h"

#include <QWidget>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QPushButton;
class QTreeWidget;

namespace starbench::app {

class SteadyText;

class FrameReviewRulesPanel : public QWidget {
    Q_OBJECT

  public:
    explicit FrameReviewRulesPanel(QWidget* parent = nullptr);

    /// The rules with what they do; frames counts the frames, unmeasured those without numbers.
    void set_rules(const std::vector<review::Rule>& rules, const review::RuleOutcome& outcome,
                   int frames, int unmeasured);
    [[nodiscard]] const std::vector<review::Rule>& rules() const noexcept { return rules_; }
    /// The rule chosen in the list, -1 for none.
    [[nodiscard]] int chosen() const noexcept { return chosen_; }
    void choose(int rule);
    void set_per_filter(bool per_filter);
    /// The amount of changed for which its limit lies where that of rule lies; the window sets
    /// it (without it a change of kind takes the kind's usual amount).
    void set_keep_limit(
        std::function<double(const review::Rule& rule, const review::Rule& changed)> keep) {
        keep_limit_ = std::move(keep);
    }

    /// Add: a rule as the editor shows it.
    void add_rule();
    /// Remove: the rule chosen.
    void remove_rule();

    [[nodiscard]] QTreeWidget* list() const noexcept { return list_; }
    [[nodiscard]] QComboBox* measure_box() const noexcept { return measure_box_; }
    [[nodiscard]] QComboBox* side_box() const noexcept { return side_box_; }
    [[nodiscard]] QComboBox* kind_box() const noexcept { return kind_box_; }
    [[nodiscard]] QDoubleSpinBox* amount_box() const noexcept { return amount_box_; }
    [[nodiscard]] QPushButton* add_button() const noexcept { return add_button_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_button_; }
    [[nodiscard]] QPushButton* clear_button() const noexcept { return clear_button_; }
    [[nodiscard]] QPushButton* drop_button() const noexcept { return drop_button_; }
    [[nodiscard]] QCheckBox* per_filter_box() const noexcept { return per_filter_box_; }
    [[nodiscard]] SteadyText* total_line() const noexcept { return total_line_; }

  signals:
    void rules_changed(const std::vector<review::Rule>& rules);
    void chosen_changed(int rule);
    void per_filter_changed(bool per_filter);
    void drop_hand_marks();

  private:
    /// The rule as the editor shows it.
    [[nodiscard]] review::Rule edited() const;
    /// Shows a rule in the editor without applying it.
    void show_in_editor(const review::Rule& rule);
    /// The editor changed: the rule chosen follows.
    void editor_changed(bool kind_changed);
    void set_amount_range(review::LimitKind kind);
    void update_buttons();

    std::vector<review::Rule> rules_;
    int chosen_ = -1;
    bool filling_ = false;
    std::function<double(const review::Rule&, const review::Rule&)> keep_limit_;

    QTreeWidget* list_ = nullptr;
    QComboBox* measure_box_ = nullptr;
    QComboBox* side_box_ = nullptr;
    QComboBox* kind_box_ = nullptr;
    QDoubleSpinBox* amount_box_ = nullptr;
    QPushButton* add_button_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    QPushButton* clear_button_ = nullptr;
    QPushButton* drop_button_ = nullptr;
    QCheckBox* per_filter_box_ = nullptr;
    SteadyText* total_line_ = nullptr;
};

} // namespace starbench::app
