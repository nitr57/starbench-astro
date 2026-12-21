// SPDX-License-Identifier: GPL-3.0-or-later

#include "magic_wand.h"

#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "numbers.h"
#include "spacing.h"

#include <QAction>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QSignalBlocker>
#include <QToolBar>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace starbench::app {

// --- WandTools ----------------------------------------------------------------------------------

WandTools::WandTools(SelectionTools& tools, MainWindow& window, QToolBar& bar)
    : QObject(&tools), tools_(tools), window_(window) {
    auto* widget = new QWidget(&bar);
    auto* row = new QHBoxLayout(widget);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(spacing::tight);

    auto* tolerance_label = new QLabel(tr("Tolerance:"), widget);
    tolerance_label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    tolerance_box_ = new DecimalSpinBox(widget);
    tolerance_box_->setObjectName(QStringLiteral("wand_tolerance"));
    tolerance_box_->setRange(0.0, largest_similarity_tolerance);
    tolerance_box_->setDecimals(3);
    tolerance_box_->setSingleStep(0.01);
    tolerance_box_->setToolTip(
        tr("How far a pixel may be from the clicked one and still be selected, in values of 0 "
           "(black) to 1 (white); for colour the root mean square over red, green and blue."));
    tolerance_label->setBuddy(tolerance_box_);
    row->addWidget(tolerance_label);
    row->addWidget(tolerance_box_);

    auto* smoothing_label = new QLabel(tr("Smooth:"), widget);
    smoothing_label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    smoothing_box_ = new DecimalSpinBox(widget);
    smoothing_box_->setObjectName(QStringLiteral("wand_smoothing"));
    smoothing_box_->setRange(0.0, largest_similarity_smoothing);
    smoothing_box_->setDecimals(1);
    smoothing_box_->setSingleStep(0.5);
    smoothing_box_->setSuffix(tr(" px"));
    smoothing_box_->setSpecialValueText(tr("none"));
    smoothing_box_->setToolTip(
        tr("Compares the values smoothed with a Gaussian of this radius (standard deviation, in "
           "pixels of the image), so that the selection follows structures rather than the noise "
           "of single pixels; none compares single pixels."));
    smoothing_label->setBuddy(smoothing_box_);
    row->addWidget(smoothing_label);
    row->addWidget(smoothing_box_);

    contiguous_box_ = new QCheckBox(tr("Contiguous"), widget);
    contiguous_box_->setObjectName(QStringLiteral("wand_contiguous"));
    contiguous_box_->setToolTip(
        tr("Selects only the pixels connected to the clicked one through similar pixels (side "
           "by side, not across corners); otherwise every similar pixel of the image."));
    row->addWidget(contiguous_box_);

    auto* measure_label = new QLabel(tr("Measure:"), widget);
    measure_label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    measure_box_ = new QComboBox(widget);
    measure_box_->setObjectName(QStringLiteral("wand_measure"));
    measure_box_->addItem(tr("As shown"));
    measure_box_->addItem(tr("Sample values"));
    measure_box_->setToolTip(
        tr("As shown: the values as the automatic display stretch shows them, so that faint "
           "parts of a linear image can be told apart. Sample values: the values of the image "
           "as they are."));
    measure_label->setBuddy(measure_box_);
    row->addWidget(measure_label);
    row->addWidget(measure_box_);

    options_.push_back(bar.addSeparator());
    options_.push_back(bar.addWidget(widget));
    connect(tolerance_box_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { set_tolerance(value); });
    connect(smoothing_box_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { set_smoothing(value); });
    connect(contiguous_box_, &QCheckBox::toggled, this, [this](bool on) { set_contiguous(on); });
    connect(measure_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        set_measure(index == 1 ? SimilarityMeasure::samples : SimilarityMeasure::stretched);
    });
    update_fields();

    connect(&window_, &MainWindow::image_opened, this, &WandTools::image_opened);
    connect(&window_, &MainWindow::active_image_changed, this, [this] {
        if (tools_.tool() == SelectionTool::wand) {
            tools_.show_activity({});
        }
    });
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
    show_options(tools_.tool());
}

void WandTools::set_tolerance(double tolerance) {
    tolerance_ = std::isfinite(tolerance) ? std::clamp(tolerance, 0.0, largest_similarity_tolerance)
                                          : tolerance_;
    update_fields();
}

void WandTools::set_smoothing(double smoothing) {
    smoothing_ = std::isfinite(smoothing) ? std::clamp(smoothing, 0.0, largest_similarity_smoothing)
                                          : smoothing_;
    update_fields();
}

void WandTools::set_contiguous(bool contiguous) {
    contiguous_ = contiguous;
    update_fields();
}

