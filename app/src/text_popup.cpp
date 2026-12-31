// SPDX-License-Identifier: GPL-3.0-or-later

#include "text_popup.h"

#include "floating_process_window.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <QClipboard>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextDocument>
#include <QTextOption>
#include <QVBoxLayout>

#include <algorithm>

namespace starbench::app {

namespace {

/// The width of a line that reads well, in average characters: what the text gets at least, also
/// where its place in the window is narrower.
constexpr int readable_characters = 60;

} // namespace

TextPopup* TextPopup::open(const QString& text, QWidget& place) {
    auto* popup = new TextPopup(text, place);
    popup->place_over(place);
    popup->show();
    popup->view_->setFocus(Qt::PopupFocusReason);
    return popup;
}

TextPopup::TextPopup(const QString& text, QWidget& place) : QFrame(&place, Qt::Popup) {
    setObjectName(QStringLiteral("text_popup"));
    setAttribute(Qt::WA_DeleteOnClose);
    // The frame and the ground of a tooltip, which shows the same text.
    setFrameStyle(static_cast<int>(QFrame::StyledPanel) | static_cast<int>(QFrame::Plain));
    QPalette colours = QGuiApplication::palette();
    colours.setColor(QPalette::Window, control_colour());
    colours.setColor(QPalette::Base, control_colour());
    colours.setColor(QPalette::Text, text_colour());
    setPalette(colours);
    setAutoFillBackground(true);

    view_ = new QPlainTextEdit(this);
    view_->setObjectName(QStringLiteral("text_popup_text"));
    view_->setFrameShape(QFrame::NoFrame);
    view_->setReadOnly(true);
    view_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    // As the place wraps it: at words, and within a word longer than a line (a path).
    view_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    view_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view_->document()->setDocumentMargin(0);
    // Read only: no caret at the start of the text.
    view_->setCursorWidth(0);
    view_->setPalette(colours);
    view_->setFont(place.font());
    view_->setPlainText(text);

    copy_ = new QPushButton(tr("Copy"), this);
    copy_->setObjectName(QStringLiteral("text_popup_copy"));
    connect(copy_, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(this->text()); });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(spacing::step_2, spacing::step_2, spacing::step_2, spacing::step_2);
    layout->setSpacing(spacing::step_2);
    layout->addWidget(view_, 1);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(copy_);
    layout->addLayout(row);
}

QString TextPopup::text() const { return view_->toPlainText(); }

void TextPopup::place_over(const QWidget& place) {
    const QRect covered(place.mapToGlobal(QPoint(0, 0)), place.size());
    const QRect room = FloatingProcessWindow::available_room(covered, place.screen());
    const QFontMetrics metrics(view_->font());
    const int around = 2 * (frameWidth() + spacing::step_2);

    // Across: the place itself, and at least a line that reads well.
    const int line =
        std::min(std::max(covered.width(), metrics.averageCharWidth() * readable_characters),
                 room.width() - around);
    // Down: the lines of the text, and beyond half the screen a scroll bar beside them.
    const int line_height = metrics.lineSpacing();
    const int most = std::max(3, room.height() / 2 / line_height);
    const int lines = wrapped_line_count(text(), view_->font(), line);
    const int bar = lines > most ? view_->verticalScrollBar()->sizeHint().width() : 0;
    const int width = std::min(line + bar + around, room.width());
    // A pixel more than the lines, so that rounding does not bring the scroll bar.
    view_->setFixedHeight(std::clamp(lines, 1, most) * line_height + 1);
    setFixedWidth(width);
    adjustSize();

    // Its text over the text it completes, moved in where the screen ends.
    QRect frame(covered.topLeft() - QPoint(around / 2, around / 2), size());
    frame.moveRight(std::min(frame.right(), room.right()));
    frame.moveBottom(std::min(frame.bottom(), room.bottom()));
    frame.moveLeft(std::max(frame.left(), room.left()));
    frame.moveTop(std::max(frame.top(), room.top()));
    setGeometry(frame);
}

} // namespace starbench::app
