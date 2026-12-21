// SPDX-License-Identifier: GPL-3.0-or-later

#include "small_widgets.h"

#include "icons.h"
#include "spacing.h"
#include "style.h"

#include <QApplication>
#include <QDockWidget>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>

namespace starbench::app {

// --- BusyIndicator --------------------------------------------------------------------------

BusyIndicator::BusyIndicator(QWidget* parent) : QWidget(parent) {
    setFixedSize(sizeHint());
    timer_.setInterval(80);
    connect(&timer_, &QTimer::timeout, this, [this] {
        angle_ = (angle_ + 30) % 360;
        update();
    });
}

void BusyIndicator::set_busy(bool busy) {
    if (busy == busy_) {
        return;
    }
    busy_ = busy;
    if (busy_) {
        timer_.start();
    } else {
        timer_.stop();
    }
    update();
}

void BusyIndicator::paintEvent(QPaintEvent* /*event*/) {
    if (!busy_) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(accent_colour(), 2.0, Qt::SolidLine, Qt::RoundCap));
    const QRectF circle = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
    // Angles of QPainter::drawArc are in sixteenths of a degree.
    painter.drawArc(circle, -angle_ * 16, 270 * 16);
}

// --- ElidedLabel ----------------------------------------------------------------------------

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
    setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

QSize ElidedLabel::minimumSizeHint() const { return {0, QLabel::minimumSizeHint().height()}; }

bool ElidedLabel::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip && toolTip().isEmpty() &&
        fontMetrics().horizontalAdvance(text()) > contentsRect().width()) {
        // The whole text, where it is cut and its owner says nothing else.
        QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), text(), this);
        return true;
    }
    return QLabel::event(event);
}

void ElidedLabel::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRect area = contentsRect();
    painter.setPen(
        palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, foregroundRole()));
    painter.drawText(area, static_cast<int>(alignment()) | Qt::TextSingleLine,
                     fontMetrics().elidedText(text(), Qt::ElideRight, area.width()));
}

ElidedLabel* empty_panel_line(const QString& text, QWidget* parent) {
    auto* line = new ElidedLabel(parent);
    line->setText(text);
    line->setAlignment(Qt::AlignCenter);
    line->setMargin(spacing::panel_padding);
    QPalette colours = line->palette();
    colours.setColor(QPalette::WindowText, muted_text_colour());
    line->setPalette(colours);
    return line;
}

// --- PanelHeader and FoldedPanelStrip -------------------------------------------------------

namespace {

/// The side of the symbols in headers and strips, and the room around the title.
constexpr int header_symbol = 16;
constexpr int header_gap = 6;
/// The room the grip of a panel header takes at the right, before the buttons.
constexpr int grip_room = 16;

/// Whether the widget has the keyboard focus and the user moves it with the keyboard.
bool keyboard_focus(const QWidget& widget) {
    return widget.hasFocus() && widget.window() != nullptr &&
           widget.window()->testAttribute(Qt::WA_KeyboardFocusChange);
}

/// The box of the fold chevron: the hover fill while the pointer is over what a click acts on
/// (over), a darker fill while it is pressed, and the ring of keyboard focus.
void draw_fold_box(QPainter& painter, const QAbstractButton& button, const QRect& box, Icon chevron,
                   bool over) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (button.isDown() || over) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(button.isDown() ? separator_colour() : hover_colour());
        painter.drawRoundedRect(QRectF(box), 4.0, 4.0);
    }
    if (keyboard_focus(button)) {
        painter.setPen(QPen(focus_colour(), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
    }
    painter.restore();
    const QRectF symbol(box.center().x() + 1.0 - header_symbol / 2.0,
                        box.center().y() + 1.0 - header_symbol / 2.0, header_symbol, header_symbol);
    draw_icon(painter, chevron, symbol, over ? text_colour() : secondary_text_colour());
}

/// The font of a title: of the title weight.
QFont title_weighted(QFont font) {
    font.setWeight(title_weight);
    return font;
}

} // namespace

PanelHeader::PanelHeader(const QString& title, Icon fold, QWidget* parent)
    : QAbstractButton(parent), fold_(fold) {
    setText(title);
    setAccessibleName(title);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    subject_ = new ElidedLabel(this);
    // The header takes the pointer over the subject too: there a click does nothing, and the
    // header shows the subject's tooltip (event()).
    subject_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    QPalette colours = subject_->palette();
    colours.setColor(QPalette::WindowText, secondary_text_colour());
    subject_->setPalette(colours);
    place_subject();
}

int PanelHeader::height_for(const QFontMetrics& metrics) {
    return std::max(26, metrics.height() + 10);
}

