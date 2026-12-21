// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the subprocess layer that are the same on every platform: splitting output into
// lines, keeping the last lines, and quoting arguments for a Windows command line. The platform
// parts are in subprocess_posix.cpp and subprocess_windows.cpp.

#include "external/subprocess.h"

#include <algorithm>

namespace starbench::detail {

void LineSplitter::add(std::string_view bytes, const std::function<void(std::string_view)>& line) {
    for (const char c : bytes) {
        if (after_carriage_return_) {
            after_carriage_return_ = false;
            if (c == '\n') {
                // The second half of a carriage return and line feed; the line ended already.
                continue;
            }
        }
        if (c == '\n' || c == '\r') {
            line(pending_);
            pending_.clear();
            after_carriage_return_ = c == '\r';
            continue;
        }
        pending_.push_back(c);
        if (pending_.size() >= limit_) {
            line(pending_);
            pending_.clear();
        }
    }
}

void LineSplitter::finish(const std::function<void(std::string_view)>& line) {
    if (!pending_.empty()) {
        line(pending_);
        pending_.clear();
    }
}

void LineTail::add(std::string_view line) {
    lines_.emplace_back(line);
    bytes_ += line.size() + 1;
    while (bytes_ > limit_ && !lines_.empty()) {
        bytes_ -= lines_.front().size() + 1;
        lines_.pop_front();
        ++dropped_;
    }
}

std::vector<std::string> LineTail::lines() const { return {lines_.begin(), lines_.end()}; }

std::wstring quote_windows_argument(std::wstring_view argument) {
    // The rules of the Microsoft C runtime and CommandLineToArgvW: inside quotes, backslashes are
    // literal unless they come before a quote; 2n backslashes before a quote give n backslashes
    // and end the quoted part, 2n + 1 backslashes give n backslashes and a literal quote.
    const bool plain = !argument.empty() && argument.find_first_of(L" \t\n\v\"") == argument.npos;
    if (plain) {
        return std::wstring(argument);
    }
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
        } else {
            quoted.append(backslashes, L'\\');
        }
        backslashes = 0;
        quoted.push_back(c);
    }
    // Backslashes at the end come before the closing quote.
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

} // namespace starbench::detail
