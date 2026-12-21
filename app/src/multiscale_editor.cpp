// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale_editor.h"

#include "file_io.h"
#include "form_layout.h"
#include "icons.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

QString size_label(std::size_t i) {
    return QString::number(multiscale_detail_scale(i)) + QStringLiteral(" px");
}

void neutralise(ParameterSet& values, std::size_t i) {
    for (const auto key : MultiscaleEditor::settings) {
        values.set(multiscale_detail_parameter(i, key), 0.0);
    }
}

} // namespace

/// Positive and negative amounts share a zero line. Keep small edits legible and expand
/// the range for stronger boosts, always using the same scale for all eight columns.
class ScalePlot final : public QWidget {
  public:
    explicit ScalePlot(QWidget* parent) : QWidget(parent) {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(spacing::related, 0, spacing::related, 0);
        layout->setSpacing(0);
        layout->addStretch();
        hint = new SteadyText(this);
        hint->set_most_lines(1);
        layout->addWidget(hint);
    }
    SteadyText* hint;
    std::array<double, multiscale_detail_scale_count> amounts{};

    QSize minimumSizeHint() const override {
        return {9 * fontMetrics().horizontalAdvance(QStringLiteral("128 ")),
                4 * fontMetrics().height()};
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const int line = fontMetrics().height();
        const int bottom = hint->y() - spacing::tight;
        p.fillRect(0, 0, width(), bottom, field_colour());
        const int left = fontMetrics().horizontalAdvance(QStringLiteral("+5 ")) + spacing::tight;
        const int zero = (bottom - line) / 2;
        const int half = zero - line / 2 - spacing::tight;
        const double limit =
            std::max(1.0, std::ceil(*std::max_element(amounts.begin(), amounts.end())));
        const double step = double(width() - left - spacing::related) / double(amounts.size());
        for (int tick : {-1, 0, 1}) {
            const int y = zero - tick * half;
            p.setPen(tick == 0 ? border_colour() : divider_colour());
            p.drawLine(left, y, width() - spacing::tight, y);
            p.setPen(secondary_text_colour());
            p.drawText(0, y - line / 2, left - spacing::tight, line,
                       Qt::AlignRight | Qt::AlignVCenter,
                       number_locale().toString(tick * limit, 'f', 0));
        }
        for (std::size_t i = 0; i < amounts.size(); ++i) {
            const int x = left + qRound((double(i) + 0.5) * step);
            const int y = zero - qRound(half * amounts[i] / limit);
            const int bar = qRound(step * 0.44);
            if (amounts[i] == 0.0) {
                p.setPen(Qt::NoPen);
                p.setBrush(secondary_text_colour());
                p.drawEllipse(QPoint(x, zero), 2, 2);
            } else {
                p.fillRect(x - bar / 2, std::min(y, zero), bar, std::max(2, std::abs(y - zero)),
                           accent_colour());
            }
            p.setPen(text_colour());
            p.drawText(x - qRound(step / 2), bottom - line, qRound(step), line, Qt::AlignCenter,
                       size_label(i));
        }
    }
};

MultiscaleEditor::MultiscaleEditor(QWidget* parent)
    : QWidget(parent), grid_(new QGridLayout(this)), plot_(new ScalePlot(parent)) {
    plot_->setAccessibleName(tr("Amount by scale in pixels"));
    plot_->setToolTip(tr("Amount by scale in pixels. Above zero strengthens detail, "
                         "below zero weakens it."));
    form_layout::set_grid(*grid_, 3);
    grid_->setVerticalSpacing(spacing::tight);
    grid_->setHorizontalSpacing(spacing::tight);
    grid_->setContentsMargins(spacing::related, 0, spacing::tight, 0);
    grid_->setColumnStretch(3, 3);
    grid_->setColumnStretch(5, 2);
    grid_->setColumnStretch(7, 2);
    grid_->addWidget(new QLabel(tr("Scale"), this), 0, 0, 1, 2);
    grid_->addWidget(new QLabel(tr("Amount"), this), 0, 2, 1, 2);
    grid_->addWidget(new QLabel(tr("Threshold"), this), 0, 4, 1, 2);
    grid_->addWidget(new QLabel(tr("Noise reduction"), this), 0, 6, 1, 2);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        auto& row = rows_[i];
        const int r = static_cast<int>(i) + 1;
        const QString name = QStringLiteral("scale_%1_").arg(multiscale_detail_scale(i));
        row.enabled = new QCheckBox(size_label(i), this);
        row.enabled->setObjectName(name + QStringLiteral("enabled"));
        row.enabled->setChecked(true);
        row.enabled->setToolTip(
            tr("Untick to skip this scale. Its settings stay here until you reset "
               "or load settings. Skipped scales are saved with zero values."));
        grid_->addWidget(row.enabled, r, 0);
        connect(row.enabled, &QCheckBox::toggled, this, &MultiscaleEditor::enabled_changed);

        const auto button = [&](Icon icon, const QString& id, const QString& help, int column) {
            auto* b = new QToolButton(this);
            b->setObjectName(name + id);
            b->setIcon(line_icon(icon));
            b->setAccessibleName(help);
            b->setToolTip(help);
            grid_->addWidget(b, r, column);
            return b;
        };
        row.solo = button(Icon::eye, QStringLiteral("solo"),
                          tr("Inspect the original %1 scale. Grey is zero. Click again or edit a "
                             "setting to see the result.")
                              .arg(size_label(i)),
                          1);
        row.solo->setCheckable(true);
        row.solo->setEnabled(false);
        connect(row.solo, &QToolButton::clicked, this, [this, i](bool on) {
            if (on) {
                clear_solo();
                solo_ = i;
            } else {
                solo_.reset();
            }
            show_hint();
            emit solo_changed();
        });
        row.reset = button(Icon::undo, QStringLiteral("reset"),
                           tr("Reset the %1 scale").arg(size_label(i)), 8);
        connect(row.reset, &QToolButton::clicked, this, [this, i] {
            // Re-enable without ever previewing the old settings.
            const QSignalBlocker block(rows_[i].enabled);
            rows_[i].enabled->setChecked(true);
            emit reset_requested(i);
        });
    }
    show_hint();
}

