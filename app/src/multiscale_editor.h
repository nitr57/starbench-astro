// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/multiscale_detail.h>

#include <QWidget>

#include <array>
#include <optional>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QPushButton;
class QSlider;
class QToolButton;

namespace starbench::app {

class ScalePlot;

/// A start for the settings of the scales: an equal amount and threshold on neighbouring scales.
struct MultiscalePreset {
    /// The identifier, which names the button too.
    const char* identifier;
    /// The first and the last scale it strengthens, as indices.
    std::size_t first;
    std::size_t last;
};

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

    /// Fine: 1 to 4 pixels; Medium: 8 and 16; Coarse: 32 and 64.
    static constexpr std::array<MultiscalePreset, 3> presets{
        {{"preset_fine", 0, 2}, {"preset_medium", 3, 4}, {"preset_coarse", 5, 6}}};
    /// The amount of a preset's scales with Blend Add and with Hard light, which strengthens far
    /// less at the same amount, and their threshold, which keeps almost all noise out.
    static constexpr double preset_amount = 1.0;
    static constexpr double preset_hard_light_amount = 3.0;
    static constexpr double preset_threshold = 3.0;
    /// The values with the settings of all scales replaced by those of the preset, and Protect
    /// stars on. Result, Layers, Colour and Blend stay.
    [[nodiscard]] static ParameterSet with_preset(ParameterSet values,
                                                  const MultiscalePreset& preset);

  signals:
    void enabled_changed();
    void reset_requested(std::size_t index);
    /// A button of the presets was pressed (an index into presets).
    void preset_requested(std::size_t index);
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
