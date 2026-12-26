// SPDX-License-Identifier: GPL-3.0-or-later

#include "transform_window.h"

#include "file_io.h"
#include "form_layout.h"
#include "icons.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "move_tool.h"
#include "numbers.h"
#include "process_window.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"
#include "transform_preview.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// The largest move and centre in the fields, in pixels.
constexpr double largest_move = 1e6;
/// How far from a handle or the centre's marker a press still takes it, in pixels of the screen.
constexpr double handle_reach = 7.0;
/// Half the side of a handle's square, in pixels of the screen.
constexpr double handle_half = 3.5;
/// The move of an arrow key over the image while the window is open, and with Shift, in pixels.
constexpr double arrow_step = 1.0;
constexpr double large_arrow_step = 10.0;

/// The name of an interpolation for the user.
QString interpolation_text(Interpolation interpolation) {
    switch (interpolation) {
    case Interpolation::nearest:
        return TransformWindow::tr("Nearest neighbour");
    case Interpolation::bilinear:
        return TransformWindow::tr("Bilinear");
    case Interpolation::bicubic:
        return TransformWindow::tr("Bicubic");
    case Interpolation::lanczos3:
        break;
    }
    return TransformWindow::tr("Lanczos-3");
}

QDoubleSpinBox* number_box(QWidget* parent, const QString& name, double minimum, double maximum,
                           int decimals, const QString& suffix, const QString& tip) {
    auto* box = new DecimalSpinBox(parent);
    box->setObjectName(name);
    box->setRange(minimum, maximum);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setToolTip(tip);
    return box;
}

/// The pointer that rotates: a curved arrow, white over black, visible on any image.
QCursor rotate_cursor() {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath arc;
        arc.arcMoveTo(QRectF(5.0, 5.0, 14.0, 14.0), 110.0);
        arc.arcTo(QRectF(5.0, 5.0, 14.0, 14.0), 110.0, 250.0);
        const QPolygonF head{QPointF(13.0, 1.5), QPointF(9.5, 5.6), QPointF(14.6, 8.4)};
        for (const auto& [colour, width] :
             {std::pair{QColor(Qt::black), 3.5}, std::pair{QColor(Qt::white), 1.5}}) {
            painter.setPen(QPen(colour, width, Qt::SolidLine, Qt::FlatCap));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(arc);
            painter.setPen(QPen(colour, width - 1.5));
            painter.setBrush(colour);
            painter.drawPolygon(head);
        }
    }
    return QCursor(pixmap, 12, 12);
}

/// The nine points of the centre, by row and column, as fractions of the layer's frame.
constexpr std::array<double, 3> reference_fractions{0.0, 0.5, 1.0};

// The messages under the fields.
QString rest_text() {
    return TransformWindow::tr("Apply (Enter) transforms the layer as one step of its history; "
                               "Cancel (Escape) leaves it as it was.");
}
QString preview_note_text() {
    return TransformWindow::tr("Adjustment layers above this one are computed at the resolution "
                               "of the screen for the preview; after Apply they can look a little "
                               "different.");
}
QString no_image_text() { return TransformWindow::tr("Open an image to transform its layers."); }
QString smallest_scale_text() {
    return TransformWindow::tr(
        "The width and the height must be at least 1 % (or at most -1 % to flip).");
}
QString unchanged_text() { return TransformWindow::tr("The fields change nothing yet."); }

} // namespace

/// The frame of the transformed layer over a view, with its handles. While the window is shown it
/// takes the presses of the left button (TransformWindow::press) and lets the others, and the
/// moves without a drag, through to the view; it follows the size of the view.
class TransformOverlay final : public QWidget {
  public:
    TransformOverlay(TransformWindow& window, ImageView& view)
        : QWidget(&view), window_(window), view_(view) {
        setObjectName(QStringLiteral("transform_overlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setMouseTracking(true);
        setGeometry(view.rect());
        view.installEventFilter(this);
        connect(&view, &ImageView::view_changed, this, qOverload<>(&QWidget::update));
    }

    /// Whether it takes the mouse, or lets it through to the view.
    void set_interactive(bool on) {
        setAttribute(Qt::WA_TransparentForMouseEvents, !on);
        if (!on) {
            unsetCursor();
        }
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view_ && event->type() == QEvent::Resize) {
            setGeometry(view_.rect());
        }
        return false;
    }

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        window_.paint_preview(painter, view_);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton &&
            window_.press(event->position(), event->modifiers())) {
            event->accept();
            return;
        }
        event->ignore();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (window_.dragging()) {
            window_.drag_to(event->position(), event->modifiers());
            event->accept();
            return;
        }
        window_.hover(event->position());
        // The view reads the values under the pointer.
        event->ignore();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && window_.dragging()) {
            window_.release(event->position(), event->modifiers());
            event->accept();
            return;
        }
        event->ignore();
    }

    void leaveEvent(QEvent* /*event*/) override { window_.hover(std::nullopt); }

  private:
    TransformWindow& window_;
    ImageView& view_;
};

