// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_rules_panel.h"

#include "form_layout.h"
#include "list_rows.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace starbench::app {

namespace {

/// The kinds of limit in the order of their choice.
constexpr std::array<review::LimitKind, 4> kinds{
    review::LimitKind::value, review::LimitKind::factor, review::LimitKind::sigmas,
    review::LimitKind::worst};

/// The amount a rule of a kind takes where the limit cannot be kept.
double usual_amount(review::LimitKind kind) {
    switch (kind) {
    case review::LimitKind::value:
        return 0.0;
    case review::LimitKind::factor:
        return 1.0;
    case review::LimitKind::sigmas:
        return 2.0;
    case review::LimitKind::worst:
        return 5.0;
    }
    return 0.0;
}

} // namespace

FrameReviewRulesPanel::FrameReviewRulesPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("review_rules"));
    auto* title = new QLabel(tr("Rejection rules"), this);
    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("rules"));
    list_->setColumnCount(2);
    list_->setHeaderLabels({tr("Rule"), tr("Rejects")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->setToolTip(tr("A frame is rejected if any rule that is ticked rejects it, unless it is "
                         "kept by hand. Frames not measured yet are left alone."));
    use_list_rows(*list_);
    list_->setMinimumHeight(list_->fontMetrics().height() * 3);

    measure_box_ = new QComboBox(this);
    measure_box_->setObjectName(QStringLiteral("rule_measure"));
    for (const review::Measure measure : review::all_measures()) {
        measure_box_->addItem(review::measure_name(measure), static_cast<int>(measure));
    }
    measure_box_->setToolTip(tr("The measure the rule looks at."));
    side_box_ = new QComboBox(this);
    side_box_->setObjectName(QStringLiteral("rule_side"));
    side_box_->addItem(tr("above"));
    side_box_->addItem(tr("below"));
    side_box_->setToolTip(tr("Whether frames above or below the limit are rejected."));
    kind_box_ = new QComboBox(this);
    kind_box_->setObjectName(QStringLiteral("rule_kind"));
    kind_box_->addItem(tr("Value"));
    kind_box_->addItem(tr("× median"));
    kind_box_->addItem(tr("σ from the median"));
    kind_box_->addItem(tr("Worst %"));
    kind_box_->setToolTip(
        tr("The limit: a value in the measure's units; a factor of the median; k robust sigmas "
           "(1.4826 × the median absolute deviation) from the median; or the worst n % of the "
           "frames. With Per filter, the median, sigma and the worst are taken per filter."));
    amount_box_ = new QDoubleSpinBox(this);
    amount_box_->setObjectName(QStringLiteral("rule_amount"));
    amount_box_->setLocale(QLocale::c());
    amount_box_->setDecimals(3);
    amount_box_->setKeyboardTracking(false);
    amount_box_->setToolTip(tr("The value, the factor, k or n of the limit."));
    add_button_ = new QPushButton(tr("Add"), this);
    add_button_->setObjectName(QStringLiteral("add_rule"));
    add_button_->setToolTip(tr("Adds a rule as shown here."));
    remove_button_ = new QPushButton(tr("Remove"), this);
    remove_button_->setObjectName(QStringLiteral("remove_rule"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    remove_button_->setToolTip(tr("Removes the rule chosen in the list."));

    per_filter_box_ = new QCheckBox(tr("Per filter"), this);
    per_filter_box_->setObjectName(QStringLiteral("per_filter"));
    per_filter_box_->setToolTip(
        tr("Takes the median, sigma and the worst frames of each filter by itself, for the "
           "rules and the plots, so that frames of different filters are judged against their "
           "own."));
    drop_button_ = new QPushButton(tr("Drop Hand Marks"), this);
    drop_button_->setObjectName(QStringLiteral("drop_hand_marks"));
    set_button_look(*drop_button_, ButtonLook::quiet);
    drop_button_->setToolTip(tr("Forgets every mark made by hand in this list: the rules alone "
                                "decide again."));
    clear_button_ = new QPushButton(tr("Clear Rules"), this);
    clear_button_->setObjectName(QStringLiteral("clear_rules"));
    set_button_look(*clear_button_, ButtonLook::quiet);
    clear_button_->setToolTip(tr("Removes every rule. Marks made by hand stay."));
    total_line_ = new SteadyText(this);
    total_line_->setObjectName(QStringLiteral("rules_total"));
    total_line_->set_least_lines(2);
    total_line_->set_most_lines(2);

    auto* editor = new QGridLayout;
    form_layout::set_grid(*editor, 0);
    editor->setVerticalSpacing(form_layout::row_spacing);
    editor->addWidget(measure_box_, 0, 0);
    editor->addWidget(side_box_, 0, 1);
    editor->addWidget(kind_box_, 0, 2);
    auto* amount_row = new QHBoxLayout;
    form_layout::set_row(*amount_row);
    amount_row->addWidget(amount_box_, 1);
    amount_row->addWidget(add_button_);
    amount_row->addWidget(remove_button_);
    editor->addLayout(amount_row, 1, 0, 1, 3);
    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    buttons->addWidget(per_filter_box_);
    buttons->addStretch(1);
    buttons->addWidget(drop_button_);
    buttons->addWidget(clear_button_);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(form_layout::row_spacing);
    column->addWidget(title);
    column->addWidget(list_, 1);
    column->addLayout(editor);
    column->addLayout(buttons);
    column->addWidget(total_line_);

    show_in_editor(review::default_rule(review::Measure::fwhm));

    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (filling_) {
            return;
        }
        const int rule = item != nullptr ? list_->indexOfTopLevelItem(item) : -1;
        chosen_ = rule;
        if (rule >= 0 && rule < static_cast<int>(rules_.size())) {
            show_in_editor(rules_[static_cast<std::size_t>(rule)]);
        }
        update_buttons();
        emit chosen_changed(rule);
    });
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int which) {
        if (filling_ || which != 0) {
            return;
        }
        const int rule = list_->indexOfTopLevelItem(item);
        if (rule < 0 || rule >= static_cast<int>(rules_.size())) {
            return;
        }
        std::vector<review::Rule> changed = rules_;
        changed[static_cast<std::size_t>(rule)].on = item->checkState(0) == Qt::Checked;
        emit rules_changed(changed);
    });
    connect(measure_box_, &QComboBox::currentIndexChanged, this, [this] { editor_changed(false); });
    connect(side_box_, &QComboBox::currentIndexChanged, this, [this] { editor_changed(false); });
    connect(kind_box_, &QComboBox::currentIndexChanged, this, [this] { editor_changed(true); });
    connect(amount_box_, &QDoubleSpinBox::valueChanged, this, [this] { editor_changed(false); });
    connect(add_button_, &QPushButton::clicked, this, &FrameReviewRulesPanel::add_rule);
    connect(remove_button_, &QPushButton::clicked, this, &FrameReviewRulesPanel::remove_rule);
    connect(clear_button_, &QPushButton::clicked, this, [this] {
        chosen_ = -1;
        emit rules_changed({});
    });
    connect(drop_button_, &QPushButton::clicked, this, &FrameReviewRulesPanel::drop_hand_marks);
    connect(per_filter_box_, &QCheckBox::toggled, this, &FrameReviewRulesPanel::per_filter_changed);
    update_buttons();
}