QWidget* MultiscaleEditor::plot() const { return plot_; }

void MultiscaleEditor::add_field(const ParameterDeclaration& parameter, QDoubleSpinBox* field,
                                 QSlider* slider) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        for (std::size_t j = 0; j < settings.size(); ++j) {
            if (parameter.identifier != multiscale_detail_parameter(i, settings[j])) {
                continue;
            }
            Row& row = rows_[i];
            row.fields[j] = field;
            row.sliders[j] = slider;
            const auto title = size_label(i) + QStringLiteral(" · ") + to_qstring(parameter.group);
            field->setAccessibleName(title);
            slider->setAccessibleName(title);
            const int r = static_cast<int>(i) + 1;
            const int c = 2 + 2 * static_cast<int>(j);
            grid_->addWidget(field, r, c);
            grid_->addWidget(slider, r, c + 1);
            // One pixel per step plus room for the handle, even for the short sliders.
            slider->setMinimumWidth(std::max(80, slider->maximum() + 20));
            slider->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setTabOrder(j == 0 ? static_cast<QWidget*>(row.solo) : row.sliders[j - 1], field);
            setTabOrder(field, slider);
            if (j == settings.size() - 1) {
                setTabOrder(slider, row.reset);
            }
            return;
        }
    }
}

void MultiscaleEditor::show_parameters(const ParameterSet& values, QWidget& protect_stars) {
    bool boost = false;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        Row& row = rows_[i];
        const bool on = row.enabled->isChecked();
        const double amount = values.real(multiscale_detail_parameter(i, multiscale_detail_amount));
        const double threshold =
            values.real(multiscale_detail_parameter(i, multiscale_detail_threshold));
        const double reduction =
            values.real(multiscale_detail_parameter(i, multiscale_detail_reduction));
        boost = boost || amount > 0;
        plot_->amounts[i] = amount;
        row.effective = amount != 0 || (threshold > 0 && reduction > 0);
        row.changed = multiscale_detail_scale_changed(values, i);
        row.reset->setEnabled(!on || row.changed);
        for (std::size_t j = 0; j < settings.size(); ++j) {
            const bool available = on && (j == 0 || (amount > -1 && (j == 1 || threshold > 0)));
            row.fields[j]->setEnabled(available);
            row.sliders[j]->setEnabled(available);
        }
    }
    protect_stars.setEnabled(boost);
    show_hint();
    plot_->update();
    update();
}

void MultiscaleEditor::omit_disabled(ParameterSet& values) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (!rows_[i].enabled->isChecked()) {
            neutralise(values, i);
        }
    }
}

void MultiscaleEditor::reset_switches() {
    for (auto& row : rows_) {
        row.enabled->setChecked(true);
    }
    if (solo_) {
        clear_solo();
        // Even a reset of unchanged values needs to replace the isolated preview.
        emit enabled_changed();
    }
}

void MultiscaleEditor::set_preview_available(bool available) {
    for (auto& row : rows_) {
        row.solo->setEnabled(available);
    }
    if (!available) {
        clear_solo();
    }
}

void MultiscaleEditor::clear_solo() {
    if (solo_) {
        rows_[*solo_].solo->setChecked(false);
        solo_.reset();
        show_hint();
    }
}

void MultiscaleEditor::show_hint() {
    QString text = tr("Set a threshold above zero to reduce noise.");
    if (solo_) {
        text = tr("Preview only %1 · Apply uses all enabled scales").arg(size_label(*solo_));
    } else if (std::any_of(rows_.begin(), rows_.end(),
                           [](const Row& row) { return row.effective; })) {
        text = tr("The bar on the left marks scales that affect the image.");
    } else if (std::any_of(rows_.begin(), rows_.end(), [](const Row& row) {
                   return row.changed && row.fields[2]->isEnabled();
               })) {
        text = tr("Choose an amount or noise reduction to see a change.");
    }
    plot_->hint->setText(text);
}

std::optional<ParameterSet> MultiscaleEditor::isolated_preview(const ParameterSet& values) const {
    if (!solo_) {
        return std::nullopt;
    }
    auto preview = multiscale_detail_preview().default_parameters();
    preview.set("layers", values.choice("layers"));
    preview.set("colour", values.choice("colour"));
    preview.set("result", std::string("details"));
    preview.set(multiscale_detail_parameter(*solo_, multiscale_detail_amount), 1.0);
    return preview;
}

void MultiscaleEditor::paintEvent(QPaintEvent*) {
    QPainter p(this);
    for (const auto& row : rows_) {
        if (row.changed) {
            const QRect stripe(0, row.fields[0]->y(), width(), row.fields[0]->height());
            p.fillRect(stripe, checked_colour(panel_colour()));
            if (row.effective) {
                p.fillRect(stripe.left(), stripe.top(), current_row_bar_width, stripe.height(),
                           accent_colour());
            }
        }
    }
}

} // namespace starbench::app