bool transform_shown_on(const ImageView& view) {
    const QObjectList& children = view.children();
    return std::any_of(children.begin(), children.end(), [](const QObject* child) {
        return dynamic_cast<const TransformOverlay*>(child) != nullptr;
    });
}

TransformWindow::TransformWindow(MoveTools& tools)
    : QWidget(&tools.main_window(), Qt::Tool), tools_(tools) {
    setObjectName(QStringLiteral("transform_window"));
    setWindowTitle(tr("Free Transform"));
    preview_ = new TransformPreview(this);
    // As a process window: what it acts on, the fields in a column of labels and one of fields,
    // the lines of notes and problems, and the command row at the bottom.
    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    // Cut at its end where the window is narrow, whole in its tooltip: a long name never makes
    // the window wider.
    target_label_ = new ElidedLabel(this);
    target_label_->setObjectName(QStringLiteral("transform_target"));
    layout->addWidget(target_label_);

    auto* form = new QFormLayout;
    form_layout::set_form(*form);
    x_box_ = number_box(this, QStringLiteral("transform_x"), -largest_move, largest_move, 2,
                        tr(" px"), tr("Moves the layer to the right (to the left if negative)."));
    y_box_ = number_box(this, QStringLiteral("transform_y"), -largest_move, largest_move, 2,
                        tr(" px"), tr("Moves the layer down (up if negative)."));
    form->addRow(tr("Move &X:"), x_box_);
    form->addRow(tr("Move &Y:"), y_box_);
    const double percent = largest_layer_scale * 100.0;
    width_box_ = number_box(this, QStringLiteral("transform_width"), -percent, percent, 2,
                            QStringLiteral(" %"),
                            tr("The width in percent of the layer's; negative flips it left to "
                               "right. From 1 % to 10000 %."));
    height_box_ = number_box(this, QStringLiteral("transform_height"), -percent, percent, 2,
                             QStringLiteral(" %"),
                             tr("The height in percent of the layer's; negative flips it top to "
                                "bottom. From 1 % to 10000 %."));
    width_box_->setSingleStep(5.0);
    height_box_->setSingleStep(5.0);
    form->addRow(tr("&Width:"), width_box_);
    form->addRow(tr("&Height:"), height_box_);
    link_box_ = new QCheckBox(tr("&Keep proportions"), this);
    link_box_->setObjectName(QStringLiteral("transform_link"));
    link_box_->setToolTip(tr("Changes the height with the width and the width with the height, "
                             "keeping the ratio they have now; dragging a handle on the image "
                             "keeps it too."));
    form->addRow(QString(), link_box_);
    rotation_box_ = number_box(this, QStringLiteral("transform_rotation"), -360.0, 360.0, 2,
                               QStringLiteral("°"),
                               tr("Turns the layer clockwise about the centre (anticlockwise if "
                                  "negative)."));
    form->addRow(tr("&Rotation:"), rotation_box_);

    // The centre: nine points of the layer's frame, and any point by its coordinates.
    auto* centre = new QWidget(this);
    auto* centre_layout = new QHBoxLayout(centre);
    form_layout::set_row(*centre_layout);
    auto* reference = new QWidget(centre);
    reference->setObjectName(QStringLiteral("transform_reference"));
    reference->setToolTip(tr("The point of the layer's frame the layer is scaled and rotated "
                             "about; the centre of the frame is the default."));
    auto* grid = new QGridLayout(reference);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);
    // The icon of a button of the nine points: a small square, filled when it is chosen.
    const QIcon icon = line_icon(Icon::frame_point, Icon::frame_point_chosen);
    const std::array<QString, 9> names{tr("Top left corner"),
                                       tr("Centre of the top edge"),
                                       tr("Top right corner"),
                                       tr("Centre of the left edge"),
                                       tr("Centre of the layer (the default)"),
                                       tr("Centre of the right edge"),
                                       tr("Bottom left corner"),
                                       tr("Centre of the bottom edge"),
                                       tr("Bottom right corner")};
    for (std::size_t i = 0; i < reference_buttons_.size(); ++i) {
        auto* button = new QToolButton(reference);
        button->setObjectName(QStringLiteral("transform_reference_%1").arg(i));
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setIcon(icon);
        button->setIconSize(QSize(12, 12));
        button->setToolTip(tr("Turns the layer about this point: %1.").arg(names[i]));
        button->setAccessibleName(names[i]);
        grid->addWidget(button, static_cast<int>(i / 3), static_cast<int>(i % 3));
        reference_buttons_[i] = button;
        connect(button, &QToolButton::clicked, this, [this, i] {
            if (i == 4) {
                set_pivot(std::nullopt);
            } else {
                set_pivot(
                    ShapePoint{reference_fractions[i % 3] * static_cast<double>(image_width()),
                               reference_fractions[i / 3] * static_cast<double>(image_height())});
            }
        });
    }
    centre_layout->addWidget(reference);
    auto* coordinates = new QFormLayout;
    form_layout::set_form(*coordinates);
    pivot_x_box_ = number_box(centre, QStringLiteral("transform_pivot_x"), -largest_move,
                              largest_move, 2, tr(" px"),
                              tr("The column of the point the layer turns about, in pixels of "
                                 "the image before the transform."));
    pivot_y_box_ = number_box(centre, QStringLiteral("transform_pivot_y"), -largest_move,
                              largest_move, 2, tr(" px"),
                              tr("The row of the point the layer turns about, in pixels of the "
                                 "image before the transform."));
    coordinates->addRow(tr("X:"), pivot_x_box_);
    coordinates->addRow(tr("Y:"), pivot_y_box_);
    centre_layout->addLayout(coordinates, 1);
    auto* centre_label = new QLabel(tr("&Centre:"), this);
    centre_label->setBuddy(pivot_x_box_);
    form->addRow(centre_label, centre);

    interpolation_box_ = new QComboBox(this);
    interpolation_box_->setObjectName(QStringLiteral("transform_interpolation"));
    for (const Interpolation interpolation : all_interpolations()) {
        interpolation_box_->addItem(interpolation_text(interpolation),
                                    static_cast<int>(interpolation));
    }
    interpolation_box_->setToolTip(
        tr("How the new pixels are computed: Nearest neighbour copies the nearest pixel, "
           "Bilinear and Bicubic blend 2 × 2 and 4 × 4 pixels, Lanczos-3 blends 6 × 6 and keeps "
           "detail best. Bicubic and Lanczos-3 never leave the range of the pixels they blend, "
           "so stars get no dark rings. Whole-pixel moves, flips and quarter turns copy the "
           "pixels exactly with any of them."));
    form->addRow(tr("&Interpolation:"), interpolation_box_);
    preview_box_ = new QCheckBox(tr("&Preview"), this);
    preview_box_->setObjectName(QStringLiteral("transform_preview"));
    set_switch_look(*preview_box_);
    preview_box_->setChecked(true);
    preview_box_->setToolTip(
        tr("Shows the image as it will look after Apply, computed at the resolution of the "
           "screen with bilinear interpolation: close to the result, a little softer than "
           "Bicubic and Lanczos-3 will be. Off, only the frame is drawn. %1 switches it on and "
           "off.")
            .arg(preview_shortcut().toString(QKeySequence::NativeText)));
    layout->addLayout(form);

    // Under the fields, in one place of fixed height (as the message line of a process
    // window): why Apply is unavailable, in the colour of problems; else the note on the preview
    // where it is less exact; else what Apply and the keys do.
    layout->addStretch(1);
    auto* messages = new SteadyTextPlace(this);
    messages->set_least_lines(2);
    messages->setObjectName(QStringLiteral("transform_messages"));
    note_label_ = messages->add_text(QStringLiteral("transform_note"), secondary_text_colour());
    problem_label_ = messages->add_text(QStringLiteral("transform_problem"), problem_colour());
    LayerTransform out_of_range;
    out_of_range.scale_x = largest_layer_scale * 10.0;
    messages->set_possible_texts(
        {rest_text(), preview_note_text(), no_image_text(), smallest_scale_text(), unchanged_text(),
         QString::fromStdString(layer_transform_problem(out_of_range).value_or(""))});
    layout->addWidget(messages);

    // Reset quiet at the left; the preview, Cancel and Apply, the one primary button, at the
    // right.
    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    reset_button_ = new QPushButton(tr("Rese&t"), this);
    reset_button_->setObjectName(QStringLiteral("transform_reset"));
    set_button_look(*reset_button_, ButtonLook::quiet);
    reset_button_->setToolTip(tr("Sets the fields back to no change, about the default centre."));
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("transform_cancel"));
    apply_button_ = new QPushButton(tr("&Apply"), this);
    apply_button_->setObjectName(QStringLiteral("transform_apply"));
    apply_button_->setDefault(true);
    set_button_look(*apply_button_, ButtonLook::primary);
    buttons->addWidget(reset_button_);
    buttons->addStretch(1);
    buttons->addWidget(preview_box_);
    buttons->addWidget(cancel_button_);
    buttons->addWidget(apply_button_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(buttons);

    set_transform(LayerTransform{});
    set_interpolation(default_interpolation);

    for (QDoubleSpinBox* box : {x_box_, y_box_, rotation_box_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, &TransformWindow::update_state);
    }
    connect(width_box_, &QDoubleSpinBox::valueChanged, this, &TransformWindow::width_changed);
    connect(height_box_, &QDoubleSpinBox::valueChanged, this, &TransformWindow::height_changed);
    connect(pivot_x_box_, &QDoubleSpinBox::valueChanged, this,
            &TransformWindow::pivot_field_changed);
    connect(pivot_y_box_, &QDoubleSpinBox::valueChanged, this,
            &TransformWindow::pivot_field_changed);
    connect(link_box_, &QCheckBox::toggled, this, [this](bool on) {
        if (on) {
            ratio_ = width_box_->value() != 0.0 ? height_box_->value() / width_box_->value() : 1.0;
        }
    });
    connect(interpolation_box_, &QComboBox::currentIndexChanged, this,
            &TransformWindow::update_state);
    connect(preview_box_, &QCheckBox::toggled, this, &TransformWindow::update_state);
    connect(reset_button_, &QPushButton::clicked, this, [this] { set_transform({}); });
    connect(cancel_button_, &QPushButton::clicked, this, &TransformWindow::cancel);
    connect(apply_button_, &QPushButton::clicked, this, [this] { apply(); });

    MainWindow& window = tools_.main_window();
    connect(&window, &MainWindow::active_image_changed, this,
            &TransformWindow::active_image_changed);
    active_image_changed(window.active_image_window());
}

