// SPDX-License-Identifier: GPL-3.0-or-later

// The table of the notices as cmake/StarbenchNotices.cmake generates it (notices_data.cpp in the
// build folder): every text one after the other in one array of bytes, and records that give
// where each lies in it. notices.cpp makes starbench/notices.h of it.

#pragma once

#include <cstddef>

namespace starbench::notices_data {

/// A text in bytes: where it starts and how many bytes it has.
struct Span {
    std::size_t offset = 0;
    std::size_t size = 0;
};

struct Component {
    Span identifier;
    Span name;
    Span version;
    Span licence;
    Span entry;
    /// The first of its texts in texts, and how many it has.
    std::size_t first_text = 0;
    std::size_t text_count = 0;
    bool program_licence = false;
};

struct Text {
    Span title;
    Span text;
};

/// All texts; one zero byte follows the last.
extern const unsigned char bytes[];
/// component_count components and text_count texts, each array followed by an empty element.
extern const Component components[];
extern const std::size_t component_count;
extern const Text texts[];
extern const std::size_t text_count;
extern const Span program_licence;
extern const Span program_authors;
extern const Span program_copyright;

} // namespace starbench::notices_data
