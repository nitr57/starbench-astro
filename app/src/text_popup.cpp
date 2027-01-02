// SPDX-License-Identifier: GPL-3.0-or-later

#include "text_popup.h"

#include "floating_process_window.h"
#include "spacing.h"
#include "style.h"

#include <QClipboard>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QTextOption>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

/// The width of a line that reads well, in average characters: what the text gets at least, also
/// where its place in the window is narrower.
constexpr int readable_characters = 60;

/// The height of a text wrapped to a width as the view lays it out. Not the font's line spacing
/// for each line: a line with characters of another font can be higher, and each is rounded.
int height_in_view(const QPlainTextEdit& view, int width) {
    QTextOption option;
    option.setWrapMode(view.wordWrapMode());
    double height = 0.0;
    for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next()) {
        QTextLayout layout(block.text(), view.font(), view.viewport());
        layout.setTextOption(option);
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLeadingIncluded(true);
            line.setLineWidth(width);
            height += line.height();
        }
        layout.endLayout();
    }
    return static_cast<int>(std::ceil(height));
}

} // namespace

TextPopup* TextPopup::open(const QString& text, QWidget& place) {
    auto* popup = new TextPopup(text, place);
    popup->place_over(place);
    popup->show();
    popup->view_->setFocus(Qt::PopupFocusReason);
    return popup;
}

TextPopup::TextPopup(const QString& text, QWidget& place) : QFrame(&place, Qt::Popup), text_(text) {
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
    // As high as place_over makes it: a window that can grow in height opens at least 100 high.
    view_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    copy_ = new QPushButton(tr("Copy"), this);
    copy_->setObjectName(QStringLiteral("text_popup_copy"));
    connect(copy_, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(text_); });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(spacing::step_2, spacing::step_2, spacing::step_2, spacing::step_2);
    layout->setSpacing(spacing::step_2);
    layout->addWidget(view_);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(copy_);
    layout->addLayout(row);
}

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
    const int most = std::max(3, room.height() / 2 / line_height) * line_height;
    const int height = height_in_view(*view_, line);
    const int bar = height > most ? view_->verticalScrollBar()->sizeHint().width() : 0;
    const int width = std::min(line + bar + around, room.width());
    // A pixel more than the lines, so that rounding does not bring the scroll bar.
    view_->setFixedHeight(std::min(height, most) + 1);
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
