// SPDX-License-Identifier: GPL-3.0-or-later

// The Magic Wand of the image windows: a click selects the pixels similar to the one under the
// pointer (Document::select_similar, starbench/similarity.h) as a step of the history on a worker
// thread. It is a selection tool of SelectionTools (selection_tools.h): chosen in its tool strip,
// with W, or in the Selection menu.
//
// What it measures: the composite of the image, as the image window shows it with its display
// stretch or as its sample values, whichever the options say; the selection belongs to the whole
// image, not to a layer. The line of the tool strip names the image and how the selection is
// combined.
//
// Options, in the tool strip while it is chosen and kept while the program runs: the tolerance
// (0 to 1, in the units of the measure), the smoothing of the values compared (Smooth, in pixels,
// 0 for none; starbench/similarity.h), Contiguous (only the pixels connected to the clicked one
// through similar pixels, or every similar pixel), the measure, and the feather radius that the
// selection shapes share.
//
// Keys and the mouse: a click selects; Shift adds to the selection, Ctrl subtracts from it,
// Shift+Ctrl intersects with it, and the pointer shows which. The wheel zooms, the middle button
// pans, and so does the left button while Space is held.

#pragma once

#include "selection_tools.h"

#include <starbench/document.h>
#include <starbench/similarity.h>

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QToolBar;

namespace starbench::app {

class ImageWindow;
class MainWindow;

/// The options of the magic wand in the tool strip, and a WandTool in every image window.
class WandTools : public QObject {
    Q_OBJECT

  public:
    /// Adds the options to the bar, hidden until the wand is chosen, and a WandTool to every
    /// image window of window, open now or later. tools, window and bar must outlive this.
    WandTools(SelectionTools& tools, MainWindow& window, QToolBar& bar);

    [[nodiscard]] SelectionTools& tools() const noexcept { return tools_; }

    /// The tolerance, 0 to largest_similarity_tolerance.
    [[nodiscard]] double tolerance() const noexcept { return tolerance_; }
    void set_tolerance(double tolerance);
    /// The smoothing in pixels, 0 to largest_similarity_smoothing.
    [[nodiscard]] double smoothing() const noexcept { return smoothing_; }
    void set_smoothing(double smoothing);
    [[nodiscard]] bool contiguous() const noexcept { return contiguous_; }
    void set_contiguous(bool contiguous);
    [[nodiscard]] SimilarityMeasure measure() const noexcept { return measure_; }
    void set_measure(SimilarityMeasure measure);

    /// What a click at seed (image coordinates) selects with the options.
    [[nodiscard]] SimilarPixels similar(ShapePoint seed) const;

    /// The line of the options bar for the wand, the active image and the combination of a new
    /// selection.
    [[nodiscard]] QString hint(SelectionCombination combination) const;
    /// Shows the options when tool is the wand, hides them otherwise.
    void show_options(SelectionTool tool);

  private:
    void image_opened(ImageWindow* window);
    void update_fields();

    SelectionTools& tools_;
    MainWindow& window_;
    double tolerance_ = SimilarPixels{}.tolerance;
    double smoothing_ = default_similarity_smoothing;
    bool contiguous_ = true;
    SimilarityMeasure measure_ = SimilarityMeasure::stretched;

    std::vector<QAction*> options_;
    QDoubleSpinBox* tolerance_box_ = nullptr;
    QDoubleSpinBox* smoothing_box_ = nullptr;
    QCheckBox* contiguous_box_ = nullptr;
    QComboBox* measure_box_ = nullptr;
};

/// Selects with the magic wand in the view of one image window through the window's session.
/// Watches the view's events; lives as long as the view.
class WandTool : public QObject {
    Q_OBJECT

  public:
    WandTool(WandTools& tools, ImageWindow& window);

    /// Selects the pixels similar to the one at position (widget coordinates of the view),
    /// combined with the selection as modifiers say (combination_for). Whether the step started.
    bool click(QPointF position, Qt::KeyboardModifiers modifiers);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    [[nodiscard]] bool active() const;
    void modifiers_changed(Qt::KeyboardModifiers modifiers);
    void update_cursor();

    WandTools& tools_;
    QPointer<ImageWindow> window_;
    bool space_ = false;
    /// Whether the left button was pressed for the tool (not for panning) and is still down.
    bool pressing_ = false;
    Qt::KeyboardModifiers modifiers_;
};

} // namespace starbench::app
