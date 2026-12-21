// SPDX-License-Identifier: GPL-3.0-or-later

#include "preprocess.h"

#include "cli_support.h"

#include <starbench/calibration.h>
#include <starbench/gpu.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace starbench::cli {

namespace {

namespace pre = starbench::preprocessing;
namespace fs = std::filesystem;

constexpr int exit_not_started = 2;
constexpr int exit_with_failures = 3;
constexpr int exit_cancelled = 4;

constexpr std::array<std::string_view, 15> value_options{
    "--frames",   "--bias",         "--darks",  "--flats",  "--lights",
    "--output",   "--preset",       "--set",    "--on",     "--off",
    "--existing", "--intermediate", "--format", "--memory", "--device"};
constexpr std::array<std::string_view, 10> more_value_options{
    "--threads", "--write", "--report",     "--parameters", "--resume",
    "--local",   "--cache", "--bulk-limit", "--leave-out",  "--take-back"};
constexpr std::array<std::string_view, 6> flag_options{"--check", "--plan",    "--json",
                                                       "--quiet", "--offline", "--compare-content"};
/// The options that make or change an arrangement, which --resume does not take.
constexpr std::array<std::string_view, 15> arranging_options{
    "--frames",   "--bias",         "--darks",  "--flats",  "--lights",
    "--output",   "--preset",       "--set",    "--on",     "--off",
    "--existing", "--intermediate", "--format", "--memory", "--compare-content"};
/// The options that may be given more than once.
constexpr std::array<std::string_view, 10> repeated_options{
    "--frames", "--bias", "--darks", "--flats",     "--lights",
    "--set",    "--on",   "--off",   "--leave-out", "--take-back"};

bool listed(std::string_view name, std::span<const std::string_view> names) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

struct Options {
    std::optional<std::string> arrangement;
    /// The options with a value, in the order given.
    std::vector<std::pair<std::string, std::string>> values;
    std::vector<std::string> flags;

