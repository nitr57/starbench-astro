// SPDX-License-Identifier: GPL-3.0-or-later

// The notices of this build: Starbench's own licence, authors and copyright line, and the
// software and data of other authors that its programs contain or use, each with its version,
// licence, entry and licence texts. They are the list from which THIRD-PARTY-NOTICES.txt of a
// package is written (cmake/StarbenchNotices.cmake), compiled in, so that the programs show them
// (Help › Licences, `starbench-cli licences`) also where no file lies beside them.

#pragma once

#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// A licence text of a notice.
struct NoticeText {
    /// What the text is, as the notices head it: the component and the file of its source, such
    /// as "libtiff: LICENSE.md".
    std::string_view title;
    /// The text, unchanged.
    std::string_view text;
};

/// Software or data of other authors that this build contains or uses.
struct ThirdPartyNotice {
    /// Lower case, for the command line: "libtiff", "vulkan-headers", "reference-spectra".
    std::string_view identifier;
    /// The name, such as "libtiff" or "LZ4, as bundled with libXISF".
    std::string_view name;
    /// The version this build has, as git or the installed package gave it; empty where none is
    /// known.
    std::string_view version;
    /// The licence, short: an SPDX expression ("MIT", "LGPL-3.0-only") or a name.
    std::string_view licence;
    /// The entry of THIRD-PARTY-NOTICES.txt: the name and version, what it is used for, the
    /// licence and where the source is, in lines of at most 89 characters, ending with a line
    /// break.
    std::string_view entry;
    /// The licence texts it names, in order; none for data whose entry says everything.
    std::span<const NoticeText> texts;
    /// Whether the GNU General Public License of Starbench (program_licence()) is part of its
    /// licence too: a library under the same licence, or Qt's LGPL, which adds permissions to it.
    bool program_licence = false;
};

/// The notices of this build, in the order of THIRD-PARTY-NOTICES.txt.
[[nodiscard]] std::span<const ThirdPartyNotice> third_party_notices();

/// The notice with the given identifier or name (case is ignored); null if there is none.
[[nodiscard]] const ThirdPartyNotice* find_third_party_notice(std::string_view name);

/// A notice whole, as a reader wants it: its entry, then each licence text under its title
/// ("=== libtiff: LICENSE.md"), then the GNU General Public License if it applies.
[[nodiscard]] std::string notice_text(const ThirdPartyNotice& notice);

/// Starbench's licence, the GNU General Public License version 3: the file LICENSE.
[[nodiscard]] std::string_view program_licence();

/// The file AUTHORS: who started Starbench and who contributed.
[[nodiscard]] std::string_view program_authors();

/// The copyright line, such as "Copyright 2026 the Starbench Astro authors."
[[nodiscard]] std::string_view program_copyright();

/// From LibRaw's COPYRIGHT, shown alongside the program copyright in builds with camera raw.
inline constexpr std::string_view libraw_copyright = "Copyright (C) 2008-2025 LibRaw LLC";

/// The title of the GNU General Public License in notice_text().
inline constexpr std::string_view program_licence_title =
    "GNU General Public License, version 3: LICENSE.txt";

} // namespace starbench
