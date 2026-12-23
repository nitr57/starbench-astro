// SPDX-License-Identifier: GPL-3.0-or-later

// Credits to other free programs whose method, idea, defaults, code or data a process or a command
// takes up (ProcessDeclaration::credits). A credit is short and structured: what was taken, the
// tool or method it comes from, the program, the author, and the licence and address. The
// process window shows it as a line of its own, the About window lists all of them, and the
// command line, Python and MCP give it with the description. Papers and books stay in the Sources
// comments of the code and under Sources on the pages of the processes and methods; programs that
// are not free software are never credited here (docs/provenance.md). Data that a process fetches
// at run time and works with, such as an all-sky survey it compares the image with, is credited the
// same way (CreditKind::data).

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What a process takes from another program.
enum class CreditKind {
    /// The method it computes follows a tool of the other program, written anew.
    method,
    /// The idea comes from the other program; the method is written for Starbench.
    idea,
    /// The defaults of its settings are those of the other program.
    defaults,
    /// Code of the other program is ported into Starbench; its notice and licence are among the
    /// notices of every package.
    code,
    /// The process works with these data, which it fetches at run time or the user fetches on
    /// request; none of them is part of Starbench.
    data,
};

/// A credit to another free program.
struct Credit {
    CreditKind kind = CreditKind::method;
    /// The tool, script or method as its program names it, such as "Star Stretch".
    std::string work;
    /// The program it belongs to, such as "Seti Astro Suite Pro"; empty where the work stands on
    /// its own, such as a script of its own name.
    std::string program;
    /// Its author or authors, such as "Franklin Marek".
    std::string author;
    /// The SPDX identifier of its licence, such as "GPL-3.0"; empty where it states none.
    std::string licence = {};
    /// Where it is published; empty for none.
    std::string address = {};
    /// The part of the process the credit is for, such as "lightness and chroma modes"; empty
    /// for the whole process.
    std::string part = {};

    friend bool operator==(const Credit&, const Credit&) = default;
};

/// The name of a kind as the command line, Python and MCP give it: "method", "idea",
/// "defaults", "code" or "data".
[[nodiscard]] std::string_view credit_kind_name(CreditKind kind) noexcept;

/// The credit in one line, as the process window shows it: what was taken, of which part, and
/// from whom, such as "Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek" or "Idea of
/// the lightness and chroma modes: VeraLux Curves, Riccardo Paterniti".
[[nodiscard]] std::string credit_text(const Credit& credit);

/// The licence and the address, such as "GPL-3.0, https://github.com/...", or the one there is;
/// empty for neither.
[[nodiscard]] std::string credit_source_text(const Credit& credit);

/// credit_text with the licence and the address in parentheses, as the command line, Python and
/// MCP give it.
[[nodiscard]] std::string credit_full_text(const Credit& credit);

} // namespace starbench
