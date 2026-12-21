// SPDX-License-Identifier: GPL-3.0-or-later

#include "process/credits.h"

#include <utility>

namespace starbench {

std::string_view credit_kind_name(CreditKind kind) noexcept {
    switch (kind) {
    case CreditKind::idea:
        return "idea";
    case CreditKind::defaults:
        return "defaults";
    case CreditKind::code:
        return "code";
    case CreditKind::data:
        return "data";
    case CreditKind::method:
        break;
    }
    return "method";
}

std::string credit_text(const Credit& credit) {
    std::string kind;
    switch (credit.kind) {
    case CreditKind::idea:
        kind = "Idea";
        break;
    case CreditKind::defaults:
        kind = "Defaults";
        break;
    case CreditKind::code:
        kind = "Code";
        break;
    case CreditKind::data:
        kind = "Data";
        break;
    case CreditKind::method:
        kind = "Method";
        break;
    }
    if (!credit.part.empty()) {
        kind += " of the " + credit.part;
    }
    std::string source = credit.work;
    if (!credit.program.empty()) {
        source += " of " + credit.program;
    }
    return kind + ": " + source + ", " + credit.author;
}

std::string credit_source_text(const Credit& credit) {
    if (credit.licence.empty() || credit.address.empty()) {
        return credit.licence + credit.address;
    }
    return credit.licence + ", " + credit.address;
}

std::string credit_full_text(const Credit& credit) {
    const std::string source = credit_source_text(credit);
    return source.empty() ? credit_text(credit) : credit_text(credit) + " (" + source + ")";
}

namespace detail {

Credit seti_astro_suite_pro_credit(CreditKind kind, std::string work, std::string part) {
    return Credit{.kind = kind,
                  .work = std::move(work),
                  .program = "Seti Astro Suite Pro",
                  .author = "Franklin Marek",
                  .licence = "GPL-3.0",
                  .address = "https://github.com/setiastro/setiastrosuitepro",
                  .part = std::move(part)};
}

Credit veralux_credit(CreditKind kind, std::string work, std::string part) {
    return Credit{.kind = kind,
                  .work = std::move(work),
                  .program = {},
                  .author = "Riccardo Paterniti",
                  .licence = "GPL-3.0-or-later",
                  .address = "https://gitlab.com/free-astro/siril-scripts",
                  .part = std::move(part)};
}

Credit siril_credit(CreditKind kind, std::string work, std::string part) {
    return Credit{.kind = kind,
                  .work = std::move(work),
                  .program = "Siril",
                  .author = "Team free-astro",
                  .licence = "GPL-3.0-or-later",
                  .address = "https://siril.org",
                  .part = std::move(part)};
}

} // namespace detail

} // namespace starbench