TransformWindow::~TransformWindow() {
    if (target_ != nullptr) {
        target_->removeEventFilter(this);
        target_->view().removeEventFilter(this);
    }
    delete overlay_.data();
}

void TransformWindow::open() {
    set_transform(LayerTransform{});
    if (!isVisible()) {
        // Beside the right edge of the main window, below its tool strip, the first time.
        if (!property("placed").toBool()) {
            adjustSize();
            const QWidget& window = tools_.main_window();
            move(window.mapToGlobal(QPoint(window.width() - width() - 40, 140)));
            setProperty("placed", true);
        }
        show();
    }
    raise();
    activateWindow();
    x_box_->setFocus();
    x_box_->selectAll();
    update_overlay();
    update_state();
}

LayerTransform TransformWindow::transform() const {
    LayerTransform transform;
    transform.dx = x_box_->value();
    transform.dy = y_box_->value();
    transform.scale_x = width_box_->value() / 100.0;
    transform.scale_y = height_box_->value() / 100.0;
    transform.rotation = rotation_box_->value();
    transform.pivot = pivot_;
    return transform;
}

void TransformWindow::set_transform(const LayerTransform& transform) {
    {
        const QSignalBlocker x(x_box_);
        const QSignalBlocker y(y_box_);
        const QSignalBlocker width(width_box_);
        const QSignalBlocker height(height_box_);
        const QSignalBlocker rotation(rotation_box_);
        x_box_->setValue(transform.dx);
        y_box_->setValue(transform.dy);
        width_box_->setValue(transform.scale_x * 100.0);
        height_box_->setValue(transform.scale_y * 100.0);
        rotation_box_->setValue(transform.rotation);
    }
    pivot_ = transform.pivot;
    if (width_box_->value() != 0.0) {
        ratio_ = height_box_->value() / width_box_->value();
    }
    update_state();
}