    [[nodiscard]] std::optional<std::string> value(std::string_view name) const {
        for (const auto& [key, value] : values) {
            if (key == name) {
                return value;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool flag(std::string_view name) const {
        return std::find(flags.begin(), flags.end(), name) != flags.end();
    }
};

Options parse(std::span<const std::string> arguments, bool& help) {
    Options options;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            help = true;
        } else if (listed(argument, value_options) || listed(argument, more_value_options)) {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            if (!listed(argument, repeated_options) && options.value(argument)) {
                throw UsageError("option '" + argument + "' is given more than once");
            }
            options.values.emplace_back(argument, arguments[++i]);
        } else if (listed(argument, flag_options)) {
            options.flags.push_back(argument);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else if (options.arrangement) {
            throw UsageError("preprocess takes one arrangement file; got '" + *options.arrangement +
                             "' and '" + argument + "'");
        } else {
            options.arrangement = argument;
        }
    }
    return options;
}

/// A path of an arrangement: absolute, UTF-8, with '/' as separator.
std::string arrangement_path(const fs::path& path) {
    const std::u8string text = fs::absolute(path).lexically_normal().generic_u8string();
    return {text.begin(), text.end()};
}

/// The files of a --frames value: the file itself, or every FITS, XISF, TIFF and camera
/// raw file of the folder and its subfolders in the order of their names (numbers by their value).
std::vector<std::string> frame_files(const std::string& argument) {
    return pre::frame_files(path_from_argument(argument));
}

pre::ProcessId process_argument(std::string_view option, std::string_view text) {
    if (const auto process = pre::process_from_identifier(text)) {
        return *process;
    }
    std::string names;
    for (const pre::ProcessId process : pre::all_process_ids()) {
        names += (names.empty() ? "" : ", ") + std::string(pre::process_identifier(process));
    }
    throw UsageError(std::string(option) + ": unknown process '" + std::string(text) + "' (use " +
                     names + ")");
}

/// The scope of "<kind>:<key>" for an own setting of the process.
pre::Scope scope_argument(std::string_view option, pre::ProcessId process, std::string_view text) {
    const std::size_t colon = text.find(':');
    const std::vector<pre::ScopeKind> kinds = pre::scope_kinds_of(process);
    std::string allowed;
    for (const pre::ScopeKind kind : kinds) {
        allowed += (allowed.empty() ? "" : " or ") + std::string(pre::scope_kind_identifier(kind)) +
                   ":<key>";
    }
    const auto kind = colon == std::string_view::npos
                          ? std::nullopt
                          : pre::scope_kind_from_identifier(text.substr(0, colon));
    if (!kind || *kind == pre::ScopeKind::all ||
        std::find(kinds.begin(), kinds.end(), *kind) == kinds.end() || colon + 1 == text.size()) {
        throw UsageError(std::string(option) + ": the scope '" + std::string(text) +
                         "' is none of " + std::string(pre::process_identifier(process)) +
                         "; use " + allowed);
    }
    return pre::Scope{*kind, std::string(text.substr(colon + 1))};
}

/// --set <process>.<parameter>=<value>[@<scope>]: the value for all, or an own setting of the
/// scope, checked against the process's declaration.
void set_value(pre::Settings& settings, const std::string& text) {
    const std::size_t equals = text.find('=');
    const std::size_t dot = text.find('.');
    if (equals == std::string::npos || dot == std::string::npos || dot > equals || dot == 0 ||
        dot + 1 == equals) {
        throw UsageError("--set takes <process>.<parameter>=<value>[@<scope>]; got '" + text + "'");
    }
    const pre::ProcessId process = process_argument("--set", text.substr(0, dot));
    const std::string parameter = text.substr(dot + 1, equals - dot - 1);
    std::string value = text.substr(equals + 1);
    std::optional<pre::Scope> scope;
    if (const std::size_t at = value.find('@'); at != std::string::npos) {
        scope = scope_argument("--set", process, std::string_view(value).substr(at + 1));
        value.erase(at);
    }
    pre::ProcessSettings& process_settings = settings.of(process);
    // Checked on a copy of the values for all, so that a value that does not fit changes nothing.
    ParameterSet checked = process_settings.all;
    try {
        checked.set_from_text(parameter, value);
    } catch (const ParameterError& error) {
        throw UsageError("--set " + std::string(pre::process_identifier(process)) + "." +
                         error.what());
    }
    if (scope) {
        process_settings.own_settings(*scope).values[parameter] = checked.to_text(parameter);
    } else {
        process_settings.all = std::move(checked);
    }
}

/// --on and --off <process>[@<scope>].
void switch_process(pre::Settings& settings, std::string_view option, const std::string& text,
                    bool on) {
    const std::size_t at = text.find('@');
    const pre::ProcessId process = process_argument(option, std::string_view(text).substr(0, at));
    if (at == std::string::npos) {
        settings.of(process).on = on;
    } else {
        settings.of(process)
            .own_settings(scope_argument(option, process, std::string_view(text).substr(at + 1)))
            .on = on;
    }
}

std::size_t whole_number(std::string_view option, const std::string& text) {
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc() || end != text.data() + text.size()) {
        throw UsageError(std::string(option) + " takes a whole number, 0 or more; got '" + text +
                         "'");
    }
    return value;
}

/// --leave-out and --take-back: the lights left out by hand, as a review of the lights does, and
/// those taken back, by their paths as the arrangement holds them.
void leave_out_by_hand(pre::Arrangement& arrangement, const Options& options) {
    for (const auto& [option, value] : options.values) {
        if (option != "--leave-out" && option != "--take-back") {
            continue;
        }
        const std::string light = arrangement_path(path_from_argument(value));
        const bool known =
            std::any_of(arrangement.frames.begin(), arrangement.frames.end(),
                        [&](const pre::ArrangedFrame& frame) { return frame.path == light; });
        if (option == "--take-back") {
            arrangement.left_out.erase(light);
        } else if (known) {
            arrangement.left_out.insert(light);
        } else {
            throw UsageError("--leave-out: '" + value + "' is no frame of the arrangement");
        }
    }
}

/// The arrangement of the command line: the file's, or a new one, with the options applied; or
/// that of the last run into the folder of --resume.
pre::Arrangement arrangement_of(const Options& options) {
    if (const auto folder = options.value("--resume")) {
        std::vector<std::string> remarks;
        pre::Arrangement resumed = pre::resumed_arrangement(path_from_argument(*folder), &remarks);
        for (const std::string& remark : remarks) {
            std::cerr << "starbench-cli: warning: " << *folder << ": " << remark << '\n';
        }
        leave_out_by_hand(resumed, options);
        return resumed;
    }
    pre::Arrangement arrangement;
    if (options.arrangement) {
        std::vector<std::string> remarks;
        arrangement = pre::read_arrangement(path_from_argument(*options.arrangement), &remarks);
        for (const std::string& remark : remarks) {
            std::cerr << "starbench-cli: warning: " << *options.arrangement << ": " << remark
                      << '\n';
        }
    }
    if (const auto preset = options.value("--preset")) {
        const auto found = pre::preset_from_identifier(*preset);
        if (!found) {
            throw UsageError("unknown value '" + *preset +
                             "' of --preset (use quick, balanced or thorough)");
        }
        pre::apply_preset(arrangement.settings, *found);
    }
    std::set<std::string> known;
    for (const pre::ArrangedFrame& frame : arrangement.frames) {
        known.insert(frame.path);
    }
    for (const auto& [option, value] : options.values) {
        std::optional<pre::FrameKind> kind;
        if (option == "--bias") {
            kind = pre::FrameKind::bias;
        } else if (option == "--darks") {
            kind = pre::FrameKind::dark;
        } else if (option == "--flats") {
            kind = pre::FrameKind::flat;
        } else if (option == "--lights") {
            kind = pre::FrameKind::light;
        } else if (option != "--frames") {
            continue;
        }
        for (std::string& file : frame_files(value)) {
            if (known.insert(file).second) {
                arrangement.frames.push_back(pre::ArrangedFrame{std::move(file), kind, {}});
            } else if (kind) {
                // A file given again with its kind takes that kind.
                for (pre::ArrangedFrame& frame : arrangement.frames) {
                    if (frame.path == file) {
                        frame.kind = kind;
                    }
                }
            }
        }
    }
    if (const auto output = options.value("--output")) {
        arrangement.output_folder =
            pre::output_folder_text(arrangement_path(path_from_argument(*output)));
    }
    if (options.flag("--compare-content")) {
        arrangement.run.compare_content = true;
    }
    if (const auto existing = options.value("--existing")) {
        const auto found = existing_results_from_identifier(*existing);
        if (!found) {
            throw UsageError("unknown value '" + *existing +
                             "' of --existing (use fail, replace or skip)");
        }
        arrangement.run.existing = *found;
    }
    if (const auto intermediate = options.value("--intermediate")) {
        if (*intermediate == "remove") {
            arrangement.run.intermediates = pre::Intermediates::remove;
        } else if (*intermediate == "keep-calibrated") {
            arrangement.run.intermediates = pre::Intermediates::keep_calibrated;
        } else if (*intermediate == "keep-all") {
            arrangement.run.intermediates = pre::Intermediates::keep_all;
        } else {
            throw UsageError("unknown value '" + *intermediate +
                             "' of --intermediate (use remove, keep-calibrated or keep-all)");
        }
    }
    if (const auto format = options.value("--format")) {
        if (*format == "input") {
            arrangement.run.format.reset();
        } else if (*format == "fits") {
            arrangement.run.format = FileFormat::fits;
        } else if (*format == "xisf") {
            arrangement.run.format = FileFormat::xisf;
        } else {
            throw UsageError("unknown value '" + *format +
                             "' of --format (use input, fits or xisf)");
        }
    }
    if (const auto memory = options.value("--memory")) {
        constexpr std::size_t mebibyte = std::size_t{1} << 20U;
        const std::size_t mebibytes = whole_number("--memory", *memory);
        if (mebibytes < pre::smallest_memory_mib || mebibytes > pre::largest_memory_mib) {
            throw UsageError("--memory takes a number of MiB from " +
                             std::to_string(pre::smallest_memory_mib) + " to " +
                             std::to_string(pre::largest_memory_mib) + "; got '" + *memory + "'");
        }
        arrangement.run.memory_budget = mebibytes * mebibyte;
    }
    for (const auto& [option, value] : options.values) {
        if (option == "--on" || option == "--off") {
            switch_process(arrangement.settings, option, value, option == "--on");
        }
    }
    for (const auto& [option, value] : options.values) {
        if (option == "--set") {
            set_value(arrangement.settings, value);
        }
    }
    leave_out_by_hand(arrangement, options);
    return arrangement;
}

/// The plan of the arrangement with the findings that need the file system.
pre::Plan plan_of(const pre::Arrangement& arrangement) {
    pre::Plan plan = pre::make_plan(arrangement, pre::read_frames(arrangement));
    for (pre::Finding& finding : pre::system_findings(plan)) {
        plan.findings.push_back(std::move(finding));
    }
    return plan;
}

std::size_t problems_of(const pre::Plan& plan) {
    return static_cast<std::size_t>(
        std::count_if(plan.findings.begin(), plan.findings.end(), [](const pre::Finding& finding) {
            return finding.severity == pre::Severity::problem;
        }));
}

/// The keys of the scopes of own settings: the groups, targets and stacks of the plan.
std::string scopes_text(const pre::Plan& plan) {
    std::string text = "\nScopes of own settings (--set and --on/--off with @<scope>):\n";
    text += "  kind:bias, kind:dark, kind:flat (masters)\n";
    for (const pre::Group& group : plan.groups) {
        text += "  group:" + group.key + "\n";
    }
    for (const pre::Target& target : plan.targets) {
        text += "  target:" + target.key + "  (" + target.name + ")\n";
    }
    for (const pre::PlannedStack& stack : plan.stacks) {
        text += "  stack:" + stack.stack.key + "  (" + stack.title + ")\n";
    }
    return text;
}

void write_text_file(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    if (!file) {
        throw std::runtime_error(path_text(path) + ": cannot be written");
    }
}

/// Shows the run on the error stream: the lines of its log as they come (each step's start and
/// end with what it did), and on a terminal the step that runs and how far it is on a line that
/// is rewritten. Nothing with quiet.
class ProgressLines final : public pre::RunObserver {
  public:
    ProgressLines(const pre::Plan& plan, bool quiet)
        : plan_(plan), quiet_(quiet), terminal_(error_stream_is_terminal()) {}

