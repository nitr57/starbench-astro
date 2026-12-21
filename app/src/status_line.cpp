// SPDX-License-Identifier: GPL-3.0-or-later

#include "status_line.h"

#include "spacing.h"
#include "style.h"

#include <QChildEvent>
#include <QEvent>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QResizeEvent>
#include <QSizeGrip>
#include <QStatusTipEvent>
#include <QVariant>

#include <algorithm>

namespace starbench::app {

namespace {

/// Marks a cell that has been given its look.
constexpr char cell_property[] = "starbench_status_cell";
/// The room between a divider and the text of a cell, and after the text.
constexpr int cell_padding = spacing::related;

} // namespace

/// The label of the line: one line of plain text, cut with an ellipsis where it does not fit its
/// width, and then whole in its tooltip. Its width is what the status bar gives it, never what
/// the text would need, so that a long text does not widen the window.
class StatusLine::Line final : public QLabel {
  public:
    explicit Line(QWidget* parent) : QLabel(parent) {
        setObjectName(QStringLiteral("status_text"));
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMinimumWidth(0);
        // The status bar puts its first widget 2 pixels from its left edge and drew its messages
        // at 6: the text stays where the messages always were.
        setContentsMargins(spacing::tight, 0, 0, 0);
    }

    void set_whole(const QString& text) {
        if (text != whole_) {
            whole_ = text;
            fit();
        }
    }
    [[nodiscard]] const QString& whole() const noexcept { return whole_; }
    [[nodiscard]] bool elided() const noexcept { return elided_; }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        fit();
    }

    void changeEvent(QEvent* event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
            fit();
        }
    }

  private:
    void fit() {
        // One line: line breaks of a message read as spaces.
        QString one_line = whole_;
        one_line.replace(QLatin1Char('\n'), QLatin1Char(' '));
        const int room = std::max(0, contentsRect().width() - 2 * std::max(0, margin()));
        const QString shown = fontMetrics().elidedText(one_line, Qt::ElideRight, room);
        elided_ = shown != one_line;
        setText(shown);
        // As rich text the tooltip wraps at a readable width; the text itself is escaped, as it
        // may hold "<" (an expression, for example).
        setToolTip(elided_ ? QStringLiteral("<p style='white-space:pre-wrap'>") +
                                 whole_.toHtmlEscaped() + QStringLiteral("</p>")
                           : QString());
    }

    QString whole_;
    bool elided_ = false;
};

StatusLine::StatusLine(QMainWindow& window) : QStatusBar(&window) {
    setObjectName(QStringLiteral("status_line"));
    // The line is a permanent widget, the first of them: a status bar hides its other widgets
    // while it has a message, and draws the message itself only left of the first permanent
    // widget, where there is no room now. The line shows the message instead.
    line_ = new Line(this);
    addPermanentWidget(line_, 1);
    window.setStatusBar(this);
    window.installEventFilter(this);
    connect(this, &QStatusBar::messageChanged, this, &StatusLine::update_line);
    update_line();
}

QLabel* StatusLine::line() const noexcept { return line_; }

bool StatusLine::elided() const { return line_->elided(); }

void StatusLine::set_hint(const QString& text) {
    if (text != hint_) {
        hint_ = text;
        update_line();
    }
}

void StatusLine::set_explanation(QObject* source, const QString& text) {
    const auto given = std::find_if(explanations_.begin(), explanations_.end(),
                                    [source](const auto& entry) { return entry.first == source; });
    if (given != explanations_.end()) {
        if (given->second == text) {
            return;
        }
        explanations_.erase(given);
    }
    if (!text.isEmpty()) {
        explanations_.emplace_back(source, text);
        if (source != this &&
            std::find(watched_.begin(), watched_.end(), source) == watched_.end()) {
            watched_.push_back(source);
            connect(source, &QObject::destroyed, this, [this, source] {
                std::erase(watched_, source);
                std::erase_if(explanations_,
                              [source](const auto& entry) { return entry.first == source; });
                update_line();
            });
        }
    }
    update_line();
}

QString StatusLine::explanation() const {
    return explanations_.empty() ? QString() : explanations_.back().second;
}

StatusLine::Shown StatusLine::shown() const {
    if (!currentMessage().isEmpty()) {
        return Shown::message;
    }
    if (!explanations_.empty()) {
        return Shown::explanation;
    }
    return hint_.isEmpty() ? Shown::nothing : Shown::hint;
}

QString StatusLine::text() const {
    switch (shown()) {
    case Shown::message:
        return currentMessage();
    case Shown::explanation:
        return explanation();
    case Shown::hint:
        return hint_;
    case Shown::nothing:
        break;
    }
    return {};
}

void StatusLine::update_line() {
    // A message in the colour of text; explanations and hints, which only describe, in the
    // secondary text colour.
    const QColor colour = shown() == Shown::message ? text_colour() : secondary_text_colour();
    if (line_->palette().color(QPalette::WindowText) != colour) {
        QPalette colours = line_->palette();
        colours.setColor(QPalette::WindowText, colour);
        line_->setPalette(colours);
    }
    line_->set_whole(text());
}

std::vector<QWidget*> StatusLine::cells() const {
    std::vector<QWidget*> found;
    for (QObject* child : children()) {
        auto* widget = qobject_cast<QWidget*>(child);
        if (widget != nullptr && widget != line_ && qobject_cast<QSizeGrip*>(widget) == nullptr &&
            !widget->isWindow()) {
            found.push_back(widget);
        }
    }
    return found;
}

bool StatusLine::event(QEvent* event) {
    if (event->type() == QEvent::ChildPolished) {
        // A cell at the right, such as the device: quiet, in the secondary text colour, with
        // room for the divider before it.
        auto* widget = qobject_cast<QWidget*>(static_cast<QChildEvent*>(event)->child());
        const std::vector<QWidget*> all = cells();
        if (widget != nullptr && std::find(all.begin(), all.end(), widget) != all.end() &&
            !widget->property(cell_property).toBool()) {
            widget->setProperty(cell_property, true);
            QPalette colours = widget->palette();
            colours.setColor(QPalette::WindowText, secondary_text_colour());
            widget->setPalette(colours);
            if (auto* label = qobject_cast<QLabel*>(widget)) {
                label->setContentsMargins(cell_padding, 0, cell_padding, 0);
            }
        }
    }
    return QStatusBar::event(event);
}

void StatusLine::paintEvent(QPaintEvent* event) {
    QStatusBar::paintEvent(event);
    QPainter painter(this);
    for (const QWidget* cell : cells()) {
        if (cell->isVisible()) {
            // The divider before the cell, in the band of the text.
            const QRect r = cell->geometry();
            painter.fillRect(QRect(r.left(), r.top() + 3, 1, std::max(0, r.height() - 6)),
                             divider_colour());
        }
    }
}

bool StatusLine::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parent() && event->type() == QEvent::StatusTip) {
        // A main window would show the tip as a message, which would wipe out the message there
        // is; here it is an explanation, and an empty tip takes it back.
        set_explanation(this, static_cast<QStatusTipEvent*>(event)->tip());
        return true;
    }
    return QStatusBar::eventFilter(watched, event);
}

} // namespace starbench::app
