// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/multiscale_detail.h>

#include <QWidget>

#include <array>
#include <optional>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QSlider;
class QToolButton;

namespace starbench::app {

class ScalePlot;

/// The form owns the values, including the exact values behind rounded numbers. Switching a
/// row off leaves its controls intact and sends neutral values to the process. The eye changes
/// only the preview, never the values used by Apply or Keep as Icon.
class MultiscaleEditor final : public QWidget {
    Q_OBJECT

  public:
    explicit MultiscaleEditor(QWidget* parent);
    [[nodiscard]] QWidget* plot() const;
    void add_field(const ParameterDeclaration& parameter, QDoubleSpinBox* field, QSlider* slider);
    void show_parameters(const ParameterSet& values, QWidget& protect_stars);
    void omit_disabled(ParameterSet& values) const;
    void reset_switches();
    void set_preview_available(bool available);
    void clear_solo();
    [[nodiscard]] std::optional<ParameterSet> isolated_preview(const ParameterSet& values) const;

    static constexpr std::array settings{multiscale_detail_amount, multiscale_detail_threshold,
                                         multiscale_detail_reduction};

  signals:
    void enabled_changed();
    void reset_requested(std::size_t index);
    void solo_changed();

  protected:
    void paintEvent(QPaintEvent*) override;

  private:
    struct Row {
        QCheckBox* enabled = nullptr;
        QToolButton* solo = nullptr;
        QToolButton* reset = nullptr;
        std::array<QDoubleSpinBox*, 3> fields{};
        std::array<QSlider*, 3> sliders{};
        bool changed = false;
        bool effective = false;
    };
    void show_hint();
    QGridLayout* grid_;
    ScalePlot* plot_;
    std::array<Row, multiscale_detail_scale_count> rows_{};
    std::optional<std::size_t> solo_;
};

} // namespace starbench::app