QRect PanelHeader::fold_box(int extent) { return {3, 3, extent - 6, extent - 6}; }

void PanelHeader::set_fold_icon(Icon icon) {
    fold_ = icon;
    update();
}

void PanelHeader::set_symbol(std::optional<Icon> symbol) {
    symbol_ = symbol;
    place_subject();
    updateGeometry();
    update();
}

QFont PanelHeader::title_font() const { return title_weighted(font()); }

int PanelHeader::title_left() const {
    int x = fold_box(height_for(fontMetrics())).right() + 1 + header_gap;
    if (symbol_) {
        x += header_symbol + header_gap;
    }
    return x;
}

int PanelHeader::title_right() const {
    return title_left() + QFontMetrics(title_font()).horizontalAdvance(text());
}

namespace {

/// The property that marks a switch of a header (PanelHeader::add_switch).
constexpr const char* header_switch_property = "starbench_header_switch";

} // namespace

int PanelHeader::button_width(const QAbstractButton& button) const {
    if (button.property(header_switch_property).toBool()) {
        return button.fontMetrics().horizontalAdvance(button.text()) + 12;
    }
    return height_for(fontMetrics()) - 6;
}

int PanelHeader::buttons_width() const {
    int width = 0;
    for (const QAbstractButton* button : buttons_) {
        if (!button->isHidden()) {
            width += button_width(*button) + 2;
        }
    }
    return width;
}

QRect PanelHeader::grip_rect() const {
    if (!movable()) {
        return {};
    }
    // The points of the grip take the middle of its symbol's box; the box overlaps the gap
    // before the buttons and the edge by what it has empty at its sides.
    return {width() - buttons_width() - grip_room, (height() - header_symbol) / 2, header_symbol,
            header_symbol};
}

void PanelHeader::place_subject() {
    const int left = title_right() + header_gap + 2;
    const int buttons = buttons_width() + (dock() != nullptr ? grip_room : 0);
    subject_->setGeometry(left, 0, std::max(0, width() - left - header_gap - buttons), height());
    // The buttons from the right end, in the order they were added, in boxes of the size of the
    // chevron's.
    const int extent = height_for(fontMetrics());
    int x = width() - 2 - buttons_width();
    for (QAbstractButton* button : buttons_) {
        if (!button->isHidden()) {
            const int box = button_width(*button);
            button->setGeometry(x, (height() - (extent - 6)) / 2, box, extent - 6);
            x += box + 2;
        }
    }
}

QAbstractButton* PanelHeader::add_button(Icon symbol, const QString& text, const QString& name) {
    auto* button = new QToolButton(this);
    button->setObjectName(name);
    button->setIcon(line_icon(symbol));
    button->setIconSize(QSize(header_symbol, header_symbol));
    button->setAutoRaise(true);
    button->setText(text);
    button->setToolTip(text);
    button->setAccessibleName(text);
    button->setFocusPolicy(Qt::TabFocus);
    buttons_.push_back(button);
    place_subject();
    updateGeometry();
    return button;
}

QAbstractButton* PanelHeader::add_switch(const QString& text, const QString& tip,
                                         const QString& name) {
    auto* button = new QToolButton(this);
    button->setObjectName(name);
    button->setProperty(header_switch_property, true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // Quiet as the header's other buttons; checked, it is filled.
    button->setAutoRaise(true);
    button->setCheckable(true);
    button->setText(text);
    button->setToolTip(tip);
    button->setAccessibleName(text);
    button->setFocusPolicy(Qt::TabFocus);
    buttons_.push_back(button);
    place_subject();
    updateGeometry();
    return button;
}

void PanelHeader::set_buttons_visible(bool visible) {
    for (QAbstractButton* button : buttons_) {
        // The switches stay: they belong to the panel, not to its place.
        if (!button->property(header_switch_property).toBool()) {
            button->setVisible(visible);
        }
    }
    place_subject();
    updateGeometry();
    update();
}

QWidget* PanelHeader::dock() const {
    auto* dock = qobject_cast<QDockWidget*>(parentWidget());
    return dock != nullptr && dock->titleBarWidget() == this ? dock : nullptr;
}

bool PanelHeader::movable() const {
    const auto* target = qobject_cast<const QDockWidget*>(dock());
    return target != nullptr && target->features().testFlag(QDockWidget::DockWidgetMovable);
}

void PanelHeader::pass_to_dock(const QMouseEvent& event, QEvent::Type type, Qt::MouseButton button,
                               Qt::MouseButtons buttons, QPointF position) {
    QWidget* target = dock();
    if (target == nullptr) {
        return;
    }
    const QPointF local = position + QPointF(mapTo(target, QPoint(0, 0)));
    QMouseEvent passed(type, local, mapToGlobal(position), button, buttons, event.modifiers(),
                       event.pointingDevice());
    QCoreApplication::sendEvent(target, &passed);
}

void PanelHeader::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    clicking_ = hitButton(event->position().toPoint());
    if (!clicking_ && dock() == nullptr) {
        event->ignore();
        return;
    }
    pressed_at_ = event->position();
    dragging_ = false;
    refused_ = false;
    setDown(clicking_);
    // The dock widget prepares its drag at once; it starts only when the pointer moves.
    passed_ = movable();
    if (passed_) {
        pass_to_dock(*event, QEvent::MouseButtonPress, Qt::LeftButton, event->buttons(),
                     event->position());
    }
    event->accept();
}

