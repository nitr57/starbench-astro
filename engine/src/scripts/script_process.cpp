// SPDX-License-Identifier: GPL-3.0-or-later

// The process of a script (starbench/scripts.h): it writes the image and the request into an
// exchange folder, runs the script there with the user's Python through the runner that
// Starbench embeds (script_runner.py), follows what the runner says, and reads the result back.

#include "external/bridge.h"
#include "external/exchange.h"
#include "external/subprocess.h"
#include "kernels/script_runner.py.h"
#include "kernels/sirilpy_stand_in.py.h"
#include "scripts/script_internal.h"
#include "text/number_text.h"

#include <starbench/external_tools.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

namespace starbench::detail {

namespace {

std::string json_text(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                constexpr std::string_view digits = "0123456789abcdef";
                out += "\\u00";
                out += digits[(static_cast<unsigned char>(c) >> 4U) & 0xFU];
                out += digits[static_cast<unsigned char>(c) & 0xFU];
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

std::string json_number(double value) {
    return std::isfinite(value) ? shortest_real_text(value) : std::string("null");
}

std::string json_value(const ParameterValue& value) {
    return std::visit(
        [](const auto& held) -> std::string {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, bool>) {
                return held ? "true" : "false";
            } else if constexpr (std::is_same_v<Held, std::int64_t>) {
                return std::to_string(held);
            } else if constexpr (std::is_same_v<Held, double>) {
                return json_number(held);
            } else if constexpr (std::is_same_v<Held, std::string>) {
                return json_text(held);
            } else {
                std::string out = "[";
                for (std::size_t i = 0; i < held.size(); ++i) {
                    out += (i > 0 ? ", [" : "[") + json_number(held[i].x) + ", " +
                           json_number(held[i].y) + "]";
                }
                return out + "]";
            }
        },
        value);
}

std::string json_keyword_value(const HeaderValue& value) {
    return std::visit(
        [](const auto& held) -> std::string {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, std::monostate>) {
                return "null";
            } else if constexpr (std::is_same_v<Held, bool>) {
                return held ? "true" : "false";
            } else if constexpr (std::is_same_v<Held, std::int64_t>) {
                return std::to_string(held);
            } else if constexpr (std::is_same_v<Held, double>) {
                return json_number(held);
            } else {
                return json_text(held);
            }
        },
        value);
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

void write_text(const std::filesystem::path& file, std::string_view text, std::string_view who) {
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) {
        throw ProcessError("The files for " + std::string(who) + " could not be written into " +
                           path_text(file.parent_path()) + ".");
    }
}

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == text.npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t");
    return std::string(text.substr(first, last - first + 1));
}

/// A sentence ends with a full stop, unless it ends with other punctuation already.
std::string sentence(std::string text) {
    if (!text.empty() && text.back() != '.' && text.back() != '!' && text.back() != '?') {
        text += '.';
    }
    return text;
}

/// A time limit in words, such as "1 hour", "45 minutes" or "90 seconds".
std::string duration_text(double seconds) {
    const auto plural = [](long long count, std::string_view unit) {
        return std::to_string(count) + " " + std::string(unit) + (count == 1 ? "" : "s");
    };
    const long long whole = std::llround(seconds);
    if (whole >= 3600 && whole % 3600 == 0) {
        return plural(whole / 3600, "hour");
    }
    if (whole >= 60 && whole % 60 == 0) {
        return plural(whole / 60, "minute");
    }
    return plural(whole, "second");
}

/// The last lines of a script's error output as one message, or nothing if it wrote none; empty
/// lines are left out.
std::string error_output_message(const std::vector<std::string>& lines) {
    constexpr std::size_t most_lines = 20;
    std::vector<std::string_view> written;
    for (const std::string& line : lines) {
        if (!trimmed(line).empty()) {
            written.emplace_back(line);
        }
    }
    if (written.empty()) {
        return {};
    }
    std::string text = "error output:";
    std::size_t first = 0;
    if (written.size() > most_lines) {
        text = "the last " + std::to_string(most_lines) + " lines of the error output:";
        first = written.size() - most_lines;
    }
    for (std::size_t i = first; i < written.size(); ++i) {
        text += "\n";
        text += written[i];
    }
    return text;
}

/// What the runner said while the script ran.
struct RunnerState {
    std::optional<double> progress;
    std::string error;
    std::string missing;
};

class ScriptProcess final : public Process {
  public:
    ScriptProcess(ScriptHeader header, ScriptSource source)
        : Process(with_script(std::move(header.declaration), source)), source_(std::move(source)) {}

    [[nodiscard]] const ScriptSource& source() const noexcept { return source_; }