void WandTools::set_measure(SimilarityMeasure measure) {
    measure_ = measure;
    update_fields();
}

SimilarPixels WandTools::similar(ShapePoint seed) const {
    return SimilarPixels{.seed = seed,
                         .tolerance = tolerance_,
                         .softness = 0.0,
                         .contiguous = contiguous_,
                         .measure = measure_,
                         .smoothing = smoothing_};
}

QString WandTools::hint(SelectionCombination combination) const {
    const ImageWindow* active = window_.active_image_window();
    if (active == nullptr) {
        return tr("Magic Wand: open an image to select in it.");
    }
    const QString measured = measure_ == SimilarityMeasure::stretched
                                 ? tr("Magic Wand on %1 › composite as shown")
                                 : tr("Magic Wand on %1 › composite, sample values");
    const QString which =
        contiguous_ ? tr("the similar pixels connected to it") : tr("every similar pixel");
    return tr("%1. %2: click a pixel to select %3; Shift adds, Ctrl subtracts, Shift+Ctrl "
              "intersects.")
        .arg(measured.arg(active->session().name()), combination_words(combination), which);
}

void WandTools::show_options(SelectionTool tool) {
    for (QAction* action : options_) {
        action->setVisible(tool == SelectionTool::wand);
    }
}

void WandTools::image_opened(ImageWindow* window) {
    if (window->view().findChild<WandTool*>() == nullptr) {
        new WandTool(*this, *window);
    }
}

void WandTools::update_fields() {
    const QSignalBlocker tolerance(tolerance_box_);
    const QSignalBlocker smoothing(smoothing_box_);
    const QSignalBlocker contiguous(contiguous_box_);
    const QSignalBlocker measure(measure_box_);
    tolerance_box_->setValue(tolerance_);
    smoothing_box_->setValue(smoothing_);
    contiguous_box_->setChecked(contiguous_);
    measure_box_->setCurrentIndex(measure_ == SimilarityMeasure::samples ? 1 : 0);
    if (tools_.tool() == SelectionTool::wand) {
        tools_.show_activity({});
    }
}

// --- WandTool -----------------------------------------------------------------------------------

WandTool::WandTool(WandTools& tools, ImageWindow& window)
    : QObject(&window.view()), tools_(tools), window_(&window) {
    window.view().installEventFilter(this);
    connect(&tools_.tools(), &SelectionTools::tool_changed, this, [this] {
        pressing_ = false;
        update_cursor();
    });
    update_cursor();
}

bool WandTool::active() const { return tools_.tools().tool() == SelectionTool::wand; }

bool WandTool::click(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (window_ == nullptr) {
        return false;
    }
    const QPointF point = window_->view().image_point_at(position);
    return window_->session().select_similar(tools_.tools().owner(),
                                             tools_.similar(ShapePoint{point.x(), point.y()}),
                                             tools_.tools().feather(), combination_for(modifiers));
}

void WandTool::modifiers_changed(Qt::KeyboardModifiers modifiers) {
    modifiers_ = modifiers;
    update_cursor();
    if (active()) {
        tools_.tools().show_activity({}, combination_for(modifiers_));
    }
}

void WandTool::update_cursor() {
    if (window_ == nullptr || !active()) {
        return;
    }
    ImageView& view = window_->view();
    if (space_) {
        view.setCursor(Qt::OpenHandCursor);
    } else {
        view.setCursor(tool_cursor(combination_for(modifiers_)));
    }
}

bool WandTool::eventFilter(QObject* watched, QEvent* event) {
    if (window_ == nullptr || watched != &window_->view()) {
        return false;
    }
    const bool on = active();
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!on || mouse->button() != Qt::LeftButton || space_) {
            return false;
        }
        pressing_ = true;
        if (event->type() == QEvent::MouseButtonPress) {
            click(mouse->position(), mouse->modifiers());
        }
        return true;
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        // Only the release of a press that the tool took; one that panned goes to the view.
        if (mouse->button() != Qt::LeftButton || !pressing_) {
            return false;
        }
        pressing_ = false;
        return true;
    }
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat() || !on) {
            return false;
        }
        const bool pressed = event->type() == QEvent::KeyPress;
        if (key->key() == Qt::Key_Space) {
            space_ = pressed;
            update_cursor();
        } else if (key->key() == Qt::Key_Shift || key->key() == Qt::Key_Control) {
            const Qt::KeyboardModifier flag =
                key->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::ControlModifier;
            modifiers_changed(pressed ? key->modifiers() | flag : key->modifiers() & ~flag);
        }
        return false;
    }
    case QEvent::FocusOut:
        // Keys released elsewhere are not seen.
        space_ = false;
        update_cursor();
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
