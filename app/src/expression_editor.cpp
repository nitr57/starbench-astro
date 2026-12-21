// SPDX-License-Identifier: GPL-3.0-or-later

#include "expression_editor.h"

#include "file_io.h"
#include "form_layout.h"
#include "style.h"

#include <QAction>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenu>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>

namespace starbench::app {

namespace {

/// Most characters of an example in the menu.
constexpr int example_characters = 60;

/// Lines of text the field shows without scrolling.
constexpr int shown_lines = 4;

/// Lines of the reference list.
constexpr int reference_lines = 9;

/// Role of a reference entry's usage, when a double click can write it into the text.
constexpr int insert_role = Qt::UserRole + 1;
/// Role that marks an entry written as it is, without selecting its arguments.
constexpr int whole_role = Qt::UserRole + 2;

QString shortened(QString text, int characters) {
    text = text.simplified();
    return text.size() <= characters ? text : text.left(characters - 1) + QChar(0x2026);
}

/// Whether the usage of a reference entry can be written into a text as it is: a single name or
/// call, not a list of operators.
bool insertable(const QString& usage) {
    if (usage.isEmpty() || !(usage.front().isLetter() || usage.front() == QLatin1Char('_'))) {
        return false;
    }
    int depth = 0;
    for (const QChar c : usage) {
        if (c == QLatin1Char('(')) {
            ++depth;
        } else if (c == QLatin1Char(')')) {
            --depth;
        } else if (c == QLatin1Char(',') && depth == 0) {
            return false;
        }
    }
    return true;
}

} // namespace

ExpressionEditor::ExpressionEditor(const ParameterDeclaration& parameter, QWidget* parent)
    : QWidget(parent) {
    const auto& kind = std::get<TextParameter>(parameter.kind);
    const QString identifier = to_qstring(parameter.identifier);
    setObjectName(identifier);

    edit_ = new QPlainTextEdit(this);
    edit_->setObjectName(identifier + QStringLiteral("_text"));
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed.setPointSizeF(font().pointSizeF());
    edit_->setFont(fixed);
    edit_->setTabChangesFocus(true);
    edit_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    edit_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    const QFontMetrics metrics(fixed);
    const int frame =
        2 * (edit_->frameWidth() + static_cast<int>(edit_->document()->documentMargin()));
    edit_->setMinimumHeight(metrics.lineSpacing() * 2 + frame);
    edit_->setFixedHeight(metrics.lineSpacing() * shown_lines + frame);
    edit_->installEventFilter(this);

    examples_ = new QToolButton(this);
    examples_->setObjectName(identifier + QStringLiteral("_examples"));
    examples_->setText(tr("Examples"));
    examples_->setPopupMode(QToolButton::InstantPopup);
    examples_->setToolTip(tr("Starts from one of these texts."));
    auto* menu = new QMenu(examples_);
    // The text of an example shows when the pointer rests on it.
    menu->setToolTipsVisible(true);
    for (std::size_t i = 0; i < kind.examples.size(); ++i) {
        // Named by what it does where the declaration says so, otherwise by its text.
        const QString text = to_qstring(kind.examples[i]);
        QAction* action =
            menu->addAction(i < kind.example_labels.size() ? to_qstring(kind.example_labels[i])
                                                           : shortened(text, example_characters));
        action->setToolTip(text);
        action->setStatusTip(text);
        connect(action, &QAction::triggered, this, [this, text] { replace_text(text); });
    }
    examples_->setMenu(menu);
    examples_->setEnabled(!kind.examples.empty());
    // The style draws the arrow of the menu in a corner; room for it beside the text.
    examples_->setMinimumWidth(examples_->sizeHint().width() +
                               examples_->fontMetrics().averageCharWidth());

    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    row->addWidget(examples_);

    if (!kind.reference.empty()) {
        reference_button_ = new QToolButton(this);
        reference_button_->setObjectName(identifier + QStringLiteral("_reference_button"));
        reference_button_->setText(tr("Reference"));
        reference_button_->setCheckable(true);
        reference_button_->setToolTip(
            tr("Lists what the text can use; a double click writes a name into the text."));
        row->addWidget(reference_button_);

        reference_ = new QTreeWidget(this);
        reference_->setObjectName(identifier + QStringLiteral("_reference"));
        reference_->setColumnCount(2);
        reference_->setHeaderHidden(true);
        reference_->setRootIsDecorated(false);
        reference_->setIndentation(8);
        // The help wraps onto more lines where the window is narrow.
        reference_->setUniformRowHeights(false);
        reference_->setSelectionMode(QAbstractItemView::SingleSelection);
        reference_->setWordWrap(true);
        reference_->setTextElideMode(Qt::ElideRight);
        reference_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        reference_->header()->setStretchLastSection(true);
        QTreeWidgetItem* group = nullptr;
        for (const TextReference& entry : kind.reference) {
            const QString group_name = to_qstring(entry.group);
            if (group == nullptr || group->text(0) != group_name) {
                group = new QTreeWidgetItem(reference_, QStringList{group_name});
                group->setFirstColumnSpanned(true);
                QFont bold = font();
                bold.setWeight(QFont::DemiBold);
                group->setFont(0, bold);
                group->setFlags(Qt::ItemIsEnabled);
            }
            const QString usage = to_qstring(entry.usage);
            const QString help = to_qstring(entry.help);
            auto* item = new QTreeWidgetItem(group, QStringList{usage, help});
            item->setFont(0, fixed);
            item->setToolTip(0, usage + QStringLiteral(": ") + help);
            item->setToolTip(1, usage + QStringLiteral(": ") + help);
            if (insertable(usage)) {
                item->setData(0, insert_role, usage);
            }
        }
        reference_->expandAll();
        reference_->resizeColumnToContents(0);
        usage_width_ = reference_->columnWidth(0);
        reference_->viewport()->installEventFilter(this);
        reference_->setFixedHeight(QFontMetrics(fixed).lineSpacing() * reference_lines +
                                   2 * reference_->frameWidth() + 8);
        reference_->hide();
        connect(reference_button_, &QToolButton::toggled, this,
                [this](bool shown) { show_reference(shown); });
        connect(reference_, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem* item) { insert_entry(item); });
    }
    row->addStretch(1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addWidget(edit_);
    layout->addLayout(row);
    if (reference_ != nullptr) {
        layout->addWidget(reference_);
    }

    delay_.setSingleShot(true);
    delay_.setInterval(check_delay);
    connect(&delay_, &QTimer::timeout, this, &ExpressionEditor::flush);
    connect(edit_, &QPlainTextEdit::textChanged, this, &ExpressionEditor::edited);
    set_text(kind.default_value);
}

ExpressionEditor::~ExpressionEditor() {
    // The parts are destroyed after the members; what they signal on the way must not reach the
    // editor any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

std::string ExpressionEditor::text() const {
    const QString current = edit_->toPlainText();
    return current == shown_ ? exact_ : current.toStdString();
}

void ExpressionEditor::set_text(const std::string& text) {
    delay_.stop();
    exact_ = text;
    {
        const QSignalBlocker blocker(edit_);
        edit_->setPlainText(to_qstring(text));
    }
    shown_ = edit_->toPlainText();
    reported_ = text;
    mark(std::nullopt, {});
}

void ExpressionEditor::edited() {
    // A mark belongs to the text that was checked; it goes until the engine checks again.
    mark(std::nullopt, {});
    delay_.start();
}

void ExpressionEditor::flush() {
    delay_.stop();
    std::string now = text();
    if (now != reported_) {
        reported_ = std::move(now);
        emit changed();
    }
}

void ExpressionEditor::replace_text(const QString& text) {
    // Through a cursor, so that Undo in the field brings the text before back.
    QTextCursor cursor(edit_->document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    flush();
}

void ExpressionEditor::insert_entry(QTreeWidgetItem* item) {
    const QString usage = item == nullptr ? QString() : item->data(0, insert_role).toString();
    if (usage.isEmpty()) {
        return;
    }
    QTextCursor cursor = edit_->textCursor();
    const int start = cursor.position();
    cursor.insertText(usage);
    // The arguments are selected, so that typing replaces them.
    const int open = static_cast<int>(usage.indexOf(QLatin1Char('(')));
    if (!item->data(0, whole_role).toBool() && open >= 0 && usage.endsWith(QLatin1Char(')')) &&
        usage.size() > open + 2) {
        cursor.setPosition(start + open + 1);
        cursor.setPosition(start + static_cast<int>(usage.size()) - 1, QTextCursor::KeepAnchor);
    }
    edit_->setTextCursor(cursor);
    edit_->setFocus(Qt::OtherFocusReason);
}

void ExpressionEditor::mark(std::optional<std::size_t> offset, const std::string& checked) {
    std::optional<int> position;
    if (offset && checked == text()) {
        const std::size_t bytes = std::min(*offset, checked.size());
        const auto characters = static_cast<int>(
            QString::fromUtf8(checked.data(), static_cast<qsizetype>(bytes)).size());
        const int length = static_cast<int>(edit_->document()->characterCount()) - 1;
        if (length > 0) {
            int at = std::clamp(characters, 0, length);
            // A mistake at the end, or at a line break, marks the visible character before it.
            while (at > 0 && (at == length ||
                              edit_->document()->characterAt(at) == QChar::ParagraphSeparator)) {
                --at;
            }
            position = at;
        }
    }
    if (position == marked_) {
        return;
    }
    marked_ = position;
    QList<QTextEdit::ExtraSelection> selections;
    if (marked_) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = QTextCursor(edit_->document());
        selection.cursor.setPosition(*marked_);
        // A name or a number is marked whole, anything else as its one character.
        const QTextDocument& document = *edit_->document();
        const auto word = [&](int at) {
            const QChar c = document.characterAt(at);
            return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('.');
        };
        int end = *marked_ + 1;
        if (word(*marked_)) {
            while (end < document.characterCount() - 1 && word(end)) {
                ++end;
            }
        }
        selection.cursor.setPosition(end, QTextCursor::KeepAnchor);
        selection.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        selection.format.setUnderlineColor(problem_colour());
        QColor tint = problem_colour();
        tint.setAlpha(80);
        selection.format.setBackground(tint);
        selections << selection;
    }
    edit_->setExtraSelections(selections);
}

void ExpressionEditor::set_inserted_entries(const QString& title,
                                            const QList<InsertedEntry>& entries) {
    if (reference_ == nullptr) {
        return;
    }
    if (inserted_ != nullptr && (title.isEmpty() || inserted_->text(0) != title)) {
        delete inserted_;
        inserted_ = nullptr;
    }
    if (title.isEmpty()) {
        return;
    }
    if (inserted_ == nullptr) {
        inserted_ = new QTreeWidgetItem(QStringList{title});
        reference_->insertTopLevelItem(0, inserted_);
        inserted_->setFirstColumnSpanned(true);
        QFont bold = font();
        bold.setWeight(QFont::DemiBold);
        inserted_->setFont(0, bold);
        inserted_->setFlags(Qt::ItemIsEnabled);
    }
    qDeleteAll(inserted_->takeChildren());
    for (const InsertedEntry& entry : entries) {
        auto* item = new QTreeWidgetItem(inserted_, QStringList{entry.text, entry.help});
        item->setFont(0, edit_->font());
        const QString tip =
            entry.text.isEmpty() ? entry.help : entry.text + QStringLiteral(": ") + entry.help;
        item->setToolTip(0, tip);
        item->setToolTip(1, tip);
        if (!entry.text.isEmpty()) {
            item->setData(0, insert_role, entry.text);
            item->setData(0, whole_role, true);
        } else {
            item->setFlags(Qt::ItemIsEnabled);
        }
    }
    inserted_->setExpanded(true);
}

bool ExpressionEditor::reference_shown() const {
    return reference_ != nullptr && !reference_->isHidden();
}

void ExpressionEditor::show_reference(bool shown) {
    if (reference_ == nullptr || reference_shown() == shown) {
        return;
    }
    {
        const QSignalBlocker blocker(reference_button_);
        reference_button_->setChecked(shown);
    }
    reference_->setVisible(shown);
    emit layout_changed();
}

bool ExpressionEditor::eventFilter(QObject* watched, QEvent* event) {
    if (reference_ != nullptr && watched == reference_->viewport() &&
        event->type() == QEvent::Resize) {
        // The usages take at most two fifths of the width; the rest is the help's, wrapped onto
        // as many lines as it needs at that width.
        const int most = std::max(reference_->viewport()->width() * 2 / 5, 1);
        const int width = std::min(usage_width_, most);
        if (width != reference_->columnWidth(0) ||
            reference_->viewport()->width() !=
                static_cast<QResizeEvent*>(event)->oldSize().width()) {
            reference_->setColumnWidth(0, width);
            reference_->doItemsLayout();
        }
    }
    if (watched == edit_ && event->type() == QEvent::FocusOut && delay_.isActive()) {
        flush();
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
