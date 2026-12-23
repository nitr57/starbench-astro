// SPDX-License-Identifier: GPL-3.0-or-later

#include "program_log_window.h"

#include "file_dialogs.h"
#include "spacing.h"
#include "style.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDate>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>

#include <utility>

namespace starbench::app {

namespace {

/// A line of fixed height whose text is cut in its middle where it does not fit, whole in its
/// tooltip.
class MessageLine final : public QLabel {
  public:
    explicit MessageLine(QWidget* parent) : QLabel(parent) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(fontMetrics().height());
    }

    void say(const QString& text) {
        whole_ = text;
        setToolTip(text);
        fit();
    }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        fit();
    }

  private:
    void fit() {
        setText(fontMetrics().elidedText(whole_, Qt::ElideMiddle, contentsRect().width()));
    }

    QString whole_;
};

} // namespace

ProgramLogWindow::ProgramLogWindow(Log& log, QString log_folder, QWidget* parent)
    : QWidget(parent), log_(log), folder_(std::move(log_folder)),
      privacy_(LogPrivacy::of_session()) {
    setObjectName(QStringLiteral("program_log_window"));
    setWindowTitle(tr("Program Log"));

    auto* shown_label = new QLabel(tr("Show:"), this);
    shown_ = new QComboBox(this);
    shown_->setObjectName(QStringLiteral("program_log_shown"));
    shown_->addItem(tr("Everything"));
    shown_->addItem(tr("Warnings and Errors"));
    shown_->addItem(tr("Errors"));
    shown_->setToolTip(tr("Chooses the severities of the lines shown."));
    shown_label->setBuddy(shown_);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("program_log_search"));
    search_->setPlaceholderText(tr("Search"));
    search_->setClearButtonEnabled(true);
    search_->setToolTip(tr("Shows only the lines that contain this text, whatever the case."));
    auto* filter_row = new QHBoxLayout;
    filter_row->addWidget(shown_label);
    filter_row->addWidget(shown_);
    filter_row->addSpacing(spacing::sections - spacing::related);
    filter_row->addWidget(search_, 1);

    text_ = new QPlainTextEdit(this);
    text_->setObjectName(QStringLiteral("program_log_text"));
    text_->setReadOnly(true);
    text_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    text_->setFont(fixed_width_font(font()));
    // The text decides nothing about the window's size.
    text_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    text_->setMinimumSize(200, 80);

    auto* note = new QLabel(
        tr("Share only the lines needed to explain the problem. Check for names, paths, "
           "coordinates and access keys before posting. Automatic filtering can miss private "
           "details."),
        this);
    note->setObjectName(QStringLiteral("program_log_note"));
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QPalette quiet = note->palette();
    quiet.setColor(QPalette::WindowText, secondary_text_colour());
    note->setPalette(quiet);

    // What the buttons did, in one line of fixed height.
    message_ = new MessageLine(this);
    message_->setObjectName(QStringLiteral("program_log_message"));
    message_->setPalette(quiet);

    auto* buttons = new QHBoxLayout;
    if (!folder_.isEmpty()) {
        open_folder_ = new QPushButton(tr("Open Log Folder"), this);
        open_folder_->setObjectName(QStringLiteral("program_log_open_folder"));
        open_folder_->setToolTip(tr("Shows the folder of the log files in the File Browser: %1. "
                                    "The newest is starbench.log; the last %2 files are kept. A "
                                    "long run can fill more than one.")
                                     .arg(QDir::toNativeSeparators(folder_))
                                     .arg(ProgramLogFile::kept_files));
        set_button_look(*open_folder_, ButtonLook::quiet);
        connect(open_folder_, &QPushButton::clicked, this,
                [this] { emit show_folder_requested(folder_); });
        buttons->addWidget(open_folder_);
    }
    buttons->addWidget(message_, 1);
    auto* clear_button = new QPushButton(tr("Clear"), this);
    clear_button->setObjectName(QStringLiteral("program_log_clear"));
    clear_button->setToolTip(tr("Empties the log. The console keeps what it shows, and the log "
                                "file of this run keeps every line."));
    set_button_look(*clear_button, ButtonLook::quiet);
    auto* save_button = new QPushButton(tr("Save As..."), this);
    save_button->setObjectName(QStringLiteral("program_log_save"));
    save_button->setToolTip(tr("Writes the lines shown to a file of plain text."));
    auto* copy_button = new QPushButton(tr("Copy"), this);
    copy_button->setObjectName(QStringLiteral("program_log_copy"));
    copy_button->setToolTip(tr("Puts the lines shown on the clipboard as plain text."));
    buttons->addWidget(clear_button);
    buttons->addWidget(save_button);
    buttons->addWidget(copy_button);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(filter_row);
    layout->addWidget(text_, 1);
    layout->addWidget(note);
    // The buttons stand a section's step below the rest (spacing.h).
    layout->addSpacing(spacing::sections - spacing::related);
    layout->addLayout(buttons);

    connect(shown_, &QComboBox::currentIndexChanged, this, &ProgramLogWindow::refill);
    connect(search_, &QLineEdit::textChanged, this, &ProgramLogWindow::refill);
    connect(clear_button, &QPushButton::clicked, this, &ProgramLogWindow::clear);
    connect(save_button, &QPushButton::clicked, this, &ProgramLogWindow::choose_file);
    connect(copy_button, &QPushButton::clicked, this, &ProgramLogWindow::copy);
    connect(&log_, &Log::added, this, &ProgramLogWindow::append);
    connect(&log_, &Log::trimmed, this, &ProgramLogWindow::refill);
    refill();
}