Interpolation TransformWindow::interpolation() const {
    return static_cast<Interpolation>(interpolation_box_->currentData().toInt());
}

void TransformWindow::set_interpolation(Interpolation interpolation) {
    interpolation_box_->setCurrentIndex(
        interpolation_box_->findData(static_cast<int>(interpolation)));
}

bool TransformWindow::linked() const { return link_box_->isChecked(); }

void TransformWindow::set_linked(bool linked) { link_box_->setChecked(linked); }

bool TransformWindow::preview_on() const { return preview_box_->isChecked(); }

void TransformWindow::set_preview_on(bool on) { preview_box_->setChecked(on); }

std::size_t TransformWindow::image_width() const {
    return target_ != nullptr ? target_->session().document().width() : 0;
}

std::size_t TransformWindow::image_height() const {
    return target_ != nullptr ? target_->session().document().height() : 0;
}

void TransformWindow::set_pivot(std::optional<ShapePoint> pivot) {
    const LayerTransform shown = transform();
    LayerTransform about;
    about.pivot = pivot;
    if (target_ == nullptr || layer_transform_problem(shown) || layer_transform_problem(about)) {
        pivot_ = pivot;
        update_state();
        return;
    }
    set_transform(with_pivot(shown, pivot, image_width(), image_height()));
}

