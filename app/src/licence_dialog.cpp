// SPDX-License-Identifier: GPL-3.0-or-later

#include "licence_dialog.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "spacing.h"

#include <starbench/external_tools.h>

#include <QDialogButtonBox>
#include <QDir>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include <exception>
#include <string>

namespace starbench::app {

namespace {

QString shown_path(const std::filesystem::path& path) {
    return QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()));
}

QLabel* text_label(const QString& text, QWidget* parent, const QString& name) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

QString link(const std::string& address) {
    const QString text = to_qstring(address).toHtmlEscaped();
    return QStringLiteral("<a href=\"%1\">%1</a>").arg(text);
}

bool needs_answer(LicenceState state) {
    return state == LicenceState::not_accepted || state == LicenceState::terms_changed;
}

/// Lines of the agreement that the view shows without scrolling, and characters of a line.
constexpr int visible_lines = 24;
constexpr int visible_columns = 82;

} // namespace

LicenceDialog::LicenceDialog(const ExternalToolLicence& licence, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("licence_dialog"));
    const ExternalToolDescription& tool = *find_external_tool(licence.identifier);
    const QString name = to_qstring(tool.name);
    const ExternalToolAgreement& agreement = licence.agreement;
    const bool review = licence.state == LicenceState::accepted;
    setWindowTitle(tr("Licence Agreement of %1").arg(name));

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(text_label(
        review ? tr("%1 is a separate program of its own author, not part of Starbench. You "
                    "accepted its licence agreement on %2.")
                     .arg(name, to_qstring(licence.acceptance->date))
               : tr("%1 is a separate program of its own author, not part of Starbench. Its "
                    "licence allows Starbench to run %1 for you only after you have read and "
                    "accepted the licence agreement that came with it.")
                     .arg(name),
        this, QStringLiteral("licence_intro")));
    if (licence.state == LicenceState::terms_changed) {
        layout->addWidget(text_label(
            tr("The agreement has changed since you accepted it on %1, or %2 is another copy "
               "now; %2 runs again once you have accepted it as it is now.")
                .arg(to_qstring(licence.acceptance->date), name),
            this, QStringLiteral("licence_changed")));
    }

    auto* site = new QLabel(tr("Official site of %1: %2").arg(name, link(tool.website)), this);
    site->setObjectName(QStringLiteral("licence_site"));
    site->setTextFormat(Qt::RichText);
    site->setOpenExternalLinks(true);
    site->setTextInteractionFlags(Qt::TextBrowserInteraction);

    if (!agreement.file.empty() && agreement.problem.empty()) {
        layout->addWidget(text_label(tr("The agreement, from %1:").arg(shown_path(agreement.file)),
                                     this, QStringLiteral("licence_file")));
        auto* text = new QPlainTextEdit(this);
        text->setObjectName(QStringLiteral("licence_text"));
        text->setReadOnly(true);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        text->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        // Shown as the file holds it; the agreement is not Starbench's to translate.
        text->setPlainText(QString::fromUtf8(agreement.text.data(),
                                             static_cast<qsizetype>(agreement.text.size())));
        const QFontMetrics metrics(text->font());
        text->setMinimumSize(metrics.horizontalAdvance(QLatin1Char('x')) * visible_columns,
                             metrics.lineSpacing() * visible_lines);
        layout->addWidget(text, 1);
        layout->addWidget(site);
    } else {
        layout->addWidget(
            text_label(tr("Select the original licence agreement of %1 as a plain-text file. "
                          "The program cannot run without it.")
                           .arg(name),
                       this, QStringLiteral("licence_not_found")));
        if (!agreement.suggestion.empty()) {
            layout->addWidget(text_label(tr("Check whether %1 belongs to %2 before choosing it.")
                                             .arg(shown_path(agreement.suggestion), name),
                                         this, QStringLiteral("licence_suggestion")));
        } else if (!agreement.file.empty()) {
            layout->addWidget(text_label(
                tr("The agreement cannot be shown: %1").arg(to_qstring(agreement.problem)), this,
                QStringLiteral("licence_problem")));
        }
        layout->addWidget(site);
    }

    auto* buttons = new QDialogButtonBox(this);
    if (review) {
        QPushButton* close = buttons->addButton(QDialogButtonBox::Close);
        close->setObjectName(QStringLiteral("licence_close"));
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    } else {
        auto* choose = buttons->addButton(tr("Choose Agreement..."), QDialogButtonBox::ActionRole);
        choose->setObjectName(QStringLiteral("licence_choose"));
        choose->setAutoDefault(false);
        connect(choose, &QPushButton::clicked, this, [this] { done(select_file); });
        if (!agreement.fingerprint.empty()) {
            layout->addWidget(text_label(
                tr("Accept records that you have read and accepted this agreement. Decline "
                   "leaves %1 unusable in Starbench.")
                    .arg(name),
                this, QStringLiteral("licence_choice")));
        }
        QPushButton* accept = buttons->addButton(tr("Accept"), QDialogButtonBox::AcceptRole);
        accept->setObjectName(QStringLiteral("licence_accept"));
        accept->setAutoDefault(false);
        accept->setEnabled(!agreement.fingerprint.empty());
        QPushButton* decline = buttons->addButton(tr("Decline"), QDialogButtonBox::RejectRole);
        decline->setObjectName(QStringLiteral("licence_decline"));
        // Enter and Escape both decline: only a press of Accept accepts.
        decline->setDefault(true);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }
    // The buttons stand a section's step below the rest (spacing.h).
    layout->addSpacing(spacing::sections - spacing::related);
    layout->addWidget(buttons);
}