QSize ProgramLogWindow::sizeHint() const { return {860, 540}; }

void ProgramLogWindow::set_shown(Shown shown) { shown_->setCurrentIndex(static_cast<int>(shown)); }

ProgramLogWindow::Shown ProgramLogWindow::shown() const {
    return static_cast<Shown>(shown_->currentIndex());
}

void ProgramLogWindow::set_search(const QString& text) { search_->setText(text); }

bool ProgramLogWindow::passes(const LogEntry& entry) const {
    switch (shown()) {
    case Shown::all:
        break;
    case Shown::warnings_and_errors:
        if (entry.level == LogLevel::info) {
            return false;
        }
        break;
    case Shown::errors:
        if (entry.level != LogLevel::error) {
            return false;
        }
        break;
    }
    const QString search = search_->text();
    return search.isEmpty() ||
           program_log_line(entry, privacy_).contains(search, Qt::CaseInsensitive);
}

QString ProgramLogWindow::shown_text() const {
    return program_log_text(log_, privacy_,
                            [this](const LogEntry& entry) { return passes(entry); });
}

void ProgramLogWindow::refill() {
    text_->clear();
    QTextCursor cursor(text_->document());
    cursor.beginEditBlock();
    bool first = true;
    if (log_.dropped() > 0) {
        QTextCharFormat format;
        format.setForeground(muted_text_colour());
        cursor.insertText(dropped_line(log_.dropped()), format);
        first = false;
    }
    cursor.endEditBlock();
    for (const LogEntry& entry : log_.entries()) {
        if (passes(entry)) {
            insert_line(entry, first);
            first = false;
        }
    }
    text_->verticalScrollBar()->setValue(text_->verticalScrollBar()->maximum());
}

void ProgramLogWindow::insert_line(const LogEntry& entry, bool first) {
    QTextCursor cursor(text_->document());
    cursor.movePosition(QTextCursor::End);
    if (!first) {
        cursor.insertBlock();
    }
    QTextCharFormat format;
    format.setForeground(entry.level == LogLevel::info ? text_colour() : problem_colour());
    cursor.insertText(program_log_line(entry, privacy_), format);
}

void ProgramLogWindow::append(const LogEntry& entry) {
    if (!passes(entry)) {
        return;
    }
    // Follows the new lines while the view is at its end.
    QScrollBar* bar = text_->verticalScrollBar();
    const bool at_end = bar->value() >= bar->maximum();
    insert_line(entry, text_->document()->isEmpty());
    if (at_end) {
        bar->setValue(bar->maximum());
    }
}

void ProgramLogWindow::copy() {
    const QString text = shown_text();
    QGuiApplication::clipboard()->setText(text);
    say(tr("Copied %n line(s) to the clipboard.", nullptr,
           static_cast<int>(text.count(QLatin1Char('\n')))));
}

bool ProgramLogWindow::save_to(const QString& path) {
    const QString text = shown_text();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit()) {
        say(tr("Not saved: %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    say(tr("Saved %n line(s) to %1.", nullptr, static_cast<int>(text.count(QLatin1Char('\n'))))
            .arg(QDir::toNativeSeparators(path)));
    return true;
}

void ProgramLogWindow::choose_file() {
    const QString suggested = QDir::home().filePath(
        QStringLiteral("starbench-log-%1.txt")
            .arg(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))));
    const QString path = file_dialogs::save_file(this, tr("Save Program Log"), suggested,
                                                 tr("Text files (*.txt);;All files (*)"));
    if (!path.isEmpty()) {
        save_to(path);
    }
}

void ProgramLogWindow::clear() {
    log_.clear();
    say(tr("The log was emptied."));
}

void ProgramLogWindow::say(const QString& text) { static_cast<MessageLine*>(message_)->say(text); }

void ProgramLogWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    // The colours of the lines are set when they are written; another theme writes them again.
    if (event->type() == QEvent::PaletteChange && text_ != nullptr) {
        refill();
    }
}

} // namespace starbench::app