void TransformWindow::pivot_field_changed() {
    const ShapePoint point{pivot_x_box_->value(), pivot_y_box_->value()};
    LayerTransform about_default = transform();
    about_default.pivot.reset();
    // The default's own point stays the default, which the quarter turns need.
    if (target_ != nullptr &&
        transform_pivot(about_default, image_width(), image_height()) == point) {
        set_pivot(std::nullopt);
    } else {
        set_pivot(point);
    }
}

void TransformWindow::show_pivot() {
    const QSignalBlocker x(pivot_x_box_);
    const QSignalBlocker y(pivot_y_box_);
    const bool known = target_ != nullptr;
    const ShapePoint pivot = known ? transform_pivot(transform(), image_width(), image_height())
                                   : pivot_.value_or(ShapePoint{});
    pivot_x_box_->setValue(pivot.x);
    pivot_y_box_->setValue(pivot.y);
    for (QWidget* widget : std::initializer_list<QWidget*>{pivot_x_box_, pivot_y_box_}) {
        widget->setEnabled(known);
    }
    for (std::size_t i = 0; i < reference_buttons_.size(); ++i) {
        bool chosen = false;
        if (!pivot_) {
            chosen = i == 4;
        } else if (known) {
            chosen = pivot_->x == reference_fractions[i % 3] * static_cast<double>(image_width()) &&
                     pivot_->y == reference_fractions[i / 3] * static_cast<double>(image_height());
        }
        reference_buttons_[i]->setChecked(chosen);
        reference_buttons_[i]->setEnabled(known);
    }
}

void TransformWindow::width_changed(double value) {
    if (linked()) {
        const QSignalBlocker blocker(height_box_);
        height_box_->setValue(value * ratio_);
    }
    update_state();
}

void TransformWindow::height_changed(double value) {
    if (linked() && ratio_ != 0.0) {
        const QSignalBlocker blocker(width_box_);
        width_box_->setValue(value / ratio_);
    }
    update_state();
}

QString TransformWindow::problem() const {
    if (target_ == nullptr) {
        return no_image_text();
    }
    const Document& document = target_->session().document();
    if (const QString problem = transform_problem(document, document.active_layer());
        !problem.isEmpty()) {
        return problem;
    }
    const LayerTransform shown = transform();
    if (std::abs(shown.scale_x) < smallest_layer_scale ||
        std::abs(shown.scale_y) < smallest_layer_scale) {
        return smallest_scale_text();
    }
    if (layer_transform_problem(shown)) {
        return QString::fromStdString(*layer_transform_problem(shown));
    }
    if (is_identity(shown)) {
        return unchanged_text();
    }
    return {};
}

bool TransformWindow::apply() {
    if (!problem().isEmpty() || target_ == nullptr) {
        update_state();
        return false;
    }
    ImageSession& session = target_->session();
    const LayerTransform applied = transform();
    if (!session.transform_layer(tools_.tools().owner(), session.document().active_layer(), applied,
                                 interpolation())) {
        update_state();
        return false;
    }
    applying_ = true;
    applied_ = applied;
    hide();
    update_overlay();
    return true;
}

void TransformWindow::cancel() { hide(); }

void TransformWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        cancel();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        apply();
        return;
    }
    QWidget::keyPressEvent(event);
}

void TransformWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    drag_.reset();
    space_ = false;
    tools_.tools().set_hint_override({});
    if (!applying_) {
        preview_->clear();
    }
    update_overlay();
}

