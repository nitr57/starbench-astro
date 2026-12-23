// SPDX-License-Identifier: GPL-3.0-or-later

// The modules of the script folder that a script imports (find_script_modules), found by reading
// the import statements without running anything. What this reading misses never runs: the runner
// (script_runner.py) loads the modules found here, with the text read here, and refuses every
// other file of the script folder.

#include "external/sha256.h"
#include "scripts/script_internal.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace starbench::detail {

namespace {

/// The most modules of a script, and the most bytes of their texts together. What lies beyond is
/// not shown and does not run.
constexpr std::size_t most_modules = 500;
constexpr std::uintmax_t most_module_bytes = std::uintmax_t{16} << 20U;

struct Token {
    enum class Kind { name, text, sign, end_of_statement };
    Kind kind = Kind::sign;
    /// The name, the text of a string without its quotes, or the sign.
    std::string text;
};

bool name_byte(char c) {
    // Every byte of a letter outside ASCII counts as part of a name.
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

/// The tokens of a Python file as far as import statements need them: comments and the insides
/// of strings are no code, a line that ends within brackets or with a backslash goes on.
std::vector<Token> python_tokens(std::string_view text) {
    std::vector<Token> tokens;
    int brackets = 0;
    std::size_t i = 0;
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        i = 3;
    }
    while (i < text.size()) {
        const char c = text[i];
        if (c == '#') {
            while (i < text.size() && text[i] != '\n' && text[i] != '\r') {
                ++i;
            }
        } else if (c == '\n' || c == '\r') {
            if (brackets == 0) {
                tokens.push_back({Token::Kind::end_of_statement, {}});
            }
            ++i;
        } else if (c == '\\' && i + 1 < text.size() &&
                   (text[i + 1] == '\n' || text[i + 1] == '\r')) {
            i += text.substr(i + 1, 2) == "\r\n" ? 3U : 2U;
        } else if (c == '"' || c == '\'') {
            const std::string mark(text.substr(i, 3) == std::string(3, c) ? 3 : 1, c);
            i += mark.size();
            const std::size_t start = i;
            while (i < text.size() && text.substr(i, mark.size()) != mark &&
                   (mark.size() == 3 || (text[i] != '\n' && text[i] != '\r'))) {
                i += text[i] == '\\' ? 2U : 1U;
            }
            i = std::min(i, text.size());
            // The letters before the quote (r"", b"") are its prefix, no name.
            if (start >= mark.size() + 1 && name_byte(text[start - mark.size() - 1]) &&
                !tokens.empty() && tokens.back().kind == Token::Kind::name) {
                tokens.pop_back();
            }
            tokens.push_back({Token::Kind::text, std::string(text.substr(start, i - start))});
            i += i < text.size() && text[i] == c ? mark.size() : 0U;
        } else if (name_byte(c)) {
            const std::size_t start = i;
            while (i < text.size() && name_byte(text[i])) {
                ++i;
            }
            tokens.push_back({Token::Kind::name, std::string(text.substr(start, i - start))});
        } else {
            if (c == '(' || c == '[' || c == '{') {
                ++brackets;
            } else if (c == ')' || c == ']' || c == '}') {
                brackets = std::max(brackets - 1, 0);
            }
            if (c != ' ' && c != '\t' && c != '\f') {
                tokens.push_back({Token::Kind::sign, std::string(1, c)});
            }
            ++i;
        }
    }
    tokens.push_back({Token::Kind::end_of_statement, {}});
    return tokens;
}

/// The names of the modules that a Python file may import, each as "a.b.c"; package is the
/// package the file belongs to ("" for none), to which relative imports refer. "from a import b"
/// gives a and a.b, since b may be a module.
std::vector<std::string> imported_names(std::string_view text, const std::string& package) {
    const std::vector<Token> tokens = python_tokens(text);
    std::vector<std::string> names;
    std::size_t i = 0;
    const auto is = [&](std::string_view sign) {
        return i < tokens.size() && tokens[i].kind == Token::Kind::sign && tokens[i].text == sign;
    };
    const auto is_name = [&] { return i < tokens.size() && tokens[i].kind == Token::Kind::name; };
    const auto dotted = [&] {
        std::string name;
        while (is_name()) {
            name += tokens[i++].text;
            if (!is(".")) {
                break;
            }
            name += '.';
            ++i;
        }
        return name;
    };
    const auto skip_alias = [&] {
        if (is_name() && tokens[i].text == "as") {
            i += 2;
        }
    };
    while (i < tokens.size()) {
        const bool starts = i == 0 || tokens[i - 1].kind == Token::Kind::end_of_statement ||
                            (tokens[i - 1].kind == Token::Kind::sign &&
                             (tokens[i - 1].text == ";" || tokens[i - 1].text == ":"));
        const std::string word = is_name() ? tokens[i].text : std::string();
        ++i;
        if (starts && word == "import") {
            do {
                names.push_back(dotted());
                skip_alias();
            } while (is(",") && ++i < tokens.size());
        } else if (starts && word == "from") {
            std::string base;
            if (is(".")) {
                // One dot is the package itself, each further one the package above it.
                base = package;
                for (++i; is("."); ++i) {
                    const auto dot = base.rfind('.');
                    base = dot == base.npos ? std::string() : base.substr(0, dot);
                }
            }
            if (is_name() && tokens[i].text != "import") {
                base += (base.empty() ? "" : ".") + dotted();
            }
            names.push_back(base);
            if (is_name() && tokens[i].text == "import") {
                ++i;
                if (is("(")) {
                    ++i;
                }
                while (is_name()) {
                    names.push_back(base + (base.empty() ? "" : ".") + tokens[i++].text);
                    skip_alias();
                    if (is(",")) {
                        ++i;
                    }
                }
            }
        } else if ((word == "import_module" || word == "__import__") && is("(") &&
                   i + 1 < tokens.size() && tokens[i + 1].kind == Token::Kind::text) {
            names.push_back(tokens[i + 1].text);
        }
    }
    return names;
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

/// Collects the modules of a script folder.
class ModuleSearch {
  public:
    explicit ModuleSearch(std::filesystem::path folder) : folder_(std::move(folder)) {}

    /// Follows the names that a text imports, then those that the modules found import.
    std::vector<ScriptModule> run(std::string_view text) {
        follow(text, {});
        for (std::size_t next = 0; next < modules_.size(); ++next) {
            const std::string name = modules_[next].name;
            const auto dot = name.rfind('.');
            const bool is_package = modules_[next].file.filename() == "__init__.py";
            const std::string source = modules_[next].text;
            follow(source, is_package         ? name
                           : dot == name.npos ? std::string()
                                              : name.substr(0, dot));
        }
        std::sort(modules_.begin(), modules_.end(),
                  [](const ScriptModule& a, const ScriptModule& b) { return a.name < b.name; });
        return std::move(modules_);
    }

  private:
    void follow(std::string_view text, const std::string& package) {
        for (const std::string& name : imported_names(text, package)) {
            find(name);
        }
    }

    /// Adds the module of a name, where the script folder has it, in the order in which Python
    /// looks: a package, a file, a folder without __init__.py.
    void find(const std::string& name) {
        std::filesystem::path folder = folder_;
        std::string found;
        std::size_t start = 0;
        while (start < name.size()) {
            const auto dot = std::min(name.find('.', start), name.size());
            const std::string part = name.substr(start, dot - start);
            // Only names: no path of an argument of import_module leaves the folder. Starbench
            // gives a script for Siril its own sirilpy.
            if (part.empty() || !std::all_of(part.begin(), part.end(), name_byte) ||
                (start == 0 && part == "sirilpy")) {
                return;
            }
            found += (found.empty() ? "" : ".") + part;
            const std::filesystem::path below =
                folder / std::filesystem::path(std::u8string(part.begin(), part.end()));
            std::error_code error;
            if (std::filesystem::is_regular_file(below / "__init__.py", error)) {
                add_package(below, found);
                return;
            }
            std::filesystem::path file = below;
            file += ".py";
            if (std::filesystem::is_regular_file(file, error)) {
                add(file, found);
                return;
            }
            if (!std::filesystem::is_directory(below, error)) {
                return;
            }
            folder = below;
            start = dot + 1;
        }
    }

    /// Adds every module of a package: which of them it loads can depend on the run. A folder
    /// that a link leads to a second time is read once; the runner knows a file by its path.
    void add_package(const std::filesystem::path& folder, const std::string& name) {
        std::error_code error;
        const std::filesystem::path place = std::filesystem::canonical(folder, error);
        if (error || !packages_.insert(place).second) {
            return;
        }
        std::vector<std::filesystem::path> entries;
        for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end;
             it.increment(error)) {
            entries.push_back(it->path());
        }
        std::sort(entries.begin(), entries.end());
        for (const std::filesystem::path& entry : entries) {
            const std::string file = path_text(entry.filename());
            if (file.front() == '.' || file == "__pycache__") {
                continue;
            }
            if (std::filesystem::is_directory(entry, error)) {
                add_package(entry, name + "." + file);
            } else if (entry.extension() == ".py") {
                add(entry, file == "__init__.py" ? name : name + "." + path_text(entry.stem()));
            }
        }
    }

    void add(const std::filesystem::path& file, const std::string& name) {
        if (modules_.size() >= most_modules || !names_.insert(name).second) {
            return;
        }
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(file, error);
        if (error || size > largest_script || bytes_ + size > most_module_bytes) {
            return;
        }
        std::ifstream stream(file, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(stream)),
                         std::istreambuf_iterator<char>());
        if (!stream && !stream.eof()) {
            return;
        }
        bytes_ += text.size();
        std::string sha256 = sha256_hex(text);
        modules_.push_back({name, file, std::move(text), std::move(sha256)});
    }

    std::filesystem::path folder_;
    std::vector<ScriptModule> modules_;
    std::set<std::string> names_;
    std::set<std::filesystem::path> packages_;
    std::uintmax_t bytes_ = 0;
};

} // namespace

std::vector<ScriptModule> find_script_modules(std::string_view text,
                                              const std::filesystem::path& folder) {
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(folder, error);
    return ModuleSearch(error ? folder : absolute).run(text);
}

} // namespace starbench::detail