    void step_started(std::size_t /*step*/) override { shown_ = -1; }

    void progress(std::size_t step, double fraction) override {
        if (quiet_ || !terminal_) {
            return;
        }
        const int percent = static_cast<int>(std::floor(std::clamp(fraction, 0.0, 1.0) * 100.0));
        if (percent != shown_) {
            std::cerr << '\r' << "[" << step + 1 << "/" << plan_.steps.size() << "] "
                      << plan_.steps[step].title << ": " << percent << '%' << std::flush;
            shown_ = percent;
            open_line_ = true;
        }
    }

    void step_finished(std::size_t /*step*/, const pre::StepReport& /*report*/) override {
        end_line();
    }

    void note(const std::string& line, pre::NoteLevel /*level*/) override {
        if (!quiet_) {
            end_line();
            std::cerr << line << '\n';
        }
    }

    /// Ends the rewritten line, so that what follows starts on a line of its own.
    void end_line() {
        if (open_line_) {
            std::cerr << '\n';
            open_line_ = false;
        }
    }

  private:
    const pre::Plan& plan_;
    bool quiet_;
    bool terminal_;
    int shown_ = -1;
    bool open_line_ = false;
};

int run(const Options& options) {
    if (const auto process = options.value("--parameters")) {
        if (options.values.size() != 1 || !options.flags.empty() || options.arrangement) {
            throw UsageError("--parameters takes no other arguments");
        }
        const pre::ProcessId id = process_argument("--parameters", *process);
        const ProcessDeclaration& declaration = pre::process_declaration(id);
        std::cout << declaration.label << " (" << declaration.identifier << ")\n\n"
                  << declaration.summary << '\n';
        write_parameters(std::cout, declaration);
        return EXIT_SUCCESS;
    }
    if (!options.arrangement && options.values.empty()) {
        throw UsageError("give an arrangement file, the frames (--frames) and the output "
                         "folder (--output), or the output folder of a run to resume (--resume)");
    }
    if (options.value("--resume")) {
        if (options.arrangement) {
            throw UsageError("--resume runs the arrangement of the last run again; it takes no "
                             "arrangement file");
        }
        for (const auto& [option, value] : options.values) {
            if (listed(option, arranging_options) || option == "--write") {
                throw UsageError("--resume runs the arrangement of the last run again; it takes "
                                 "no " +
                                 option);
            }
        }
        for (const std::string& flag : options.flags) {
            if (listed(flag, arranging_options)) {
                throw UsageError("--resume runs the arrangement of the last run again; it takes "
                                 "no " +
                                 flag);
            }
        }
    }
    const bool check = options.flag("--check");
    const bool plan_only = options.flag("--plan");
    const bool json = options.flag("--json");
    if (check && plan_only) {
        throw UsageError("--check and --plan go one at a time");
    }
    const auto write = options.value("--write");
    if ((check || plan_only || write) && options.value("--report")) {
        throw UsageError("--report belongs to a run, not to --check, --plan or --write");
    }
    unsigned threads = 0;
    if (const auto text = options.value("--threads")) {
        const std::size_t count = whole_number("--threads", *text);
        if (count > std::numeric_limits<unsigned>::max()) {
            throw UsageError("--threads takes a number of threads, 0 for one per processor core");
        }
        threads = static_cast<unsigned>(count);
    }
    // The device is opened at once for a run, so that a missing device is said before the frames
    // are read.
    std::optional<GpuDevice> device;
    if (const auto text = options.value("--device")) {
        if (!check && !plan_only && !write) {
            device = device_option(*text);
        } else if (*text != "cpu" && *text != "gpu" &&
                   (!text->starts_with("gpu:") || text->size() == 4 ||
                    text->find_first_not_of("0123456789", 4) != std::string::npos)) {
            throw UsageError("unknown device '" + *text + "' (use cpu, gpu or gpu:<index>)");
        }
    }

    const pre::Arrangement arrangement = arrangement_of(options);
    if (write) {
        pre::write_arrangement(arrangement, path_from_argument(*write));
        if (!check && !plan_only) {
            std::cout << "Wrote the arrangement of " << arrangement.frames.size() << " frame(s) to "
                      << *write << '\n';
            return EXIT_SUCCESS;
        }
    }
    pre::Plan plan = plan_of(arrangement);
    const std::size_t problems = problems_of(plan);
    if (check || plan_only) {
        if (json) {
            std::cout << (check ? pre::findings_json(plan) : pre::report_json(plan, {})) << '\n';
        } else {
            if (check) {
                std::cout << "Preprocessing into " << path_text(plan.output_folder) << '\n'
                          << "Room on disk: " << pre::bytes_text(plan.peak_bytes)
                          << " at the peak, " << pre::bytes_text(plan.final_bytes)
                          << " at the end\n";
                const std::string findings = pre::findings_text(plan.findings);
                std::cout << (findings.empty() ? "No problems, warnings or notes.\n" : findings);
            } else {
                std::cout << pre::report_text(plan, {}) << scopes_text(plan) << '\n';
            }
            if (problems == 0) {
                std::cout << "The arrangement can run: " << plan.steps.size() << " steps.\n";
            } else {
                std::cout << problems << (problems == 1 ? " problem keeps" : " problems keep")
                          << " the run from starting.\n";
            }
        }
        return problems == 0 ? EXIT_SUCCESS : exit_not_started;
    }
    if (problems > 0) {
        std::cerr << pre::findings_text(plan.findings);
        std::cerr << "starbench-cli: " << problems
                  << (problems == 1 ? " problem keeps" : " problems keep")
                  << " the run from starting\n";
        return exit_not_started;
    }

    ExecutionContext context;
    context.cancel = interruption_flag();
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    // The star catalogue of the plate solving, as 'solve' opens it, where the plan solves.
    std::unique_ptr<StarCatalogue> catalogue;
    if (std::any_of(plan.steps.begin(), plan.steps.end(), [](const pre::Step& step) {
            return step.kind == pre::StepKind::plate_solve;
        })) {
        catalogue =
            command_line_catalogue(options.value("--local"), options.value("--cache"),
                                   options.flag("--offline"), options.value("--bulk-limit"));
    }
    ProgressLines lines(plan, options.flag("--quiet"));
    const pre::RunReport report = pre::run_plan(plan, context, &lines, catalogue.get());
    lines.end_line();
    const std::string text =
        json ? pre::run_report_json(plan, report) : pre::run_report_text(plan, report);
    std::cout << text << (json ? "\n" : "");
    if (const auto file = options.value("--report")) {
        const fs::path path = path_from_argument(*file);
        write_text_file(path, path.extension() == ".json" ? pre::run_report_json(plan, report)
                                                          : pre::run_report_text(plan, report));
    }
    if (report.cancelled) {
        std::cerr << "starbench-cli: the run was cancelled\n";
        return exit_cancelled;
    }
    if (!report.record_error.empty()) {
        std::cerr << "starbench-cli: " << report.record_error << "\n";
        return exit_with_failures;
    }
    const bool all_done =
        std::all_of(report.steps.begin(), report.steps.end(),
                    [](const pre::StepReport& step) { return step.state == pre::StepState::done; });
    if (!all_done) {
        std::cerr << "starbench-cli: the run ended, but not every step was done\n";
        return exit_with_failures;
    }
    return EXIT_SUCCESS;
}

} // namespace

int run_preprocess(std::span<const std::string> arguments) {
    bool help = false;
    const Options options = parse(arguments, help);
    if (help) {
        print_command_usage(std::cout, "preprocess");
        return EXIT_SUCCESS;
    }
    // Errors of files (an arrangement that cannot be read or written, a frame that is missing)
    // reach the command line's handler: exit code 1.
    return run(options);
}

} // namespace starbench::cli
