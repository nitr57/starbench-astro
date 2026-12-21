// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_window_strip.h"

#include "spacing.h"
#include "style.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QIcon>
#include <QKeySequence>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>

#include <algorithm>
#include <cstddef>

namespace starbench::app {

namespace {

/// Room around the name inside the tab, along it and across it.
constexpr int tab_padding = 6;
/// Space between the buttons, and between the tab and the buttons.
constexpr int button_gap = 1;
/// Air between the edges of the strip and its tab and buttons.
constexpr int edge = 1;
/// The tab shows at least this many letters' width, or not at all, unless the whole name is
/// shorter.
constexpr int least_letters = 3;
/// The side of a symbol, in pixels of the widget.
constexpr int symbol_side = 16;
/// The least side of a button: the symbol and three pixels of room around it.
constexpr int least_button = symbol_side + 6;
/// Between the buttons of comparing and the four view commands, so that the two groups of
/// buttons read as two.
constexpr int compare_gap = spacing::tight;

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::ImageWindowStrip)
};

} // namespace

QString view_command_text(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        return Texts::tr("Fit &Window to Image");
    case ViewCommand::zoom_to_fit:
        return Texts::tr("Zoom to &Fit");
    case ViewCommand::zoom_to_whole_ratio_fit:
        return Texts::tr("Zoom to Whole-&Ratio Fit");
    case ViewCommand::actual_pixels:
        return Texts::tr("&Actual Pixels (1:1)");
    }
    return {};
}

QString view_command_tip(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        return Texts::tr("Makes the window as large as the image at this zoom, as far as the "
                         "workspace allows; the zoom stays.");
    case ViewCommand::zoom_to_fit:
        return Texts::tr("Zooms so that the whole image fits into the workspace, as large as it "
                         "can, and fits the window around it.");
    case ViewCommand::zoom_to_whole_ratio_fit:
        return Texts::tr("Zooms to the largest of 1:1, 1:2, 1:3 ... at which the whole image "
                         "fits into the workspace, and fits the window around it. At these "
                         "zooms each pixel of the screen is made of whole pixels of the image, "
                         "so the picture is not softened by resampling.");
    case ViewCommand::actual_pixels:
        return Texts::tr("Shows one pixel of the image on one pixel of the screen, around the "
                         "centre of the view; the window keeps its size.");
    }
    return {};
}

QKeySequence view_command_shortcut(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F);
    case ViewCommand::zoom_to_fit:
        return QKeySequence(Qt::CTRL | Qt::Key_0);
    case ViewCommand::zoom_to_whole_ratio_fit:
        return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R);
    case ViewCommand::actual_pixels:
        return QKeySequence(Qt::CTRL | Qt::Key_1);
    }
    return {};
}

QString view_command_object_name(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        return QStringLiteral("fit_window_to_image");
    case ViewCommand::zoom_to_fit:
        return QStringLiteral("zoom_to_fit");
    case ViewCommand::zoom_to_whole_ratio_fit:
        return QStringLiteral("zoom_to_whole_ratio_fit");
    case ViewCommand::actual_pixels:
        return QStringLiteral("actual_pixels");
    }
    return {};
}

Icon view_command_icon(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        return Icon::fit_window_to_image;
    case ViewCommand::zoom_to_fit:
        return Icon::zoom_to_fit;
    case ViewCommand::zoom_to_whole_ratio_fit:
        return Icon::zoom_to_whole_ratio_fit;
    case ViewCommand::actual_pixels:
        return Icon::actual_pixels;
    }
    return Icon::zoom_to_fit;
}

// --- The name tab --------------------------------------------------------------------------------

ImageNameTab::ImageNameTab(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("image_name_tab"));
    setCursor(Qt::OpenHandCursor);
}

void ImageNameTab::set_name(const QString& name, const QString& tool_tip) {
    name_ = name;
    setToolTip(tool_tip);
    setAccessibleName(name);
    update();
}

QString ImageNameTab::shown_text() const {
    const int room = height() - 2 * tab_padding;
    return fontMetrics().elidedText(name_, Qt::ElideRight, std::max(0, room));
}

int ImageNameTab::whole_height() const {
    // One pixel more than the advance: elidedText measures with fractional advances.
    return fontMetrics().horizontalAdvance(name_) + 1 + 2 * tab_padding;
}

int ImageNameTab::least_height() const {
    // A short name, such as "M31" from M31.fits, would otherwise never be shown.
    return std::min(whole_height(),
                    fontMetrics().horizontalAdvance(QStringLiteral("M")) * least_letters +
                        2 * tab_padding);
}

