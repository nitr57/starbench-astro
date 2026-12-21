// SPDX-License-Identifier: GPL-3.0-or-later

#include "help_tip.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCursor>
#include <QEvent>
#include <QFrame>
#include <QHelpEvent>
#include <QTextDocumentFragment>
#include <QToolTip>
#include <QVariant>
#include <QWidget>

namespace starbench::app {

namespace {

/// The property of a scope that names its tip, so that an inner scope wins over an outer one.
constexpr const char* tip_property = "starbench_help_tip";

/// A widget that only holds others: where the pointer rests on one, the fallback may be shown.
bool plain_container(const QWidget* widget) {
    const QMetaObject* meta = widget->metaObject();
    return meta == &QWidget::staticMetaObject || meta == &QFrame::staticMetaObject;
}

/// Different rows of a view share one viewport, but each has its own tooltip.
QModelIndex item_at(QWidget* widget, const QPoint& point) {
    auto* view = qobject_cast<QAbstractItemView*>(widget->parentWidget());
    return view != nullptr && view->viewport() == widget ? view->indexAt(point) : QModelIndex();
}

/// A text as a paragraph of rich text, so that the tooltip wraps it at words; its own line
/// breaks stay. Rich text stays as it is.
QString paragraph(const QString& text, bool after_another) {
    if (Qt::mightBeRichText(text)) {
        return text;
    }
    return QStringLiteral("<p style=\"white-space:pre-wrap; margin:0;%1\">%2</p>")
        .arg(after_another ? QStringLiteral(" margin-top:6px;") : QString(), text.toHtmlEscaped());
}

QString plain(const QString& text) {
    return Qt::mightBeRichText(text) ? QTextDocumentFragment::fromHtml(text).toPlainText() : text;
}

} // namespace

bool HelpTip::asking_ = false;

HelpTip::HelpTip(QWidget* scope) : QObject(scope), scope_(scope) {
    scope_->setProperty(tip_property, QVariant::fromValue<QObject*>(this));
    qApp->installEventFilter(this);
}

HelpTip::~HelpTip() {
    if (qApp != nullptr) {
        qApp->removeEventFilter(this);
    }
}

void HelpTip::set_text(const QString& text) {
    const bool changed = text != text_;
    text_ = text;
    follow(changed);
}

void HelpTip::set_fallback(const QString& text) {
    if (text == fallback_) {
        return;
    }
    fallback_ = text;
    follow();
}

QString HelpTip::compose(const QString& own, const QString& help) {
    if (help.isEmpty()) {
        return own;
    }
    const QString own_text = plain(own).trimmed();
    if (own_text.isEmpty() || own_text == help.trimmed()) {
        return paragraph(help, false);
    }
    if (own_text.contains(help.trimmed())) {
        return paragraph(own, false);
    }
    return paragraph(own, false) + paragraph(help, true);
}

bool HelpTip::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::ToolTip || asking_ || !watched->isWidgetType()) {
        return QObject::eventFilter(watched, event);
    }
    auto* widget = static_cast<QWidget*>(watched);
    if ((text_.isEmpty() && fallback_.isEmpty()) || !explains(widget)) {
        return QObject::eventFilter(watched, event);
    }
    return show_for(widget, *static_cast<QHelpEvent*>(event));
}

bool HelpTip::explains(const QWidget* widget) const {
    for (const QWidget* part = widget; part != nullptr; part = part->parentWidget()) {
        if (const QVariant tip = part->property(tip_property); tip.isValid()) {
            return tip.value<QObject*>() == this;
        }
        if (part->isWindow()) {
            return false;
        }
    }
    return false;
}

QString HelpTip::own_tooltip(QWidget* widget, const QHelpEvent& event) {
    // The widget, and the parents Qt passes the event on to, show what they would without the
    // explanation; what is on screen then is theirs. An event no one took shows nothing.
    QHelpEvent asked(QEvent::ToolTip, event.pos(), event.globalPos());
    asking_ = true;
    const bool handled = QCoreApplication::sendEvent(widget, &asked);
    asking_ = false;
    if (!handled || !asked.isAccepted() || !QToolTip::isVisible()) {
        return {};
    }
    return QToolTip::text();
}

bool HelpTip::show_for(QWidget* widget, const QHelpEvent& event) {
    const QString own = own_tooltip(widget, event);
    const bool with_fallback =
        text_.isEmpty() && own.isEmpty() && (widget == scope_ || plain_container(widget));
    const QString shown = compose(own, with_fallback ? fallback_ : text_);
    shown_on_ = widget;
    shown_item_ = item_at(widget, event.pos());
    shown_ = shown;
    if (shown.isEmpty()) {
        QToolTip::hideText();
    } else if (shown != own) {
        QToolTip::showText(event.globalPos(), shown, widget);
    }
    return true;
}

void HelpTip::follow(bool changed) {
    if (shown_on_ == nullptr || !QToolTip::isVisible() || QToolTip::text() != shown_) {
        return;
    }
    // Only while the pointer is still on the widget: on another, its own tooltip comes.
    const QPoint global = QCursor::pos();
    const QWidget* under = QApplication::widgetAt(global);
    if (under == nullptr || (under != shown_on_ && !shown_on_->isAncestorOf(under))) {
        return;
    }
    const QPoint point = shown_on_->mapFromGlobal(global);
    if (!changed && shown_item_ == item_at(shown_on_, point)) {
        return;
    }
    // Ask again at the new position. Even an unchanged explanation (two eyes in the Layers
    // panel, for instance) can belong to a different item now.
    show_for(shown_on_, QHelpEvent(QEvent::ToolTip, point, global));
}

} // namespace starbench::app
