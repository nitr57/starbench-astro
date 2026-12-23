// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/bridge.h"

#include "external/graphics_turn.h"
#include "external/tool_registry.h"
#include "process/sample_range_text.h"
#include "text/number_text.h"

#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

namespace starbench::detail {

namespace {

ProcessDeclaration not_repeatable(ProcessDeclaration declaration) {
    declaration.repeatable = false;
    return declaration;
}

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == text.npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t");
    return std::string(text.substr(first, last - first + 1));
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

} // namespace

std::string last_messages(const SubprocessResult& result) {
    constexpr std::size_t most_lines = 3;
    constexpr std::size_t most_bytes = 600;
    const auto collect = [&](const std::vector<std::string>& lines) {
        std::vector<std::string> kept;
        for (auto line = lines.rbegin(); line != lines.rend() && kept.size() < most_lines; ++line) {
            std::string text = trimmed(*line);
            if (!text.empty()) {
                kept.push_back(std::move(text));
            }
        }
        std::reverse(kept.begin(), kept.end());
        return kept;
    };
    std::vector<std::string> kept = collect(result.error_lines);
    if (kept.empty()) {
        kept = collect(result.output_lines);
    }
    std::string text;
    for (const std::string& line : kept) {
        if (!text.empty()) {
            text += " | ";
        }
        text += line;
    }
    if (text.size() > most_bytes) {
        text = "..." + text.substr(text.size() - most_bytes);
    }
    return text;
}

std::string argument_text(double value) { return shortest_real_text(value); }

std::string path_argument(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

Bridge::Bridge(ProcessDeclaration declaration) : Process(not_repeatable(std::move(declaration))) {}

const std::string& Bridge::tool_name() const {
    return tool_description(declaration().external_tool).name;
}

std::optional<std::string> Bridge::check_available() const {
    ExternalToolStatus status = external_tool_status(declaration().external_tool);
    if (!status.found) {
        return status.problem;
    }
    return licence_problem(declaration().external_tool, LicenceCheck::preview);
}

std::optional<std::string> Bridge::check_size(const ParameterSet& /*parameters*/,
                                              const ImageSize& size) const {
    if (size.channels != 1 && size.channels != 3) {
        return tool_name() + " takes images with 1 or 3 channels; this image has " +
               std::to_string(size.channels) + ".";
    }
    return std::nullopt;
}

ExchangeInput Bridge::input_form(const ParameterSet& /*parameters*/) const { return {}; }

void Bridge::read_line(OutputStream /*stream*/, std::string_view /*line*/,
                       ToolRunState& /*state*/) const {}

std::optional<std::string> Bridge::failure_in_output(const SubprocessResult& /*result*/,
                                                     const ToolRunState& /*state*/) const {
    return std::nullopt;
}

std::optional<std::string> Bridge::exit_code_message(int /*exit_code*/) const {
    return std::nullopt;
}

std::string Bridge::failure_advice(const ParameterSet& /*parameters*/,
                                   const ToolRunState& /*state*/) const {
    return {};
}

ExternalToolDevice Bridge::tool_device(const ParameterSet& /*parameters*/) const {
    return ExternalToolDevice::processor;
}

std::string Bridge::graphics_memory_advice(const ParameterSet& /*parameters*/) const {
    return "Close other programs that use the graphics card and try again.";
}

bool says_out_of_memory(std::string_view text) {
    std::string lower(text);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    // The words of the usual runtimes: ONNX Runtime ("Failed to allocate memory for requested
    // buffer"), CUDA (CUDA_ERROR_OUT_OF_MEMORY, cudaErrorMemoryAllocation), TensorFlow
    // ("ResourceExhaustedError: OOM when allocating tensor"), Vulkan
    // (VK_ERROR_OUT_OF_DEVICE_MEMORY) and plain "out of memory". Words that name an exhausted
    // resource without memory (a disk quota, open files) are not among them.
    constexpr std::string_view signs[] = {
        "failed to allocate memory", "out of memory",         "out_of_memory",
        "out_of_device_memory",      "memoryallocation",      "oom when allocating",
        "out of device memory",      "cannot allocate memory"};
    return std::any_of(std::begin(signs), std::end(signs),
                       [&](std::string_view sign) { return lower.find(sign) != lower.npos; });
}

Image Bridge::compute(const Image& input, const ParameterSet& parameters,
                      const ExecutionContext& context) const {
    const std::string& name = tool_name();
    const ExternalToolStatus status = external_tool_status(declaration().external_tool);
    if (!status.found) {
        throw ProcessError(status.problem);
    }
    // apply checked this already; the program may have changed since, with another agreement.
    if (auto problem = licence_problem(declaration().external_tool)) {
        throw ProcessError(std::move(*problem));
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // One run on the graphics card at a time: two models in its memory at once let the second
    // fail. The turn is held until the program has ended.
    const bool graphics = uses_graphics_card(parameters);
    std::optional<GraphicsTurn> turn;
    ExternalToolStatus ready = status;
    if (graphics) {
        turn.emplace(ExecutionWait{declaration().identifier, context.target_name}, context);
        // The wait may have been long: the program and the acceptance of its licence are
        // looked at again, so that a withdrawn acceptance holds for a run that waited. The
        // program is found once: the one whose agreement was accepted is the one that runs.
        const ExternalToolLicence licence = external_tool_licence(declaration().external_tool);
        if (licence.state == LicenceState::not_needed) {
            ready = external_tool_status(declaration().external_tool);
            if (!ready.found) {
                throw ProcessError(ready.problem);
            }
        } else if (licence.agreement.program.empty()) {
            throw ProcessError(licence.agreement.problem);
        } else if (licence.state != LicenceState::accepted) {
            throw ProcessError(licence.problem);
        } else {
            ready.program = licence.agreement.program;
        }
    }

    // The folder and everything in it are removed when this function ends, in every way.
    const ExchangeFolder folder(declaration().external_tool);
    const std::filesystem::path input_file = folder.file("input.fits");
    const SampleRangeCount limited =
        write_exchange_input(input, input_file, input_form(parameters), name);
    const ToolRun run = prepare(parameters, input_file, folder);
    for (const auto& [file_name, content] : run.files) {
        std::ofstream file(folder.file(file_name), std::ios::binary);
        file << content;
        file.close();
        if (!file) {
            throw ProcessError("The files for " + name + " could not be written into " +
                               path_argument(folder.path()) + ".");
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    ToolRunState state;
    double reported = 0.0;
    SubprocessRequest request;
    request.program = ready.program;
    request.arguments = run.arguments;
    request.working_directory =
        run.working_directory.empty() ? folder.path() : run.working_directory;
    const double limit = external_time_limit();
    // Limits beyond a year are taken as a year, which keeps the milliseconds in range.
    request.time_limit =
        std::chrono::milliseconds(std::llround(std::min(limit, 365.0 * 86400.0) * 1000.0));
    request.cancel = context.cancel;
    request.on_line = [&](OutputStream stream, std::string_view line) {
        read_line(stream, line, state);
        // Progress stays below 1: the report of 1 comes from apply, once the result is in place.
        if (state.progress) {
            const double fraction = std::clamp(*state.progress, 0.0, 1.0) * 0.99;
            if (fraction > reported) {
                reported = fraction;
                context.report_progress(fraction);
            }
        }
    };

    // Reports the progress so far again while the program is quiet, so that a caller who looks
    // at its own signals at progress reports (Python's Ctrl-C) can cancel at any time.
    request.on_tick = [&] { context.report_progress(reported); };

    SubprocessResult result;
    try {
        configure_request(parameters, request, state, context);
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        result = run_subprocess(request);
    } catch (const SubprocessError& error) {
        throw ProcessError(std::string(error.what()) + ". The image is unchanged.");
    }
    // The next run may start while this one reads its result.
    turn.reset();
    const std::string messages = last_messages(result);
    std::string output_text =
        state.error.empty() ? (messages.empty() ? std::string() : " Its last output: " + messages)
                            : " " + name + " says: " + state.error;
    if (!output_text.empty() &&
        std::string_view(".!?:").find(output_text.back()) == std::string_view::npos) {
        output_text += '.';
    }
    // A run that failed for want of graphics memory says so first, in plain words, with what
    // to try instead of the general advice.
    const auto out_of_graphics_memory = [&] {
        if (!graphics) {
            return false;
        }
        if (says_out_of_memory(state.error)) {
            return true;
        }
        const auto said = [](const std::vector<std::string>& lines) {
            return std::any_of(lines.begin(), lines.end(), says_out_of_memory);
        };
        return said(result.error_lines) || said(result.output_lines);
    };
    const auto advice = [&] {
        const std::string text = failure_advice(parameters, state);
        return text.empty() ? text : " " + text;
    };
    const auto fail = [&](const std::string& text) {
        if (out_of_graphics_memory()) {
            throw ProcessError(name +
                               " ran out of graphics memory: the memory of the graphics "
                               "card did not suffice for this image. " +
                               graphics_memory_advice(parameters) + output_text +
                               " The image is unchanged.");
        }
        throw ProcessError(text);
    };
    switch (result.end) {
    case SubprocessEnd::cancelled:
        throw ProcessCancelled();
    case SubprocessEnd::time_limit:
        throw ProcessError(name + " did not finish within the time limit of " +
                           duration_text(limit) +
                           " and was stopped; the image is unchanged. The limit is set in the "
                           "settings of the program (External Tools), with "
                           "--external-time-limit on the command line, or with "
                           "starbench.set_external_time_limit in Python.");
    case SubprocessEnd::signalled:
        fail(name + " ended abnormally (signal " + std::to_string(result.signal) + ")." +
             output_text + advice() + " The image is unchanged.");
        break;
    case SubprocessEnd::exited:
        if (result.exit_code != 0) {
            const auto known = exit_code_message(result.exit_code);
            fail((known ? *known
                        : name + " failed (exit code " + std::to_string(result.exit_code) + ").") +
                 output_text + advice() + " The image is unchanged.");
        }
        break;
    }
    if (const auto failure = failure_in_output(result, state)) {
        fail(*failure + output_text + " The image is unchanged.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    state.last_words = output_text.empty() ? std::string() : output_text.substr(1);
    Image output;
    try {
        output = read_exchange_result(result_file(parameters, folder, state), input, name,
                                      state.last_words);
    } catch (const ProcessError& error) {
        // A program that ended without a result after it said that the memory ran out (some
        // end with exit code 0 then).
        fail(error.what());
        throw;
    }
    if (!state.message.empty()) {
        context.report_message(state.message);
    }
    // What the limiting to 0 to 1 changed, once the run has given its result.
    report_limited_range(source_declaration().label, name, limited, context);
    report_lost_values(source_declaration().label, name, input, output, context);
    return output;
}

} // namespace starbench::detail

namespace starbench {

std::optional<ExternalToolDevice> external_tool_device(const Process& process,
                                                       const ParameterSet& parameters) {
    if (const auto* bridge = dynamic_cast<const detail::Bridge*>(&process)) {
        return bridge->device_of_run(parameters);
    }
    return std::nullopt;
}

} // namespace starbench