QPixmap ImageNameTab::drag_picture() const {
    const QFontMetrics metrics = fontMetrics();
    const int width = std::min(metrics.horizontalAdvance(name_) + 1, 480) + 2 * tab_padding;
    const int height = metrics.height() + 6;
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap(QSize(width, height) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    painter.setBrush(control_colour());
    painter.drawRoundedRect(QRectF(0.5, 0.5, width - 1.0, height - 1.0), 2.0, 2.0);
    painter.setPen(text_colour());
    painter.setFont(font());
    painter.drawText(QRect(tab_padding, 0, width - 2 * tab_padding, height),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     metrics.elidedText(name_, Qt::ElideRight, width - 2 * tab_padding));
    return pixmap;
}

void ImageNameTab::set_drop_marked(bool marked) {
    if (marked != drop_marked_) {
        drop_marked_ = marked;
        update();
    }
}

bool ImageNameTab::window_active() const {
    for (const QWidget* w = parentWidget(); w != nullptr; w = w->parentWidget()) {
        if (const auto* sub = qobject_cast<const QMdiSubWindow*>(w)) {
            // A floating window is active when it is the workspace's active window.
            return sub->mdiArea() == nullptr || sub->mdiArea()->activeSubWindow() == sub;
        }
    }
    return isActiveWindow();
}

void ImageNameTab::paintEvent(QPaintEvent* /*event*/) {
    // Nothing while it has given way.
    if (height() < least_height()) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // A quiet tab: no fill and no border at rest, the hover fill under the pointer; where a
    // dragged image would land, the checked fill and a frame of the accent.
    if (drop_marked_) {
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.setBrush(checked_colour());
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 3.0, 3.0);
    } else if (testAttribute(Qt::WA_UnderMouse)) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(hover_colour());
        painter.drawRoundedRect(QRectF(rect()), 3.0, 3.0);
    }
    // Written from the top to the bottom, so that the name starts at the window's corner.
    painter.translate(width(), 0.0);
    painter.rotate(90.0);
    painter.setPen(window_active() ? text_colour() : secondary_text_colour());
    painter.drawText(QRect(tab_padding, 0, height() - 2 * tab_padding, width()),
                     Qt::AlignLeft | Qt::AlignVCenter, shown_text());
}

