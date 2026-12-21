// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/notices.h"

#include "notices_data.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace starbench {

namespace {

std::string_view view(notices_data::Span span) {
    // The bytes are text (UTF-8); they are kept as unsigned char so that every byte can be
    // written as a number in the generated source.
    return {reinterpret_cast<const char*>(notices_data::bytes) + span.offset, span.size};
}

struct Table {
    std::vector<NoticeText> texts;
    std::vector<ThirdPartyNotice> notices;
};

const Table& table() {
    static const Table made = [] {
        Table result;
        result.texts.reserve(notices_data::text_count);
        for (std::size_t i = 0; i < notices_data::text_count; ++i) {
            result.texts.push_back(
                {view(notices_data::texts[i].title), view(notices_data::texts[i].text)});
        }
        const std::span<const NoticeText> all(result.texts);
        for (std::size_t i = 0; i < notices_data::component_count; ++i) {
            const notices_data::Component& component = notices_data::components[i];
            result.notices.push_back({view(component.identifier), view(component.name),
                                      view(component.version), view(component.licence),
                                      view(component.entry),
                                      all.subspan(component.first_text, component.text_count),
                                      component.program_licence});
        }
        return result;
    }();
    return made;
}

bool same_ignoring_case(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) ==
               std::tolower(static_cast<unsigned char>(y));
    });
}

void append_text(std::string& out, std::string_view title, std::string_view text) {
    out += "\n=== ";
    out += title;
    out += "\n\n";
    out += text;
    if (!text.empty() && text.back() != '\n') {
        out += '\n';
    }
}

} // namespace

std::span<const ThirdPartyNotice> third_party_notices() { return table().notices; }

const ThirdPartyNotice* find_third_party_notice(std::string_view name) {
    for (const ThirdPartyNotice& notice : third_party_notices()) {
        if (same_ignoring_case(notice.identifier, name) || same_ignoring_case(notice.name, name)) {
            return &notice;
        }
    }
    return nullptr;
}

std::string notice_text(const ThirdPartyNotice& notice) {
    std::string out(notice.entry);
    for (const NoticeText& text : notice.texts) {
        append_text(out, text.title, text.text);
    }
    if (notice.program_licence) {
        append_text(out, program_licence_title, program_licence());
    }
    return out;
}

std::string_view program_licence() { return view(notices_data::program_licence); }

std::string_view program_authors() { return view(notices_data::program_authors); }

std::string_view program_copyright() { return view(notices_data::program_copyright); }

} // namespace starbench
