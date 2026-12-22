// SPDX-License-Identifier: GPL-3.0-or-later

// The notices of the build (starbench/notices.h), which the Help menu of the program and
// `starbench-cli licences` show: they are the entries of THIRD-PARTY-NOTICES.txt that the build
// wrote as a package writes them, in the same order; every one has a licence text or an entry
// that says everything; and Starbench's own licence and authors are the repository's LICENSE and
// AUTHORS, byte for byte.

#include <starbench/notices.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

std::string read_file(const char* path) {
    // Match the LF text CMake reads from both LF and CRLF files.
    std::ifstream file(path);
    REQUIRE(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// The entries of the notices file: the parts between the rules, after the header and before
/// the licence texts.
std::vector<std::string> notice_entries(const std::string& notices) {
    const std::string rule = std::string(89, '-') + "\n";
    std::vector<std::string> parts;
    std::size_t at = notices.find(rule);
    while (at != std::string::npos) {
        const std::size_t start = at + rule.size();
        const std::size_t next = notices.find(rule, start);
        parts.push_back(
            notices.substr(start, next == std::string::npos ? std::string::npos : next - start));
        at = next;
    }
    std::vector<std::string> entries;
    for (const std::string& part : parts) {
        if (part.starts_with("Licence texts\n")) {
            break;
        }
        entries.push_back(part);
    }
    return entries;
}

} // namespace

TEST_CASE("notices: the entries of THIRD-PARTY-NOTICES.txt, in its order", "[notices]") {
    const std::vector<std::string> entries = notice_entries(read_file(STARBENCH_NOTICES_FILE));
    const auto notices = starbench::third_party_notices();
    REQUIRE(entries.size() == notices.size());
    for (std::size_t i = 0; i < notices.size(); ++i) {
        INFO(std::string(notices[i].identifier));
        // Each entry is followed by an empty line in the file.
        CHECK(entries[i] == std::string(notices[i].entry) + "\n");
    }
}

TEST_CASE("notices: every component has its name, licence and text", "[notices]") {
    const std::string notices_file = read_file(STARBENCH_NOTICES_FILE);
    for (const starbench::ThirdPartyNotice& notice : starbench::third_party_notices()) {
        INFO(std::string(notice.identifier));
        CHECK_FALSE(notice.identifier.empty());
        CHECK_FALSE(notice.name.empty());
        CHECK_FALSE(notice.licence.empty());
        CHECK(notice.entry.ends_with("\n"));
        CHECK(starbench::find_third_party_notice(notice.identifier) == &notice);
        for (const starbench::NoticeText& text : notice.texts) {
            INFO(std::string(text.title));
            CHECK_FALSE(text.title.empty());
            CHECK_FALSE(text.text.empty());
            // Where the file carries the text (a package puts some into licenses/ instead), it
            // is the same under the same title.
            const std::string title = "=== " + std::string(text.title) + "\n\n";
            if (notices_file.find(title) != std::string::npos) {
                CHECK(notices_file.find(title + std::string(text.text)) != std::string::npos);
            }
        }
        // Data whose entry names its licence and where it is may go without a text; software
        // always has one.
        if (notice.identifier != "gaia" && notice.identifier != "vizier" &&
            notice.identifier != "halpha-map" && notice.identifier != "star-colours") {
            CHECK((!notice.texts.empty() || notice.program_licence));
        }
        const std::string whole = starbench::notice_text(notice);
        CHECK(whole.starts_with(notice.entry));
        if (notice.program_licence) {
            CHECK(whole.find(starbench::program_licence()) != std::string::npos);
        }
    }
    CHECK(starbench::find_third_party_notice("ZLIB") == starbench::find_third_party_notice("zlib"));
    CHECK(starbench::find_third_party_notice("no such component") == nullptr);
}

TEST_CASE("notices: Starbench's own licence and authors are LICENSE and AUTHORS", "[notices]") {
    CHECK(starbench::program_licence() == read_file(STARBENCH_SOURCE_LICENSE));
    CHECK(starbench::program_authors() == read_file(STARBENCH_SOURCE_AUTHORS));
    CHECK(starbench::program_copyright().starts_with("Copyright "));
}