void ImageNameTab::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        press_ = event->position().toPoint();
        emit pressed();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ImageNameTab::mouseMoveEvent(QMouseEvent* event) {
    if (press_ && (event->buttons() & Qt::LeftButton) != 0U &&
        (event->position().toPoint() - *press_).manhattanLength() >=
            QApplication::startDragDistance()) {
        const QPoint at = *press_;
        press_.reset();
        emit drag_requested(at);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void ImageNameTab::mouseReleaseEvent(QMouseEvent* event) {
    press_.reset();
    QWidget::mouseReleaseEvent(event);
}

void ImageNameTab::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        press_.reset();
        emit rename_requested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void ImageNameTab::contextMenuEvent(QContextMenuEvent* event) {
    emit menu_requested(event->globalPos());
    event->accept();
}

// --- The strip --------------------------------------------------------------------------------

ImageWindowStrip::ImageWindowStrip(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("image_window_strip"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    tab_ = new ImageNameTab(this);
    tab_->setAttribute(Qt::WA_Hover, true);
    for (std::size_t i = 0; i < view_commands.size(); ++i) {
        const ViewCommand command = view_commands[i];
        auto* button = new QToolButton(this);
        button->setObjectName(view_command_object_name(command));
        // Quiet tool buttons: no fill until the pointer is over them, as the style draws them.
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIcon(line_icon(view_command_icon(command)));
        button->setIconSize(QSize(symbol_side, symbol_side));
        QString text = view_command_text(command);
        text.remove(QLatin1Char('&'));
        button->setAccessibleName(text);
        const QKeySequence key = view_command_shortcut(command);
        const QString shortcut =
            key.isEmpty() ? QString()
                          : QStringLiteral(" (%1)").arg(key.toString(QKeySequence::NativeText));
        button->setToolTip(QStringLiteral("<b>%1</b>%2<br>%3")
                               .arg(text.toHtmlEscaped(), shortcut.toHtmlEscaped(),
                                    view_command_tip(command).toHtmlEscaped()));
        connect(button, &QToolButton::clicked, this,
                [this, command] { emit command_triggered(command); });
        buttons_[i] = button;
    }
    const auto make_step_button = [this](const QString& name, Icon icon, const QString& text,
                                         const QString& tip, const QKeySequence& key, int step) {
        auto* button = new QToolButton(this);
        button->setObjectName(name);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIcon(line_icon(icon));
        button->setIconSize(QSize(symbol_side, symbol_side));
        button->setAccessibleName(text);
        button->setToolTip(QStringLiteral("<b>%1</b> (%2)<br>%3")
                               .arg(text.toHtmlEscaped(),
                                    key.toString(QKeySequence::NativeText).toHtmlEscaped(),
                                    tip.toHtmlEscaped()));
        button->hide();
        connect(button, &QToolButton::clicked, this, [this, step] { emit step_requested(step); });
        return button;
    };
    // The keys of View › Previous Image and Next Image, which do the same while the active
    // image is compared.
    previous_ = make_step_button(QStringLiteral("previous_compared_image"), Icon::chevron_left,
                                 Texts::tr("Previous Compared Image"),
                                 Texts::tr("Activates the compared image opened before this one."),
                                 QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), -1);
    next_ = make_step_button(QStringLiteral("next_compared_image"), Icon::chevron_right,
                             Texts::tr("Next Compared Image"),
                             Texts::tr("Activates the compared image opened after this one."),
                             QKeySequence(Qt::CTRL | Qt::Key_Tab), 1);
}

void ImageWindowStrip::set_comparing(bool comparing) {
    if (comparing == comparing_) {
        return;
    }
    comparing_ = comparing;
    previous_->setVisible(comparing);
    next_->setVisible(comparing);
    updateGeometry();
    place();
}

QToolButton* ImageWindowStrip::button(ViewCommand command) const {
    for (std::size_t i = 0; i < view_commands.size(); ++i) {
        if (view_commands[i] == command) {
            return buttons_[i];
        }
    }
    return nullptr;
}

void ImageWindowStrip::set_name(const QString& name, const QString& tool_tip) {
    tab_->set_name(name, tool_tip);
    updateGeometry();
    place();
}

int ImageWindowStrip::side() const { return std::max(least_button, fontMetrics().height() + 4); }

void ImageWindowStrip::set_drop_mark(StripDropMark mark) {
    if (mark == drop_mark_) {
        return;
    }
    drop_mark_ = mark;
    tab_->set_drop_marked(mark == StripDropMark::name_tab);
    update();
}

QRect ImageWindowStrip::rest_rect() const {
    // Without the divider, which belongs to the view's edge.
    const QRect strip(0, 0, width() - 1, height());
    if (!tab_->isVisible()) {
        return strip;
    }
    const int top = tab_->geometry().bottom() + 1;
    return QRect(0, top, strip.width(), std::max(0, strip.height() - top));
}

int ImageWindowStrip::buttons_height() const {
    const auto count = static_cast<int>(buttons_.size());
    int height = count * (side() + button_gap);
    if (comparing_) {
        height += 2 * side() + button_gap + compare_gap;
    }
    return height;
}

QSize ImageWindowStrip::sizeHint() const {
    return QSize(width_for_side(), buttons_height() + edge + tab_->whole_height());
}

QSize ImageWindowStrip::minimumSizeHint() const {
    return QSize(width_for_side(), buttons_height() + edge);
}

int ImageWindowStrip::width_for_side() const { return side() + 2 * edge + 1; }

void ImageWindowStrip::place() {
    const int s = side();
    const auto count = static_cast<int>(buttons_.size());
    // The buttons at the bottom, the lowest a pixel above the window's lower edge.
    int y = height() - edge;
    for (int i = count - 1; i >= 0; --i) {
        y -= s;
        buttons_[static_cast<std::size_t>(i)]->setGeometry(edge, y, s, s);
        y -= button_gap;
    }
    if (comparing_) {
        // Next directly above the view commands, Previous above it.
        y -= compare_gap - button_gap + s;
        next_->setGeometry(edge, y, s, s);
        y -= button_gap + s;
        previous_->setGeometry(edge, y, s, s);
        y -= button_gap;
    }
    // The tab takes what is left above the buttons, up to its whole height, and gives way
    // first: below its least height it is not shown.
    const int room = std::max(0, y - edge);
    const int height = std::min(room, tab_->whole_height());
    tab_->setGeometry(edge, edge, s, height);
    tab_->setVisible(height >= tab_->least_height());
}

void ImageWindowStrip::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    // A bar beside the image: a step brighter than the view, and a divider along all of the view.
    painter.fillRect(rect(), bar_colour());
    painter.fillRect(QRect(width() - 1, 0, 1, height()), divider_colour());
    if (drop_mark_ == StripDropMark::rest) {
        // A drop adds a layer: the rest of the strip marked as the layers panel marks a drop
        // into a group; the buttons stay readable on the checked fill.
        const QRect rest = rest_rect();
        painter.fillRect(rest, checked_colour());
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(rest).adjusted(1.0, 1.0, -1.0, -1.0));
    }
}

void ImageWindowStrip::resizeEvent(QResizeEvent* /*event*/) { place(); }

void ImageWindowStrip::changeEvent(QEvent* event) {
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        updateGeometry();
        place();
    }
    QWidget::changeEvent(event);
}

} // namespace starbench::app