void PanelHeader::mouseDoubleClickEvent(QMouseEvent* event) {
    // A second click is a click; a double-click does not float or dock the panel, so that
    // folding and unfolding quickly does nothing else.
    mousePressEvent(event);
}

void PanelHeader::mouseMoveEvent(QMouseEvent* event) {
    if (!pressed_at_) {
        event->ignore();
        return;
    }
    QWidget* target = dock();
    const bool far =
        (event->position() - *pressed_at_).manhattanLength() >= QApplication::startDragDistance();
    if (!dragging_ && target != nullptr && far && !passed_) {
        // The pointer moved, but the dock widget may not: no click any more, and no drag.
        clicking_ = false;
        setDown(false);
        if (!refused_) {
            refused_ = true;
            emit drag_refused();
        }
        return;
    }
    if (!dragging_ && target != nullptr && far) {
        // The pointer moved: no click any more, but the drag of the dock widget.
        dragging_ = true;
        clicking_ = false;
        setDown(false);
        update_pointer();
        update();
        if (target->isWindow() &&
            QGuiApplication::platformName().startsWith(QLatin1String("wayland")) &&
            target->windowHandle() != nullptr) {
            // There a program cannot place its windows itself; the system moves the floating
            // panel, which the panel's button puts back.
            pass_to_dock(*event, QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton,
                         *pressed_at_);
            target->windowHandle()->startSystemMove();
            pressed_at_.reset();
            return;
        }
    }
    if (dragging_) {
        pass_to_dock(*event, QEvent::MouseMove, Qt::NoButton, event->buttons(), event->position());
        return;
    }
    if (clicking_) {
        setDown(hitButton(event->position().toPoint()));
    }
}

void PanelHeader::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !pressed_at_) {
        event->ignore();
        return;
    }
    const bool click = clicking_ && hitButton(event->position().toPoint());
    pressed_at_.reset();
    clicking_ = false;
    dragging_ = false;
    setDown(false);
    update_pointer();
    update();
    if (passed_) {
        pass_to_dock(*event, QEvent::MouseButtonRelease, Qt::LeftButton, event->buttons(),
                     event->position());
    }
    passed_ = false;
    if (click) {
        this->click();
    }
}

bool PanelHeader::hitButton(const QPoint& pos) const {
    return pos.x() < title_right() + header_gap && rect().contains(pos);
}

bool PanelHeader::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
    case QEvent::HoverLeave: {
        const bool inside = event->type() != QEvent::HoverLeave;
        const QPoint position = static_cast<QHoverEvent*>(event)->position().toPoint();
        const bool hot = inside && hitButton(position);
        // The rest of a dock widget's header drags the panel, where it may move.
        const bool grip_hot = inside && !hot && movable() && rect().contains(position);
        if (hot != hot_ || grip_hot != grip_hot_) {
            hot_ = hot;
            grip_hot_ = grip_hot;
            update_pointer();
            update();
        }
        break;
    }
    case QEvent::ParentChange:
    case QEvent::Show:
        // Whether the header is a dock widget's title bar, and with it the grip, may have
        // changed.
        place_subject();
        break;
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (subject_->geometry().contains(help->pos()) && !subject_->text().isEmpty()) {
            QToolTip::showText(help->globalPos(), subject_->toolTip(), this, subject_->geometry());
            return true;
        }
        if (!hitButton(help->pos())) {
            if (dock() != nullptr && !movable()) {
                // Held in place: the header's own tooltip, which says so (PanelDock).
                break;
            }
            if (dock() != nullptr) {
                QToolTip::showText(help->globalPos(),
                                   tr("Drag to move the panel: to another edge of the window, "
                                      "onto another panel, or out of the window."),
                                   this);
            } else {
                QToolTip::hideText();
            }
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QAbstractButton::event(event);
}

