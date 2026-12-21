// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "brush_adjustment.h"

#include <starbench/mask_brush.h>

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <map>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QKeyEvent;
class QSpinBox;
class QToolButton;

namespace starbench::app {

class ImageSession;
class ImageView;
class StrokeOverlay;

/// Process-independent editor for mask_strokes_parameter(). A host feeds back externally
/// loaded values, takes the committed text on edited(), and can preview the pending stroke
/// without changing the saved parameters.
class MaskBrushTool final : public QWidget {
    Q_OBJECT

  public:
    explicit MaskBrushTool(QWidget* parent);
    ~MaskBrushTool() override;
    void follow(ImageSession* target);
    void load(const std::string& value);
    [[nodiscard]] const std::string& value() const { return text_; }
    void include_pending(ParameterSet& parameters) const;
    [[nodiscard]] bool active() const;
    void stop();
    void reset();

  signals:
    void activated();
    void edited();
    void preview_requested();
    void layout_changed();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    struct History {
        // An empty entry clears the mask edits, so Clear itself can be undone.
        std::vector<std::optional<MaskStroke>> commands;
        std::size_t position = 0;
    };
    void update_buttons();
    void move_to(std::size_t position);
    void append(std::optional<MaskStroke> edit);
    void cancel();
    void finish();
    void track(ImageView& view, QPointF position);
    void set_shape(const Brush& brush);
    bool brush_shortcut(QKeyEvent& key);
    [[nodiscard]] Brush brush() const;
    [[nodiscard]] std::string encode(std::size_t position, bool pending) const;

    QToolButton* toggle_;
    QComboBox* mode_;
    QToolButton* undo_;
    QToolButton* redo_;
    QToolButton* clear_;
    QSpinBox* size_;
    QSpinBox* hardness_;
    QSpinBox* opacity_;
    QSpinBox* flow_;
    QPointer<ImageSession> target_;
    QPointer<ImageView> view_;
    QPointer<StrokeOverlay> overlay_;
    QTimer preview_;
    History history_;
    std::map<ImageSession*, History> saved_;
    std::string text_;
    std::optional<MaskStroke> stroke_;
    std::optional<BrushAdjustment> adjust_;
    bool swallow_menu_ = false;
    bool previewed_ = false;
};

} // namespace starbench::app