  protected:
    [[nodiscard]] std::optional<std::string> check_available() const override {
        const ExternalToolStatus python = external_tool_status("python");
        if (!python.found) {
            return declaration().label + " is a script, which runs in Python: " + python.problem;
        }
        if (!script_approved(*this)) {
            std::string modules;
            for (const ScriptModule& module : source_.modules) {
                modules += (modules.empty() ? " and the modules it imports from the script folder, "
                                            : ", ") +
                           module.name + (&module == &source_.modules.back() ? "," : "");
            }
            return declaration().label + " runs only after you have allowed its script " +
                   file_name() + " (version " + source_.version() + ")" + modules +
                   " to run: a script is a program with your rights. The program shows the "
                   "script and asks when you apply it.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& /*parameters*/) const override {
        return "script " + file_name() + ", version " + source_.version();
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::string& label = declaration().label;
        const ExternalToolStatus python = external_tool_status("python");
        if (!python.found) {
            throw ProcessError(label + " is a script, which runs in Python: " + python.problem);
        }
        // apply checked this already; the allowance can have been withdrawn since.
        if (!script_approved(*this)) {
            throw ProcessError(*check_available());
        }
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }

        // The folder and everything in it are removed when this function ends, in every way.
        const ExchangeFolder folder("script");
        write_npy(input, folder.file("input.npy"));
        write_text(folder.file("script.py"), source_.text, file_name());
        for (std::size_t i = 0; i < source_.modules.size(); ++i) {
            write_text(folder.file(module_file(i)), source_.modules[i].text, file_name());
        }
        write_text(folder.file("starbench_runner.py"), kernels::script_runner, file_name());
        if (source_.kind == ScriptKind::siril) {
            std::filesystem::create_directory(folder.file("sirilpy"));
            write_text(folder.file("sirilpy") / "__init__.py", kernels::sirilpy_stand_in,
                       file_name());
        }
        write_text(folder.file("request.json"), request(input, parameters), file_name());
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }

        RunnerState state;
        double reported = 0.0;
        SubprocessRequest run;
        run.program = python.program;
        run.arguments = {"-u", "-B", path_argument(folder.file("starbench_runner.py")),
                         path_argument(folder.path())};
        run.working_directory = folder.path();
        run.environment = {{"PYTHONIOENCODING", "utf-8"},
                           {"PYTHONUTF8", "1"},
                           {"PYTHONDONTWRITEBYTECODE", "1"},
                           {"SIRIL_PYTHON_CLI", "1"}};
        const double limit = external_time_limit();
        run.time_limit =
            std::chrono::milliseconds(std::llround(std::min(limit, 365.0 * 86400.0) * 1000.0));
        run.cancel = context.cancel;
        run.on_line = [&](OutputStream stream, std::string_view line) {
            if (stream == OutputStream::standard_error) {
                // Told once the script has ended: many write a progress bar there, of which every
                // redrawing is a line.
                return;
            }
            constexpr std::string_view protocol = "starbench:";
            if (line.substr(0, protocol.size()) != protocol) {
                // What the script printed itself.
                if (const std::string text = trimmed(line); !text.empty()) {
                    context.report_message(label + ": " + text);
                }
                return;
            }
            line.remove_prefix(protocol.size());
            const auto space = line.find(' ');
            const std::string_view kind = line.substr(0, space);
            const std::string text =
                space == line.npos ? std::string() : trimmed(line.substr(space + 1));
            if (kind == "progress") {
                const std::optional<double> read = parse_real(text);
                if (read && std::isfinite(*read)) {
                    // Progress stays below 1: the report of 1 comes from apply.
                    const double fraction = std::clamp(*read, 0.0, 1.0) * 0.99;
                    if (fraction > reported) {
                        reported = fraction;
                        context.report_progress(fraction);
                    }
                }
            } else if (kind == "message") {
                context.report_message(label + ": " + text);
            } else if (kind == "missing") {
                state.missing = text;
            } else if (kind == "error") {
                state.error = text;
            }
        };
        run.on_tick = [&] { context.report_progress(reported); };

