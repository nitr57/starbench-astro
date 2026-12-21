// SPDX-License-Identifier: GPL-3.0-or-later

#include "external_tools_panel.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "licence_dialog.h"
#include "steady_text.h"

#include <starbench/blind_solver.h>
#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>

#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

QLabel* explanation(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/// A state of a tool that changes as the panel is used (found, tested, accepted): it keeps the
/// room of its longest text, at least the lines given, so that the rows below it do not move
/// (steady_text.h).
SteadyText* state_line(int lines, const QStringList& texts, QWidget* parent) {
    auto* label = new SteadyText(parent);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->set_least_lines(lines);
    label->set_possible_texts(texts);
    return label;
}

/// What the line of a tool's licence can say, at its longest.
QStringList licence_texts(const ExternalToolDescription& tool) {
    ExternalToolLicence licence;
    licence.identifier = tool.identifier;
    LicenceAcceptance acceptance;
    acceptance.date = "2026-12-31";
    QStringList texts;
    for (const LicenceState state : {LicenceState::no_program, LicenceState::not_accepted,
                                     LicenceState::accepted, LicenceState::terms_changed}) {
        licence.state = state;
        licence.acceptance = acceptance;
        texts << licence_state_text(licence);
    }
    texts << ExternalToolsPanel::tr("Licence agreement: declined. %1 does not run until you "
                                    "accept it; Review Agreement shows it again.")
                 .arg(to_qstring(tool.name));
    return texts;
}

QString from_path(const std::filesystem::path& path) {
    return QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()));
}

QString source_text(const ExternalToolStatus& status, const ExternalToolDescription& tool) {
    switch (status.source) {
    case ExternalToolSource::setting:
        return ExternalToolsPanel::tr("set here");
    case ExternalToolSource::environment:
        return ExternalToolsPanel::tr("from the environment variable %1")
            .arg(to_qstring(tool.environment_variable));
    case ExternalToolSource::search_path:
        return ExternalToolsPanel::tr("found on PATH");
    case ExternalToolSource::usual_location:
        return ExternalToolsPanel::tr("found where its installer puts it");
    case ExternalToolSource::none:
        break;
    }
    return {};
}

/// The longest time limit the field takes, in minutes: a week.
constexpr int longest_limit_minutes = 7 * 24 * 60;

} // namespace

