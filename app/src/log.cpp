// SPDX-License-Identifier: GPL-3.0-or-later

#include "log.h"

#include "source_texts.h"

#include <QRegularExpression>

#include <utility>

namespace starbench::app {

QString mask_log_credentials(QString text) {
    // Keep the field name for diagnosis. A quoted value may be cut short by Qt's message limit.
    constexpr auto insensitive = QRegularExpression::CaseInsensitiveOption;
    static const QRegularExpression header(
        QStringLiteral(R"((\b(?:Bearer|Authorization:\h*Basic)\h+)[a-z0-9._~+/\-=]+)"),
        insensitive);
    static const QRegularExpression field(
        QStringLiteral(R"((\b(?:api[_-]?key|access[_-]?token|token|password|client_secret))"
                       R"(["']?\h*[:=]\h*)(?:"(?:[^"\\\r\n]|\\.)*"?|'(?:[^'\\\r\n]|\\.)*'?)"
                       R"(|[^\s&;,"'<>]+))"),
        insensitive);
    static const QRegularExpression user_info(QStringLiteral(R"((https?://)[^/\s?#@]+@)"),
                                              insensitive);
    text.replace(user_info, QStringLiteral("\\1<redacted>@"));
    text.replace(header, QStringLiteral("\\1<redacted>"));
    text.replace(field, QStringLiteral("\\1<redacted>"));
    return text;
}

void Log::add(LogLevel level, const QString& text) {
    add_entry(LogEntry{QDateTime::currentDateTime(), level, text, false});
}

void Log::add_detail(LogLevel level, const QString& text) {
    add_entry(LogEntry{QDateTime::currentDateTime(), level, text, true});
}

void Log::add_entry(LogEntry entry) {
    entry.text = mask_log_credentials(std::move(entry.text));
    bool trimmed_now = false;
    if (entries_.size() >= capacity) {
        // A tenth at once, so that a full log does not shift for every new entry.
        const std::size_t count = capacity / 10;
        entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(count));
        dropped_ += count;
        trimmed_now = true;
    }
    entries_.push_back(std::move(entry));
    // The console shows the entry in the user's language, also while an MCP call writes it.
    const TranslatedTexts translated;
    emit added(entries_.back());
    if (trimmed_now) {
        emit trimmed();
    }
}

void Log::clear() {
    entries_.clear();
    dropped_ = 0;
    emit trimmed();
}

} // namespace starbench::app