bool TransformWindow::eventFilter(QObject* watched, QEvent* event) {
    if (target_ == nullptr || !isVisible() ||
        (watched != &target_->view() && watched != target_.data())) {
        return false;
    }
    const QEvent::Type type = event->type();
    if (type == QEvent::FocusOut && watched == &target_->view()) {
        // Keys released elsewhere are not seen.
        space_ = false;
        show_pointer();
        return false;
    }
    if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress &&
        type != QEvent::KeyRelease) {
        return false;
    }
    auto* key = static_cast<QKeyEvent*>(event);
    const int code = key->key();
    const bool arrow =
        code == Qt::Key_Left || code == Qt::Key_Right || code == Qt::Key_Up || code == Qt::Key_Down;
    const bool ours =
        code == Qt::Key_Escape || code == Qt::Key_Return || code == Qt::Key_Enter || arrow;
    if (type == QEvent::ShortcutOverride) {
        // Enter, Escape and the arrows act on the transform rather than as shortcuts.
        if (ours) {
            event->accept();
            return true;
        }
        return false;
    }
    const bool pressed = type == QEvent::KeyPress;
    if (code == Qt::Key_Shift) {
        modifiers_ = key->modifiers();
        if (drag_ && pointer_) {
            drag_to(*pointer_, key->modifiers());
        }
        return false;
    }
    if (code == Qt::Key_Space) {
        if (!key->isAutoRepeat()) {
            space_ = pressed;
            show_pointer();
        }
        return false;
    }
    if (!pressed || !ours) {
        return false;
    }
    if (code == Qt::Key_Escape) {
        if (drag_) {
            cancel_drag();
        } else {
            cancel();
        }
    } else if (code == Qt::Key_Return || code == Qt::Key_Enter) {
        if (!drag_) {
            apply();
        }
    } else if (!drag_) {
        // The arrows move the frame, by 10 pixels with Shift.
        const double step =
            key->modifiers().testFlag(Qt::ShiftModifier) ? large_arrow_step : arrow_step;
        LayerTransform moved = transform();
        moved.dx += code == Qt::Key_Left ? -step : code == Qt::Key_Right ? step : 0.0;
        moved.dy += code == Qt::Key_Up ? -step : code == Qt::Key_Down ? step : 0.0;
        set_transform(moved);
    }
    return true;
}

void TransformWindow::active_image_changed(ImageWindow* window) {
    for (const QMetaObject::Connection& connection : target_connections_) {
        disconnect(connection);
    }
    target_connections_.clear();
    if (applying_) {
        // The frame of an applied transform belongs to the image it was applied to.
        applying_ = false;
    }
    drag_.reset();
    preview_->clear();
    if (target_ != nullptr) {
        target_->removeEventFilter(this);
        target_->view().removeEventFilter(this);
    }
    target_ = window;
    if (window != nullptr) {
        ImageSession& session = window->session();
        for (const auto signal :
             {&ImageSession::history_changed, &ImageSession::active_layer_changed}) {
            target_connections_.push_back(connect(&session, signal, this, [this] {
                if (!applying_) {
                    preview_->document_changed();
                }
                update_state();
            }));
        }
        target_connections_.push_back(
            connect(&session, &ImageSession::shown_changed, this, &TransformWindow::update_state));
        target_connections_.push_back(
            connect(&session, &ImageSession::busy_changed, this, [this](bool busy) {
                if (!busy && applying_) {
                    applying_ = false;
                    preview_->clear();
                    update_overlay();
                }
                update_state();
            }));
        // Enter, Escape, Space and the arrows while the image window has the keyboard focus.
        window->installEventFilter(this);
        window->view().installEventFilter(this);
    }
    update_overlay();
    update_state();
}

void TransformWindow::update_state() {
    bool adjustment_above = false;
    if (target_ != nullptr) {
        const ImageSession& session = target_->session();
        const Document& document = session.document();
        target_label_->setText(
            tr("Layer: %1 › %2")
                .arg(session.name(), to_qstring(document.layer(document.active_layer()).name())));
        for (std::size_t i = document.position_of(document.active_layer()) + 1;
             i < document.layer_count(); ++i) {
            const Layer& layer = document.layer_at(i);
            adjustment_above =
                adjustment_above || (layer.visible() && layer.kind() == LayerKind::adjustment &&
                                     !hidden_group_of(document, layer.id()));
        }
    } else {
        target_label_->setText(tr("No image is open."));
    }
    // One message at a time, in the same place: why Apply is unavailable, else the note on the
    // preview, else what Apply does.
    const QString why = problem();
    problem_label_->setText(why);
    problem_label_->setVisible(!why.isEmpty());
    note_label_->setText(adjustment_above && preview_on() ? preview_note_text() : rest_text());
    note_label_->setVisible(why.isEmpty());
    apply_button_->setEnabled(why.isEmpty() && target_ != nullptr && !target_->session().busy());
    show_pivot();
    if (overlay_ != nullptr) {
        overlay_->update();
    }
    update_preview();
    if (isVisible() && !drag_) {
        show_pointer();
    }
}