ExternalToolsPanel::ExternalToolsPanel(QSettings& store, QThreadPool& pool, QWidget* parent)
    : QWidget(parent), store_(store), pool_(pool) {
    setObjectName(QStringLiteral("external_tools_settings"));
    const ExternalToolChoice stored = stored_external_tools(store_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::section_spacing);

    // The tab of the settings dialog scrolls where the tools need more height than the screen
    // gives; a list that scrolled by itself inside it would be a second, smaller window onto
    // the same rows.
    auto* list = new QWidget(this);
    auto* list_layout = new QVBoxLayout(list);
    list_layout->setContentsMargins(0, 0, 0, 0);
    list_layout->setSpacing(form_layout::section_spacing);
    list_layout->addWidget(explanation(
        tr("Some processes run a program of another author that is not part of Starbench. "
           "Starbench never downloads or installs these programs or their models: install the "
           "ones you want yourself. A field left empty lets Starbench look for the program."),
        list));

    // The labels of all tools and of the time limit in one column of one width.
    std::vector<QLabel*> labels;
    const auto tools = external_tools();
    rows_.reserve(tools.size());
    for (std::size_t index = 0; index < tools.size(); ++index) {
        const ExternalToolDescription& tool = tools[index];
        const QString identifier = to_qstring(tool.identifier);
        const int number = static_cast<int>(index);

        auto* box = new QGroupBox(to_qstring(tool.name), list);
        box->setObjectName(QStringLiteral("external_tool_") + identifier);

        Row row;
        row.identifier = identifier;
        row.cancel = std::make_shared<std::atomic<bool>>(false);

        // Room for a few lines: a path, a version and what the test said.
        row.status = state_line(3, {}, box);
        row.status->setObjectName(QStringLiteral("external_tool_status_") + identifier);

        row.path = new QLineEdit(stored.programs.value(identifier), box);
        row.path->setObjectName(QStringLiteral("external_tool_path_") + identifier);
        row.path->setPlaceholderText(tr("Found by Starbench"));
        row.path->setClearButtonEnabled(true);
        row.path->setCursorPosition(0);
        auto* choose_button = new QPushButton(tr("Choose…"), box);
        choose_button->setObjectName(QStringLiteral("external_tool_choose_") + identifier);
        connect(choose_button, &QPushButton::clicked, this, [this, number] { choose(number); });
        row.test = new QPushButton(tr("Test"), box);
        row.test->setObjectName(QStringLiteral("external_tool_test_") + identifier);
        row.test->setToolTip(tr("Runs the program with its version option and shows what it "
                                "reports."));
        connect(row.test, &QPushButton::clicked, this, [this, number] { test(number); });
        auto* path_row = new QHBoxLayout;
        form_layout::set_row(*path_row);
        path_row->addWidget(row.path, 1);
        path_row->addWidget(choose_button);
        path_row->addWidget(row.test);

        auto* origin = new QLabel(
            tr("%1 It comes from <a href=\"%2\">%2</a>. The environment variable %3 can also "
               "hold its path.")
                .arg(to_qstring(tool.origin).toHtmlEscaped(),
                     to_qstring(tool.website).toHtmlEscaped(),
                     to_qstring(tool.environment_variable)),
            box);
        origin->setObjectName(QStringLiteral("external_tool_origin_") + identifier);
        origin->setWordWrap(true);
        origin->setTextFormat(Qt::RichText);
        origin->setOpenExternalLinks(true);
        origin->setTextInteractionFlags(Qt::TextBrowserInteraction);

        auto* box_layout = new QFormLayout(box);
        const QMargins margins = box_layout->contentsMargins();
        form_layout::set_form(*box_layout);
        box_layout->setContentsMargins(margins);
        auto* program_label = new QLabel(tr("Program:"), box);
        program_label->setBuddy(row.path);
        labels.push_back(program_label);
        box_layout->addRow(row.status);
        box_layout->addRow(program_label, path_row);
        if (tool.needs_licence_acceptance) {
            row.licence = state_line(2, licence_texts(tool), box);
            row.licence->setObjectName(QStringLiteral("external_tool_licence_") + identifier);
            row.review = new QPushButton(tr("Review Agreement…"), box);
            row.review->setObjectName(QStringLiteral("external_tool_review_") + identifier);
            row.review->setToolTip(tr("Shows the licence agreement that came with %1: for you to "
                                      "accept, or to read again once accepted.")
                                       .arg(to_qstring(tool.name)));
            connect(row.review, &QPushButton::clicked, this, [this, number] { review(number); });
            row.withdraw = new QPushButton(tr("Withdraw Acceptance"), box);
            row.withdraw->setObjectName(QStringLiteral("external_tool_withdraw_") + identifier);
            row.withdraw->setToolTip(tr("%1 does not run again until you accept its agreement "
                                        "anew.")
                                         .arg(to_qstring(tool.name)));
            connect(row.withdraw, &QPushButton::clicked, this,
                    [this, number] { withdraw(number); });
            auto* licence_row = new QHBoxLayout;
            form_layout::set_row(*licence_row);
            licence_row->addWidget(row.licence, 1);
            licence_row->addWidget(row.review, 0, Qt::AlignTop);
            licence_row->addWidget(row.withdraw, 0, Qt::AlignTop);
            box_layout->addRow(licence_row);
        }
        if (tool.identifier == "skyshot") {
            skyshot_index_ = new QLineEdit(stored.skyshot_index, box);
            skyshot_index_->setObjectName(QStringLiteral("external_tool_index_skyshot"));
            skyshot_index_->setPlaceholderText(
                tr("From the environment variable STARBENCH_SKYSHOT_INDEX"));
            skyshot_index_->setClearButtonEnabled(true);
            skyshot_index_->setCursorPosition(0);
            skyshot_index_->setToolTip(tr("The folder of Skyshot's index, which you download from "
                                          "skyshot.app: the full index, or DEEP for narrow "
                                          "fields."));
            auto* choose_index = new QPushButton(tr("Choose…"), box);
            choose_index->setObjectName(QStringLiteral("external_tool_choose_index_skyshot"));
            connect(choose_index, &QPushButton::clicked, this, [this] { choose_skyshot_index(); });
            auto* index_row = new QHBoxLayout;
            form_layout::set_row(*index_row);
            index_row->addWidget(skyshot_index_, 1);
            index_row->addWidget(choose_index);
            auto* index_label = new QLabel(tr("Index:"), box);
            index_label->setBuddy(skyshot_index_);
            labels.push_back(index_label);
            box_layout->addRow(index_label, index_row);
        }
        box_layout->addRow(origin);
        list_layout->addWidget(box);

        show_status(row, external_tool_status(tool.identifier));
        show_licence(row);
        rows_.push_back(std::move(row));
    }

    list_layout->addStretch(1);
    layout->addWidget(list);

    time_limit_ = new QSpinBox(this);
    time_limit_->setObjectName(QStringLiteral("external_time_limit"));
    time_limit_->setRange(0, longest_limit_minutes);
    time_limit_->setSpecialValueText(tr("No limit"));
    time_limit_->setSuffix(tr(" min"));
    time_limit_->setValue(static_cast<int>(
        std::lround(std::min(stored.time_limit / 60.0, double{longest_limit_minutes}))));
    time_limit_->setToolTip(tr("A program that runs longer is stopped, and the image stays as "
                               "it was."));
    auto* limit_label = new QLabel(tr("Time limit:"), this);
    limit_label->setBuddy(time_limit_);
    labels.push_back(limit_label);
    auto* limit_row = new QHBoxLayout;
    form_layout::set_row(*limit_row);
    limit_row->addWidget(limit_label);
    limit_row->addWidget(time_limit_);
    limit_row->addWidget(
        new QLabel(tr("Longer runs are stopped; the image stays as it was."), this), 1);
    // Level with the labels inside the boxes of the tools once they are laid out (showEvent).
    limit_layout_ = limit_row;
    first_program_label_ = labels.size() > 1 ? labels.front() : nullptr;
    layout->addLayout(limit_row);
    form_layout::set_one_width(labels);
}

void ExternalToolsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // An agreement may have been accepted elsewhere in the meantime (a process window, the
    // command line).
    for (Row& row : rows_) {
        show_licence(row);
    }
    if (first_program_label_ != nullptr && limit_layout_ != nullptr) {
        // The boxes of the tools indent their contents by their frame and margins.
        if (QLayout* box = first_program_label_->parentWidget()->layout(); box != nullptr) {
            box->activate();
        }
        const int left = first_program_label_->mapTo(this, QPoint(0, 0)).x();
        const QMargins margins = limit_layout_->contentsMargins();
        limit_layout_->setContentsMargins(std::max(0, left), margins.top(), margins.right(),
                                          margins.bottom());
    }
}

ExternalToolsPanel::~ExternalToolsPanel() {
    // A running test ends at once; its outcome reaches no one.
    for (const Row& row : rows_) {
        row.cancel->store(true);
    }
}

ExternalToolChoice ExternalToolsPanel::choice() const {
    ExternalToolChoice choice;
    for (const Row& row : rows_) {
        const QString program = QDir::fromNativeSeparators(row.path->text().trimmed());
        if (!program.isEmpty()) {
            choice.programs.insert(row.identifier, program);
        }
    }
    if (skyshot_index_ != nullptr) {
        choice.skyshot_index = QDir::fromNativeSeparators(skyshot_index_->text().trimmed());
    }
    choice.time_limit = 60.0 * time_limit_->value();
    return choice;
}

void ExternalToolsPanel::choose_skyshot_index() {
    if (skyshot_index_ == nullptr) {
        return;
    }
    const QString folder = file_dialogs::choose_folder(
        this, tr("Index of Skyshot"), QDir::fromNativeSeparators(skyshot_index_->text().trimmed()));
    if (!folder.isEmpty()) {
        skyshot_index_->setText(QDir::toNativeSeparators(folder));
        skyshot_index_->setCursorPosition(0);
    }
}

void ExternalToolsPanel::store() {
    const ExternalToolChoice before = stored_external_tools(store_);
    const ExternalToolChoice shown = choice();
    store_external_tools(store_, shown);
    apply_external_tools(shown);
    // A program set here for a tool whose agreement waits for acceptance: it is shown now.
    for (Row& row : rows_) {
        const QString program = shown.programs.value(row.identifier);
        if (row.licence != nullptr && !program.isEmpty() &&
            program != before.programs.value(row.identifier)) {
            ask(row);
        }
    }
}

void ExternalToolsPanel::restore() { apply_external_tools(stored_external_tools(store_)); }

void ExternalToolsPanel::choose(int tool) {
    Row& row = rows_.at(static_cast<std::size_t>(tool));
    const QString current = row.path->text().trimmed();
    const QString file = file_dialogs::open_program(
        this,
        tr("Program of %1").arg(to_qstring(external_tools()[static_cast<std::size_t>(tool)].name)),
        current.isEmpty() ? QString() : QFileInfo(current).absolutePath());
    if (!file.isEmpty()) {
        row.path->setText(QDir::toNativeSeparators(file));
        row.path->setCursorPosition(0);
        if (row.licence != nullptr) {
            // The agreement of the program chosen, which the engine finds beside it.
            set_external_tool_path(row.identifier.toStdString(), to_path(file));
            show_status(row, external_tool_status(row.identifier.toStdString()));
            ask(row);
        }
    }
}