        SubprocessResult result;
        try {
            result = run_subprocess(run);
        } catch (const SubprocessError& error) {
            throw ProcessError(std::string(error.what()) + ". The image is unchanged.");
        }
        switch (result.end) {
        case SubprocessEnd::cancelled:
            throw ProcessCancelled();
        case SubprocessEnd::time_limit:
            throw ProcessError(label + " did not finish within the time limit of " +
                               duration_text(limit) +
                               " for external programs and was stopped; the image is unchanged. "
                               "The limit is set in the settings of the program (External "
                               "Tools).");
        case SubprocessEnd::signalled:
            throw ProcessError(label + ": Python ended abnormally (signal " +
                               std::to_string(result.signal) + ") while it ran " + file_name() +
                               ". The image is unchanged.");
        case SubprocessEnd::exited:
            break;
        }
        if (!state.missing.empty()) {
            throw ProcessError(missing_message(state.missing, python.program));
        }
        if (result.exit_code != 0 || !state.error.empty()) {
            std::string detail = state.error;
            if (detail.empty()) {
                const std::string messages = last_messages(result);
                detail = "Python ended with exit code " + std::to_string(result.exit_code) +
                         " while it ran " + file_name() +
                         (messages.empty() ? std::string() : ". Its last output: " + messages);
            }
            throw ProcessError(label + ": " + sentence(detail) + " The image is unchanged.");
        }
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        Image output = read_npy(folder.file("output.npy"), input, label + " (" + file_name() + ")");
        if (const std::string text = error_output_message(result.error_lines); !text.empty()) {
            context.report_message(label + ": " + text);
        }
        return output;
    }

  private:
    static ProcessDeclaration with_script(ProcessDeclaration declaration,
                                          const ScriptSource& source) {
        declaration.script = path_text(source.file);
        declaration.repeatable = false;
        declaration.keeps_size = true;
        // A script may do anything: its preview is of the full image.
        declaration.reduced_preview = ReducedPreview::full;
        const std::string about =
            "This process is the script " + path_text(source.file.filename()) + " (version " +
            source.version() + "), which runs in your own Python, not in Starbench.";
        declaration.description =
            declaration.description.empty() ? about : declaration.description + "\n\n" + about;
        return declaration;
    }

    /// The file in the exchange folder that holds the text of a module; no name Python imports.
    [[nodiscard]] static std::string module_file(std::size_t index) {
        return "module_" + std::to_string(index) + ".txt";
    }

    [[nodiscard]] std::string file_name() const { return path_text(source_.file.filename()); }

    [[nodiscard]] std::string request(const Image& input, const ParameterSet& parameters) const {
        std::string text = "{\"api\": 1, \"kind\": ";
        text += source_.kind == ScriptKind::siril ? "\"siril\"" : "\"starbench\"";
        text += ", \"script_name\": " + json_text(file_name());
        text += ", \"script_folder\": " +
                json_text(path_text(std::filesystem::absolute(source_.file).parent_path()));
        text += ", \"modules\": [";
        for (std::size_t i = 0; i < source_.modules.size(); ++i) {
            const ScriptModule& module = source_.modules[i];
            text += (i > 0 ? ", [" : "[") + json_text(module.name) + ", " +
                    json_text(path_text(module.file)) + ", " + json_text(module_file(i)) + "]";
        }
        text += "]";
        text += ", \"parameters\": {";
        const auto& declared = declaration().parameters;
        for (std::size_t i = 0; i < declared.size(); ++i) {
            text += (i > 0 ? ", " : "") + json_text(declared[i].identifier) + ": " +
                    json_value(parameters.values()[i]);
        }
        // A script for Siril reads its settings from its command line, as Siril's pyscript
        // passes them: --identifier value, a switch alone when it is on.
        text += "}, \"arguments\": [";
        bool first = true;
        for (std::size_t i = 0; i < declared.size(); ++i) {
            const ParameterValue& value = parameters.values()[i];
            std::string option = "--" + declared[i].identifier;
            std::replace(option.begin(), option.end(), '_', '-');
            if (const bool* on = std::get_if<bool>(&value)) {
                if (*on) {
                    text += (first ? "" : ", ") + json_text(option);
                    first = false;
                }
                continue;
            }
            text += (first ? "" : ", ") + json_text(option) + ", " +
                    json_text(parameter_value_text(declared[i], value));
            first = false;
        }
        text += "], \"keywords\": [";
        const auto& keywords = input.metadata().keywords;
        for (std::size_t i = 0; i < keywords.size(); ++i) {
            text += (i > 0 ? ", [" : "[") + json_text(keywords[i].name) + ", " +
                    json_keyword_value(keywords[i].value) + ", " + json_text(keywords[i].comment) +
                    "]";
        }
        return text + "]}\n";
    }

    [[nodiscard]] std::string missing_message(const std::string& package,
                                              const std::filesystem::path& program) const {
        std::string text =
            file_name() + " needs the Python package \"" + package + "\", which the Python at " +
            path_text(program) +
            " does not have. Install it for that Python (for example: " + path_text(program) +
            " -m pip install " + package +
            "), or choose another Python in the settings of the program "
            "(External Tools).";
        if (!source_.dependencies.empty()) {
            text += " The script declares these packages: ";
            for (std::size_t i = 0; i < source_.dependencies.size(); ++i) {
                text += (i > 0 ? ", " : "") + source_.dependencies[i];
            }
            text += ".";
        }
        return text + " The image is unchanged.";
    }

    ScriptSource source_;
};

} // namespace

std::unique_ptr<Process> make_script_process(ScriptHeader header, ScriptSource source) {
    return std::make_unique<ScriptProcess>(std::move(header), std::move(source));
}

} // namespace starbench::detail

namespace starbench {

const ScriptSource* script_source(const Process& process) {
    if (process.declaration().script.empty()) {
        return nullptr;
    }
    const auto* script = dynamic_cast<const detail::ScriptProcess*>(&process);
    return script != nullptr ? &script->source() : nullptr;
}

} // namespace starbench