void TransformWindow::update_preview() {
    if (applying_) {
        // The preview of the applied transform stays until its step has ended.
        return;
    }
    if (!isVisible() || !preview_on() || target_ == nullptr || !problem().isEmpty()) {
        preview_->clear();
        return;
    }
    preview_->show(*target_, transform(), interpolation());
}

void TransformWindow::update_overlay() {
    const bool wanted = target_ != nullptr && (isVisible() || applying_);
    if (overlay_ != nullptr &&
        (!wanted || overlay_->parentWidget() != static_cast<QWidget*>(&target_->view()))) {
        delete overlay_.data();
    }
    if (wanted && overlay_ == nullptr) {
        overlay_ = new TransformOverlay(*this, target_->view());
        overlay_->show();
    }
    if (overlay_ != nullptr) {
        overlay_->raise();
        overlay_->set_interactive(isVisible());
        overlay_->update();
    }
}

TransformTarget TransformWindow::target_at(QPointF widget_point) const {
    if (target_ == nullptr || overlay_ == nullptr || !isVisible()) {
        return {};
    }
    const LayerTransform shown = transform();
    if (layer_transform_problem(shown)) {
        return {};
    }
    const ImageView& view = target_->view();
    return transform_target_at(
        shown, image_width(), image_height(), widget_point,
        [&view](QPointF point) { return view.widget_point_of(point); }, handle_reach);
}

QString TransformWindow::pointer_hint(TransformTarget target) const {
    QString what;
    switch (target.grip) {
    case TransformGrip::move:
        what = tr("drag to move the layer by whole pixels (Shift keeps the move straight)");
        break;
    case TransformGrip::scale:
        if (target.handle % 2 == 0) {
            what = tr("drag to scale the layer, the opposite corner stays (Shift keeps the "
                      "proportions)");
        } else if (target.handle == 3 || target.handle == 7) {
            what = tr("drag to change the width, the opposite edge stays (Shift keeps the "
                      "proportions)");
        } else {
            what = tr("drag to change the height, the opposite edge stays (Shift keeps the "
                      "proportions)");
        }
        break;
    case TransformGrip::rotate:
        what = tr("drag to rotate the layer about the centre (Shift: steps of 15°)");
        break;
    case TransformGrip::pivot:
        what = tr("drag to move the centre the layer turns about; the layer stays where it is");
        break;
    case TransformGrip::none:
        what = tr("drag inside the frame to move, a handle to scale, outside to rotate, the "
                  "centre's marker to move the centre");
        break;
    }
    return tr("Free Transform: %1. Enter applies, Esc cancels.").arg(what);
}

void TransformWindow::show_pointer() {
    if (overlay_ == nullptr || !isVisible()) {
        return;
    }
    TransformTarget target;
    if (drag_) {
        target = drag_->target;
    } else if (pointer_ && !space_) {
        target = target_at(*pointer_);
    }
    if (space_ && !drag_) {
        overlay_->setCursor(Qt::OpenHandCursor);
    } else {
        switch (target.grip) {
        case TransformGrip::move:
            overlay_->setCursor(Qt::SizeAllCursor);
            break;
        case TransformGrip::scale: {
            const ImageView& view = target_->view();
            const LayerTransform shown = transform();
            const std::array<QPointF, 8> handles =
                transform_handles(shown, image_width(), image_height());
            const QPointF middle = (handles[0] + handles[4]) / 2.0;
            const auto index = static_cast<std::size_t>(target.handle);
            overlay_->setCursor(
                scale_cursor(view.widget_point_of(middle), view.widget_point_of(handles[index])));
            break;
        }
        case TransformGrip::rotate:
            overlay_->setCursor(rotate_cursor());
            break;
        case TransformGrip::pivot:
            overlay_->setCursor(Qt::PointingHandCursor);
            break;
        case TransformGrip::none:
            overlay_->unsetCursor();
            break;
        }
    }
    QString line;
    if (drag_) {
        const LayerTransform shown = transform();
        switch (drag_->target.grip) {
        case TransformGrip::move:
            line = tr("Free Transform: moved by (%1, %2) px. Esc takes the drag back.")
                       .arg(shown.dx - drag_->start.dx)
                       .arg(shown.dy - drag_->start.dy);
            break;
        case TransformGrip::scale:
            line = tr("Free Transform: width %1 %, height %2 % (Shift keeps the proportions). Esc "
                      "takes the drag back.")
                       .arg(shown.scale_x * 100.0, 0, 'f', 2)
                       .arg(shown.scale_y * 100.0, 0, 'f', 2);
            break;
        case TransformGrip::rotate:
            line = tr("Free Transform: rotation %1° (Shift: steps of 15°). Esc takes the drag "
                      "back.")
                       .arg(shown.rotation, 0, 'f', 2);
            break;
        case TransformGrip::pivot: {
            const ShapePoint pivot = transform_pivot(shown, image_width(), image_height());
            line = tr("Free Transform: centre at (%1, %2) px of the layer. Esc takes the drag "
                      "back.")
                       .arg(pivot.x, 0, 'f', 2)
                       .arg(pivot.y, 0, 'f', 2);
            break;
        }
        case TransformGrip::none:
            break;
        }
    } else {
        line = pointer_hint(target);
    }
    tools_.tools().set_hint_override(line);
}