QSize PanelHeader::sizeHint() const {
    const int subject =
        subject_->text().isEmpty()
            ? 0
            : header_gap + 2 + subject_->fontMetrics().horizontalAdvance(subject_->text());
    return {title_right() + subject + header_gap + buttons_width() +
                (dock() != nullptr ? grip_room : 0),
            height_for(fontMetrics())};
}

QSize PanelHeader::minimumSizeHint() const {
    return {title_right() + header_gap + buttons_width() + (dock() != nullptr ? grip_room : 0),
            height_for(fontMetrics())};
}

void PanelHeader::update_pointer() {
    if (dragging_) {
        setCursor(Qt::ClosedHandCursor);
    } else if (grip_hot_) {
        setCursor(Qt::OpenHandCursor);
    } else {
        unsetCursor();
    }
}

void PanelHeader::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), bar_colour());
    const int extent = height_for(fontMetrics());
    const int top = (height() - extent) / 2;
    draw_fold_box(painter, *this, fold_box(extent).translated(0, top), fold_, hot_);
    if (symbol_) {
        const int x = fold_box(extent).right() + 1 + header_gap;
        draw_icon(painter, *symbol_,
                  QRectF(x, (height() - header_symbol) / 2.0, header_symbol, header_symbol),
                  secondary_text_colour());
    }
    painter.setFont(title_font());
    painter.setPen(text_colour());
    painter.drawText(QRect(title_left(), 0, width() - title_left(), height()),
                     Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text());
    if (const QRect grip = grip_rect(); !grip.isEmpty()) {
        // Quiet until the pointer is where the header drags the panel.
        draw_icon(painter, Icon::grip, grip,
                  grip_hot_ || dragging_ ? text_colour() : secondary_text_colour());
    }
}

void PanelHeader::resizeEvent(QResizeEvent* event) {
    QAbstractButton::resizeEvent(event);
    place_subject();
}

void PanelHeader::changeEvent(QEvent* event) {
    QAbstractButton::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        place_subject();
        updateGeometry();
    }
}

QString subject_tooltip(const QString& name, const QString& file_path) {
    return file_path.isEmpty() ? name : name + QLatin1Char('\n') + file_path;
}

FoldedPanelStrip::FoldedPanelStrip(const QString& title, Icon unfold, QWidget* parent)
    : QAbstractButton(parent), unfold_(unfold) {
    setText(title);
    setAccessibleName(title);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover, true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

void FoldedPanelStrip::set_unfold_icon(Icon icon) {
    unfold_ = icon;
    update();
}

QSize FoldedPanelStrip::sizeHint() const {
    const int extent = PanelHeader::height_for(fontMetrics());
    return {extent, extent + QFontMetrics(title_weighted(font())).horizontalAdvance(text()) + 16};
}

void FoldedPanelStrip::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), bar_colour());
    const int extent = PanelHeader::height_for(fontMetrics());
    // The box of the chevron where the header has it, centred across the strip.
    const QRect box = PanelHeader::fold_box(extent).translated((width() - extent) / 2, 0);
    draw_fold_box(painter, *this, box, unfold_, underMouse());
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(text_colour());
    const QFont font = title_weighted(this->font());
    painter.setFont(font);
    painter.translate(width() / 2.0, extent + 4.0);
    painter.rotate(90.0);
    const QFontMetrics metrics(font);
    painter.drawText(QPointF(0.0, metrics.ascent() / 2.0 - metrics.descent() / 2.0), text());
}

// --- ConsolePanel ---------------------------------------------------------------------------

namespace {

/// The text of the console. Its view is a whole number of lines high, the spare height (less
/// than a line) above it on the same colour, so that the top line is whole while the console
/// shows its last message.
class ConsoleText final : public QTextEdit {
  public:
    using QTextEdit::QTextEdit;

    /// Sets the height of the view for the height of the lines of the text.
    void fit_whole_lines() {
        double line = QFontMetricsF(font()).lineSpacing();
        const QTextLayout* layout = document()->firstBlock().layout();
        if (layout != nullptr && layout->lineCount() > 0 && layout->lineAt(0).height() > 0.0) {
            line = layout->lineAt(0).height();
        }
        const double margin = document()->documentMargin();
        const double room = contentsRect().height() - margin;
        const int spare = room > line ? static_cast<int>(std::fmod(room, line)) : 0;
        if (spare != viewportMargins().top()) {
            setViewportMargins(0, spare, 0, 0);
        }
    }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QTextEdit::resizeEvent(event);
        fit_whole_lines();
    }
};

} // namespace