namespace {

LicenceAnswer ask(QWidget* parent, ExternalToolLicence licence) {
    QString title;
    for (;;) {
        LicenceDialog dialog(licence, parent);
        title = dialog.windowTitle();
        const int result = dialog.exec();
        if (result == QDialog::Accepted) {
            break;
        }
        if (result != LicenceDialog::select_file) {
            return LicenceAnswer::declined;
        }
        const auto& agreement = licence.agreement;
        const auto& hint = agreement.suggestion.empty() ? agreement.file : agreement.suggestion;
        const auto& start = hint.empty() ? agreement.program : hint;
        const QString file = file_dialogs::open_file(
            parent, LicenceDialog::tr("Choose Licence Agreement"), shown_path(start.parent_path()),
            LicenceDialog::tr("Agreements (LICENSE LICENCE *.txt);;All files (*)"));
        if (file.isEmpty()) {
            return LicenceAnswer::declined;
        }
        licence.agreement = external_tool_agreement(licence.identifier, file.toStdU16String());
        if (!licence.agreement.problem.empty()) {
            QMessageBox::warning(parent, title, to_qstring(licence.agreement.problem));
            licence = external_tool_licence(licence.identifier);
        }
    }
    try {
        accept_external_tool_licence(licence.agreement);
    } catch (const std::exception& error) {
        QMessageBox box(QMessageBox::Warning, title,
                        LicenceDialog::tr("The acceptance could not be recorded: %1")
                            .arg(to_qstring(error.what())),
                        QMessageBox::Close, parent);
        box.setObjectName(QStringLiteral("licence_not_recorded"));
        box.exec();
        return LicenceAnswer::declined;
    }
    return LicenceAnswer::may_run;
}

} // namespace

LicenceAnswer ask_for_licence(QWidget* parent, std::string_view tool) {
    const ExternalToolLicence licence = external_tool_licence(tool);
    if (!needs_answer(licence.state)) {
        return LicenceAnswer::may_run;
    }
    return ask(parent, licence);
}

LicenceAnswer review_licence(QWidget* parent, std::string_view tool) {
    const ExternalToolLicence licence = external_tool_licence(tool);
    if (licence.state == LicenceState::accepted) {
        LicenceDialog dialog(licence, parent);
        dialog.exec();
        return LicenceAnswer::may_run;
    }
    if (!needs_answer(licence.state)) {
        return LicenceAnswer::may_run;
    }
    return ask(parent, licence);
}

bool licence_pending(std::string_view tool) {
    const ExternalToolDescription* description = find_external_tool(tool);
    return description != nullptr && description->needs_licence_acceptance &&
           needs_answer(external_tool_licence(tool).state);
}

QString licence_state_text(const ExternalToolLicence& licence) {
    const ExternalToolDescription& tool = *find_external_tool(licence.identifier);
    const QString name = to_qstring(tool.name);
    switch (licence.state) {
    case LicenceState::not_needed:
        return {};
    case LicenceState::no_program:
        return LicenceDialog::tr("Licence agreement: %1 runs only after you have accepted the "
                                 "agreement that comes with it, which Starbench shows once the "
                                 "program is found.")
            .arg(name);
    case LicenceState::accepted:
        return LicenceDialog::tr("Licence agreement: accepted on %1, terms as of %2.")
            .arg(to_qstring(licence.acceptance->date), shown_path(licence.agreement.file));
    case LicenceState::not_accepted:
        return LicenceDialog::tr("Licence agreement: not accepted. %1 does not run until you "
                                 "accept it; Review Agreement shows it.")
            .arg(name);
    case LicenceState::terms_changed:
        return LicenceDialog::tr("Licence agreement: changed since you accepted it on %1, or the "
                                 "program is another copy. %2 does not run until you accept it "
                                 "again; Review Agreement shows it.")
            .arg(to_qstring(licence.acceptance->date), name);
    }
    return {};
}

} // namespace starbench::app