bool TransformWindow::press(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (!isVisible() || target_ == nullptr || space_) {
        return false;
    }
    const TransformTarget target = target_at(position);
    if (target.grip == TransformGrip::none) {
        return false;
    }
    drag_ = TransformDrag{target, transform(), target_->view().image_point_at(position)};
    pointer_ = position;
    modifiers_ = modifiers;
    show_pointer();
    return true;
}

void TransformWindow::drag_to(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (!drag_ || target_ == nullptr) {
        return;
    }
    pointer_ = position;
    modifiers_ = modifiers;
    const LayerTransform dragged = dragged_transform(
        *drag_, target_->view().image_point_at(position), modifiers.testFlag(Qt::ShiftModifier),
        linked(), image_width(), image_height());
    if (dragged != transform()) {
        set_transform(dragged);
    }
    show_pointer();
}

void TransformWindow::release(QPointF position, Qt::KeyboardModifiers modifiers) {
    drag_to(position, modifiers);
    drag_.reset();
    show_pointer();
}

void TransformWindow::hover(std::optional<QPointF> position) {
    pointer_ = position;
    if (!drag_) {
        show_pointer();
    }
}

void TransformWindow::cancel_drag() {
    if (!drag_) {
        return;
    }
    const LayerTransform start = drag_->start;
    drag_.reset();
    set_transform(start);
    show_pointer();
}

void TransformWindow::paint_preview(QPainter& painter, const ImageView& view) const {
    if (target_ == nullptr) {
        return;
    }
    const LayerTransform shown = applying_ ? applied_ : transform();
    if (layer_transform_problem(shown)) {
        return;
    }
    const std::size_t width = image_width();
    const std::size_t height = image_height();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const std::array<QPointF, 8> handles = transform_handles(shown, width, height);
    QPolygonF frame;
    for (std::size_t i = 0; i < handles.size(); i += 2) {
        frame << view.widget_point_of(handles[i]);
    }
    QPainterPath path;
    path.addPolygon(frame);
    path.closeSubpath();
    // The frame: a black line under white dashes, visible on any image.
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 220), 1.5));
    painter.drawPath(path);
    QPen dashes(Qt::white, 1.5, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawPath(path);
    // The handles: the corners, the first (the layer's top left) marked in the accent colour so
    // that a flip shows, and the centres of the edges.
    painter.setPen(QPen(Qt::black, 1.0));
    for (std::size_t i = 0; i < handles.size(); ++i) {
        painter.setBrush(i == 0 ? accent_colour() : QColor(Qt::white));
        const QPointF at = view.widget_point_of(handles[i]);
        painter.drawRect(
            QRectF(at - QPointF(handle_half, handle_half), QSizeF(handle_half, handle_half) * 2.0));
    }
    // The centre it turns about, where it lands: a ring with a cross.
    const QPointF centre = view.widget_point_of(transform_pivot_marker(shown, width, height));
    for (const auto& [colour, line] :
         {std::pair{QColor(Qt::black), 3.0}, std::pair{QColor(Qt::white), 1.0}}) {
        painter.setPen(QPen(colour, line, Qt::SolidLine, Qt::FlatCap));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(centre, 5.0, 5.0);
        painter.drawLine(centre - QPointF(9.0, 0.0), centre + QPointF(9.0, 0.0));
        painter.drawLine(centre - QPointF(0.0, 9.0), centre + QPointF(0.0, 9.0));
    }
}

} // namespace starbench::app