review::Rule FrameReviewRulesPanel::edited() const {
    review::Rule rule;
    rule.measure = static_cast<review::Measure>(measure_box_->currentData().toInt());
    rule.side = side_box_->currentIndex() == 1 ? review::Side::below : review::Side::above;
    rule.kind = kinds[static_cast<std::size_t>(std::clamp(kind_box_->currentIndex(), 0, 3))];
    rule.amount = amount_box_->value();
    return rule;
}

void FrameReviewRulesPanel::set_amount_range(review::LimitKind kind) {
    amount_box_->setRange(std::max(review::least_amount(kind), -1e9),
                          std::min(review::most_amount(kind), 1e9));
    amount_box_->setSuffix(kind == review::LimitKind::worst ? QStringLiteral(" %") : QString());
    amount_box_->setSingleStep(kind == review::LimitKind::worst ? 1.0 : 0.1);
}

void FrameReviewRulesPanel::show_in_editor(const review::Rule& rule) {
    const bool was = filling_;
    filling_ = true;
    const QSignalBlocker a(measure_box_);
    const QSignalBlocker b(side_box_);
    const QSignalBlocker c(kind_box_);
    const QSignalBlocker d(amount_box_);
    measure_box_->setCurrentIndex(measure_box_->findData(static_cast<int>(rule.measure)));
    side_box_->setCurrentIndex(rule.side == review::Side::below ? 1 : 0);
    const auto kind = std::find(kinds.begin(), kinds.end(), rule.kind);
    kind_box_->setCurrentIndex(static_cast<int>(kind - kinds.begin()));
    set_amount_range(rule.kind);
    amount_box_->setValue(rule.amount);
    filling_ = was;
}

void FrameReviewRulesPanel::editor_changed(bool kind_changed) {
    if (filling_) {
        return;
    }
    review::Rule rule = edited();
    if (kind_changed) {
        // The limit converted first, from the rule as it was; then the range of the new kind,
        // which would clamp the old amount, set without its signal.
        const bool chosen = chosen_ >= 0 && chosen_ < static_cast<int>(rules_.size());
        double amount = usual_amount(rule.kind);
        if (chosen && keep_limit_) {
            const double kept = keep_limit_(rules_[static_cast<std::size_t>(chosen_)], rule);
            if (std::isfinite(kept)) {
                amount = kept;
            }
        }
        rule.amount =
            std::clamp(amount, review::least_amount(rule.kind), review::most_amount(rule.kind));
        const QSignalBlocker blocker(amount_box_);
        set_amount_range(rule.kind);
        amount_box_->setValue(rule.amount);
    }
    if (chosen_ < 0 || chosen_ >= static_cast<int>(rules_.size())) {
        return;
    }
    std::vector<review::Rule> changed = rules_;
    rule.on = changed[static_cast<std::size_t>(chosen_)].on;
    if (changed[static_cast<std::size_t>(chosen_)] == rule) {
        return;
    }
    changed[static_cast<std::size_t>(chosen_)] = rule;
    emit rules_changed(changed);
}

