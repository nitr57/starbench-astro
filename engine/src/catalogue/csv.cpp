// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue/csv.h"

namespace starbench::detail {

std::optional<std::vector<CsvRecord>> parse_csv(std::string_view text) {
    std::vector<CsvRecord> records;
    CsvRecord record;
    std::string field;
    std::size_t i = 0;
    bool record_open = false;
    const auto end_record = [&] {
        record.push_back(std::move(field));
        field.clear();
        records.push_back(std::move(record));
        record.clear();
        record_open = false;
    };
    while (i < text.size()) {
        const char c = text[i];
        if (c == '"' && field.empty()) {
            // A quoted field: up to the closing quote, with "" for a quote.
            record_open = true;
            ++i;
            bool closed = false;
            while (i < text.size()) {
                if (text[i] == '"') {
                    if (i + 1 < text.size() && text[i + 1] == '"') {
                        field.push_back('"');
                        i += 2;
                        continue;
                    }
                    closed = true;
                    ++i;
                    break;
                }
                field.push_back(text[i++]);
            }
            if (!closed) {
                return std::nullopt;
            }
            if (i < text.size() && text[i] != ',' && text[i] != '\n' && text[i] != '\r') {
                return std::nullopt;
            }
            continue;
        }
        if (c == ',') {
            record.push_back(std::move(field));
            field.clear();
            record_open = true;
            ++i;
        } else if (c == '\r' || c == '\n') {
            end_record();
            i += (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ? 2U : 1U;
        } else if (c == '"') {
            return std::nullopt;
        } else {
            field.push_back(c);
            record_open = true;
            ++i;
        }
    }
    if (record_open || !field.empty() || !record.empty()) {
        end_record();
    }
    return records;
}

} // namespace starbench::detail