ConsolePanel::ConsolePanel(Log& log, QWidget* parent) : QWidget(parent) {
    header_ = new PanelHeader(tr("Console"), Icon::chevron_down, this);
    header_->setObjectName(QStringLiteral("console_header"));
    header_->set_symbol(Icon::console);
    header_->setToolTip(tr("Shows or hides the messages."));
    // The count of errors, after the title.
    QPalette count_colours = header_->subject()->palette();
    count_colours.setColor(QPalette::WindowText, problem_colour());
    header_->subject()->setPalette(count_colours);

    auto* text = new ConsoleText(this);
    text_ = text;
    text_->setObjectName(QStringLiteral("console_text"));
    text_->setReadOnly(true);
    text_->setAcceptRichText(false);
    // Fixed width, at the one size of the interface.
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    text_->setFont(fixed);
    text_->document()->setMaximumBlockCount(5000);
    text_->setFrameShape(QFrame::NoFrame);
    // On the panel colour, as the panels beside it; no frame.
    QPalette colours = text_->palette();
    colours.setColor(QPalette::Base, panel_colour());
    colours.setColor(QPalette::Text, text_colour());
    text_->setPalette(colours);
    text_->document()->setDocumentMargin(6);
    // Two lines of messages at the least, rather than the height its scroll bar asks for.
    text_->setMinimumHeight(2 * QFontMetrics(fixed).lineSpacing() + 2 * 6 + 2);
    text->fit_whole_lines();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header_);
    layout->addWidget(text_, 1);

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(&log, &Log::added, this, &ConsolePanel::append);
    for (const LogEntry& entry : log.entries()) {
        append(entry);
    }
}

void ConsolePanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    // The chevron points where the console goes on a click: down to fold, up to unfold.
    header_->set_fold_icon(expanded ? Icon::chevron_down : Icon::chevron_up);
    text_->setVisible(expanded);
    emit expanded_changed(expanded);
}

QString ConsolePanel::text() const { return text_->toPlainText(); }

void ConsolePanel::append(const LogEntry& entry) {
    // The details are for the program log.
    if (entry.detail) {
        return;
    }
    QString prefix;
    QColor colour = text_colour();
    switch (entry.level) {
    case LogLevel::info:
        break;
    case LogLevel::warning:
        prefix = tr("warning: ");
        colour = problem_colour();
        break;
    case LogLevel::error:
        prefix = tr("error: ");
        colour = problem_colour();
        ++errors_;
        break;
    }
    // The time quieter than the message.
    QTextCharFormat time_format;
    time_format.setForeground(muted_text_colour());
    QTextCharFormat format;
    format.setForeground(colour);
    const QString time = entry.time.toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ");
    // The further lines of the message, wrapped or its own, start under its first, not under
    // the time: the message is one block, indented by the width of the time but its first line.
    QTextBlockFormat block;
    const double indent = QFontMetricsF(text_->font()).horizontalAdvance(time);
    block.setLeftMargin(indent);
    block.setTextIndent(-indent);
    QTextCursor cursor(text_->document());
    cursor.movePosition(QTextCursor::End);
    if (text_->document()->isEmpty()) {
        cursor.setBlockFormat(block);
    } else {
        cursor.insertBlock(block);
    }
    cursor.insertText(time, time_format);
    QString message = prefix + entry.text;
    message.replace(QLatin1Char('\n'), QChar::LineSeparator);
    cursor.insertText(message, format);
    static_cast<ConsoleText*>(text_)->fit_whole_lines();
    text_->verticalScrollBar()->setValue(text_->verticalScrollBar()->maximum());
    const QString count = errors_ == 0 ? QString() : tr("%n error(s)", nullptr, errors_);
    header_->subject()->setText(count);
    header_->subject()->setToolTip(count);
    if (entry.level == LogLevel::error) {
        set_expanded(true);
    }
}

void TargetButton::set_changed(bool changed) {
    if (property(target_changed_property).toBool() != changed) {
        setProperty(target_changed_property, changed);
        update();
    }
}

void TargetButton::paintEvent(QPaintEvent* event) {
    QToolButton::paintEvent(event);
    if (!property(target_changed_property).toBool()) {
        return;
    }
    // Under the text, as wide as it, in the colour of the text.
    QPainter painter(this);
    const int width = fontMetrics().horizontalAdvance(text());
    const double left = (this->width() - width) / 2.0;
    const double y = (height() + fontMetrics().height()) / 2.0 + 1.0;
    painter.setPen(QPen(isEnabled() ? text_colour() : disabled_text_colour(), 1.5));
    painter.drawLine(QPointF(left, y), QPointF(left + width, y));
}

} // namespace starbench::app