void FrameReviewRulesPanel::add_rule() {
    if (rules_.size() >= review::most_rules) {
        return;
    }
    std::vector<review::Rule> changed = rules_;
    changed.push_back(edited());
    chosen_ = static_cast<int>(changed.size()) - 1;
    emit rules_changed(changed);
    emit chosen_changed(chosen_);
}

void FrameReviewRulesPanel::remove_rule() {
    if (chosen_ < 0 || chosen_ >= static_cast<int>(rules_.size())) {
        return;
    }
    std::vector<review::Rule> changed = rules_;
    changed.erase(changed.begin() + chosen_);
    chosen_ = std::min(chosen_, static_cast<int>(changed.size()) - 1);
    emit rules_changed(changed);
    emit chosen_changed(chosen_);
}

void FrameReviewRulesPanel::choose(int rule) {
    if (rule < 0 || rule >= static_cast<int>(rules_.size())) {
        list_->setCurrentItem(nullptr);
        chosen_ = -1;
    } else {
        list_->setCurrentItem(list_->topLevelItem(rule));
    }
    update_buttons();
}

void FrameReviewRulesPanel::set_per_filter(bool per_filter) {
    const QSignalBlocker blocker(per_filter_box_);
    per_filter_box_->setChecked(per_filter);
}

void FrameReviewRulesPanel::set_rules(const std::vector<review::Rule>& rules,
                                      const review::RuleOutcome& outcome, int frames,
                                      int unmeasured) {
    filling_ = true;
    rules_ = rules;
    if (chosen_ >= static_cast<int>(rules_.size())) {
        chosen_ = static_cast<int>(rules_.size()) - 1;
    }
    {
        const QSignalBlocker blocker(list_);
        // Rows are kept where their number stays, so that the list does not flicker.
        while (list_->topLevelItemCount() > static_cast<int>(rules_.size())) {
            delete list_->takeTopLevelItem(list_->topLevelItemCount() - 1);
        }
        while (list_->topLevelItemCount() < static_cast<int>(rules_.size())) {
            auto* item = new QTreeWidgetItem(list_);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        }
        for (int k = 0; k < static_cast<int>(rules_.size()); ++k) {
            const review::Rule& rule = rules_[static_cast<std::size_t>(k)];
            QTreeWidgetItem* item = list_->topLevelItem(k);
            item->setText(0, review::rule_text(rule));
            item->setCheckState(0, rule.on ? Qt::Checked : Qt::Unchecked);
            const auto at = static_cast<std::size_t>(k);
            const int rejects = at < outcome.rejects.size() ? outcome.rejects[at] : 0;
            const int only = at < outcome.only.size() ? outcome.only[at] : 0;
            item->setText(1, rule.on ? QString::number(rejects) : QString());
            const QString tip = rule.on ? tr("Rejects %n frame(s), %1 of them by this rule alone.",
                                             nullptr, rejects)
                                              .arg(only)
                                        : tr("Off: rejects no frame.");
            item->setToolTip(0, tip);
            item->setToolTip(1, tip);
            const QColor ink = rule.on ? text_colour() : muted_text_colour();
            item->setForeground(0, ink);
            item->setForeground(1, ink);
        }
        list_->setCurrentItem(chosen_ >= 0 ? list_->topLevelItem(chosen_) : nullptr);
    }
    if (chosen_ >= 0) {
        show_in_editor(rules_[static_cast<std::size_t>(chosen_)]);
    }
    QString text =
        rules_.empty()
            ? tr("No rule: add one to reject frames by their numbers.")
            : tr("The rules reject %1 of %n frame(s).", nullptr, frames).arg(outcome.total);
    if (unmeasured > 0) {
        text += QLatin1Char(' ') +
                tr("%n not measured yet: no rule rejects them.", nullptr, unmeasured);
    }
    total_line_->setText(text);
    filling_ = false;
    update_buttons();
}

void FrameReviewRulesPanel::update_buttons() {
    remove_button_->setEnabled(chosen_ >= 0 && chosen_ < static_cast<int>(rules_.size()));
    clear_button_->setEnabled(!rules_.empty());
    add_button_->setEnabled(rules_.size() < review::most_rules);
}

} // namespace starbench::app
