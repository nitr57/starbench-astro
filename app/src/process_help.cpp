// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_help.h"

#include "file_io.h"
#include "parameter_form.h"
#include "style.h"

#include <QKeyEvent>
#include <QPalette>
#include <QStringList>
#include <QTextDocument>

#include <cstddef>
#include <variant>

namespace starbench::app {

namespace {

/// The width of the narrowest line of the help view worth reading, in average characters.
constexpr int readable_characters = 30;

/// The tool, its program and its author: "Star Stretch of Seti Astro Suite Pro, Franklin Marek".
QString credit_source(const Credit& credit) {
    if (credit.program.empty()) {
        return ProcessHelpView::tr("%1, %2").arg(to_qstring(credit.work),
                                                 to_qstring(credit.author));
    }
    return ProcessHelpView::tr("%1 of %2, %3")
        .arg(to_qstring(credit.work), to_qstring(credit.program), to_qstring(credit.author));
}

/// The credit with its licence and address, as a sentence.
QString credit_sentence(const Credit& credit) {
    const QString source = to_qstring(credit_source_text(credit));
    return source.isEmpty() ? credit_line_text(credit) + QLatin1Char('.')
                            : ProcessHelpView::tr("%1 (%2).").arg(credit_line_text(credit), source);
}

} // namespace

QString credit_line_text(const Credit& credit) {
    const QString source = credit_source(credit);
    const QString part = to_qstring(credit.part);
    const bool whole = part.isEmpty();
    switch (credit.kind) {
    case CreditKind::idea:
        return whole ? ProcessHelpView::tr("Idea: %1").arg(source)
                     : ProcessHelpView::tr("Idea of the %1: %2").arg(part, source);
    case CreditKind::defaults:
        return whole ? ProcessHelpView::tr("Defaults: %1").arg(source)
                     : ProcessHelpView::tr("Defaults of the %1: %2").arg(part, source);
    case CreditKind::code:
        return whole ? ProcessHelpView::tr("Code: %1").arg(source)
                     : ProcessHelpView::tr("Code of the %1: %2").arg(part, source);
    case CreditKind::data:
        return whole ? ProcessHelpView::tr("Data: %1").arg(source)
                     : ProcessHelpView::tr("Data of the %1: %2").arg(part, source);
    case CreditKind::method:
        break;
    }
    return whole ? ProcessHelpView::tr("Method: %1").arg(source)
                 : ProcessHelpView::tr("Method of the %1: %2").arg(part, source);
}

std::vector<Credit> line_credits(const std::vector<Credit>& credits) {
    std::vector<Credit> shown;
    for (const Credit& credit : credits) {
        if (credit.kind == CreditKind::method || credit.kind == CreditKind::code ||
            credit.kind == CreditKind::data) {
            shown.push_back(credit);
        }
    }
    return shown;
}

QString credit_lines_text(const std::vector<Credit>& credits) {
    QStringList lines;
    for (const Credit& credit : credits) {
        lines << credit_line_text(credit);
    }
    return lines.join(QLatin1Char('\n'));
}

QString credit_help_text(const std::vector<Credit>& credits) {
    QStringList sentences;
    bool code = false;
    for (const Credit& credit : credits) {
        sentences << credit_sentence(credit);
        code = code || credit.kind == CreditKind::code;
    }
    if (code) {
        sentences << ProcessHelpView::tr("The ported code keeps its notice and licence, on the "
                                         "Licences tab of About Starbench.");
    }
    return sentences.join(QLatin1Char(' '));
}

SteadyText* make_credit_line(const std::vector<Credit>& all, QWidget* parent) {
    const std::vector<Credit> credits = line_credits(all);
    if (credits.empty()) {
        return nullptr;
    }
    auto* line = new SteadyText(parent);
    line->setObjectName(QStringLiteral("credits"));
    line->setTextFormat(Qt::PlainText);
    // Quiet: secondary text on the window's own background, no frame.
    line->setFrameShape(QFrame::NoFrame);
    QPalette colours = line->palette();
    colours.setColor(QPalette::WindowText, secondary_text_colour());
    line->setPalette(colours);
    const QString text = credit_lines_text(credits);
    // Each credit keeps up to two lines; what needs more is cut and whole in the tooltip.
    const int lines = static_cast<int>(credits.size());
    line->set_least_lines(lines);
    line->set_most_lines(2 * lines);
    line->set_possible_texts({text});
    line->setText(text);
    // Selectable, also from the keyboard once Tab reaches it, so that a screen reader reads it.
    line->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    line->setFocusPolicy(Qt::StrongFocus);
    line->setAccessibleName(ProcessHelpView::tr("Credits"));
    line->setAccessibleDescription(credit_help_text(credits));
    return line;
}

QString process_help_text(const ProcessDeclaration& declaration, const QString& method_help,
                          const QStringList& left_out) {
    QStringList paragraphs;
    if (!declaration.summary.empty()) {
        paragraphs << to_qstring(declaration.summary);
    }
    if (!declaration.description.empty() && declaration.description != declaration.summary) {
        paragraphs << to_qstring(declaration.description);
    }
    if (!declaration.credits.empty()) {
        QStringList lines;
        for (const Credit& credit : declaration.credits) {
            lines << credit_sentence(credit);
        }
        paragraphs << lines.join(QLatin1Char('\n'));
    }
    if (declaration.parameters.empty()) {
        return paragraphs.join(QStringLiteral("\n\n"));
    }
    // In the order and the sections of the window (ParameterForm): each run of one group under
    // its title, the advanced settings without a group at the end under "Fine tuning".
    paragraphs << ProcessHelpView::tr("Settings");
    if (!method_help.isEmpty()) {
        paragraphs << method_help;
    }
    std::vector<const ParameterDeclaration*> order;
    std::vector<const ParameterDeclaration*> fine_tuning;
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        if (left_out.contains(to_qstring(parameter.identifier))) {
            continue;
        }
        (parameter.group.empty() && parameter.advanced ? fine_tuning : order).push_back(&parameter);
    }
    const std::size_t first_fine = order.size();
    order.insert(order.end(), fine_tuning.begin(), fine_tuning.end());
    QString heading;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const ParameterDeclaration& parameter = *order[i];
        const QString section =
            i >= first_fine ? ParameterForm::tr("Fine tuning") : to_qstring(parameter.group);
        if (section != heading) {
            heading = section;
            if (!heading.isEmpty()) {
                paragraphs << heading;
            }
        }
        QStringList lines{ParameterForm::help_text(parameter)};
        if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
            for (const ChoiceOption& option : choice_options(*choice)) {
                if (!option_offered(option)) {
                    continue;
                }
                lines << (option.help.empty()
                              ? QStringLiteral("    ") + to_qstring(option.label)
                              : ProcessHelpView::tr("    %1: %2")
                                    .arg(to_qstring(option.label), to_qstring(option.help)));
            }
        }
        paragraphs << lines.join(QLatin1Char('\n'));
    }
    return paragraphs.join(QStringLiteral("\n\n"));
}