void ExternalToolsPanel::review(int tool) {
    Row& row = rows_.at(static_cast<std::size_t>(tool));
    const std::string identifier = row.identifier.toStdString();
    set_external_tool_path(identifier,
                           to_path(QDir::fromNativeSeparators(row.path->text().trimmed())));
    row.declined = review_licence(this, identifier) == LicenceAnswer::declined;
    show_licence(row);
}

void ExternalToolsPanel::withdraw(int tool) {
    Row& row = rows_.at(static_cast<std::size_t>(tool));
    try {
        withdraw_external_tool_licence(row.identifier.toStdString());
    } catch (const LicenceStoreError& error) {
        row.licence->setText(
            tr("The acceptance could not be withdrawn: %1").arg(to_qstring(error.what())));
        return;
    }
    row.declined = false;
    show_licence(row);
}

bool ExternalToolsPanel::ask(Row& row) {
    row.declined = ask_for_licence(this, row.identifier.toStdString()) == LicenceAnswer::declined;
    show_licence(row);
    return !row.declined;
}

void ExternalToolsPanel::show_licence(Row& row) {
    if (row.licence == nullptr) {
        return;
    }
    const ExternalToolLicence licence = external_tool_licence(row.identifier.toStdString());
    const bool waiting =
        licence.state == LicenceState::not_accepted || licence.state == LicenceState::terms_changed;
    row.licence->setText(row.declined && waiting
                             ? licence_texts(*find_external_tool(licence.identifier)).back()
                             : licence_state_text(licence));
    row.review->setEnabled(licence.state != LicenceState::no_program);
    row.withdraw->setEnabled(licence.acceptance.has_value());
}

void ExternalToolsPanel::test(int tool) {
    Row& row = rows_.at(static_cast<std::size_t>(tool));
    const std::string identifier = row.identifier.toStdString();
    set_external_tool_path(identifier,
                           to_path(QDir::fromNativeSeparators(row.path->text().trimmed())));
    // Asking for the version runs the program, which waits for the acceptance too.
    if (row.licence != nullptr && !ask(row)) {
        row.status->setText(tr("Not tested: %1 runs only after you have accepted its licence "
                               "agreement.")
                                .arg(to_qstring(find_external_tool(identifier)->name)));
        emit tested(tool);
        return;
    }
    row.test->setEnabled(false);
    row.status->setText(tr("Testing…"));
    // A new flag for this test; the destructor sets the flag of the one that runs.
    row.cancel = std::make_shared<std::atomic<bool>>(false);
    run_in_background<ExternalToolStatus>(
        pool_, this,
        [identifier, cancel = row.cancel](const std::function<void(double)>&) {
            return probe_external_tool(identifier, cancel.get());
        },
        [this, tool](Outcome<ExternalToolStatus> outcome) {
            Row& tested_row = rows_.at(static_cast<std::size_t>(tool));
            tested_row.test->setEnabled(true);
            if (const auto* status = std::get_if<ExternalToolStatus>(&outcome)) {
                show_status(tested_row, *status);
                show_licence(tested_row);
            } else {
                tested_row.status->setText(
                    tr("The test failed: %1").arg(std::get<Failure>(outcome).message));
            }
            emit tested(tool);
        });
}

void ExternalToolsPanel::show_status(Row& row, const ExternalToolStatus& status) {
    const ExternalToolDescription& tool = *find_external_tool(status.identifier);
    if (!status.found) {
        // The line below says where the tool comes from; the engine's longer text also names the
        // command line and Python.
        row.status->setText(
            status.program.empty()
                ? tr("Not found on this computer.")
                : tr("Not found: %1 is not an executable file.").arg(from_path(status.program)));
        return;
    }
    QString text = tr("Found: %1 (%2).").arg(from_path(status.program), source_text(status, tool));
    if (status.version) {
        text += QLatin1Char(' ') + tr("Version %1.").arg(to_qstring(*status.version));
    } else if (status.probe_problem.empty()) {
        text += QLatin1Char(' ') + tr("Press Test to ask the program for its version.");
    }
    if (!status.probe_problem.empty()) {
        text += QLatin1Char(' ') + tr("The test failed: %1").arg(to_qstring(status.probe_problem));
    }
    for (const std::string& note : status.notes) {
        text += QLatin1Char(' ') + to_qstring(note);
    }
    row.status->setText(text);
}

} // namespace starbench::app