ProcessHelpView::ProcessHelpView(const ProcessDeclaration& declaration, QWidget* parent)
    : QPlainTextEdit(parent) {
    setObjectName(QStringLiteral("help_view"));
    setReadOnly(true);
    // Selected and copied with the mouse or the keyboard; links are none, as it is plain text.
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setTabChangesFocus(true);
    setAccessibleName(tr("Help of %1").arg(to_qstring(declaration.label)));
    setPlainText(process_help_text(declaration));
    // As high as help_view_lines asks where there is room, never higher: room left over goes to
    // the settings.
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
}

QSize ProcessHelpView::sizeHint() const {
    const QFontMetrics metrics = fontMetrics();
    const int frame = 2 * frameWidth();
    const int margins = static_cast<int>(2.0 * document()->documentMargin());
    return {metrics.averageCharWidth() * readable_characters + frame + margins,
            metrics.lineSpacing() * help_view_lines + frame + margins};
}

QSize ProcessHelpView::minimumSizeHint() const {
    // Lower where the room is small: the window keeps its command row in sight.
    const QSize full = sizeHint();
    const QFontMetrics metrics = fontMetrics();
    return {full.width(),
            full.height() - metrics.lineSpacing() * (help_view_lines - least_help_view_lines)};
}

bool ProcessHelpView::event(QEvent* event) {
    // Escape belongs to the view while it has the focus, before any shortcut of the program.
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
            event->accept();
            return true;
        }
    }
    return QPlainTextEdit::event(event);
}

void ProcessHelpView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        emit close_requested();
        event->accept();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

} // namespace starbench::app
