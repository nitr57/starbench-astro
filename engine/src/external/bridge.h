// SPDX-License-Identifier: GPL-3.0-or-later

// The common part of the bridges: processes whose work an external program does.
//
// A bridge's compute writes the input into a new exchange folder (exchange.h), runs the program
// there (subprocess.h) with the arguments the bridge builds, follows its output for progress and
// messages, and reads the result back and checks it. Every failure becomes a ProcessError that
// names the program and says what happened, cancellation becomes ProcessCancelled, and the
// folder is removed in every case. The input image is never changed: the result is a new image,
// which Process::apply moves into place only when it is complete. A bridge whose program takes
// samples from 0 to 1 only (ExchangeInput::limit_to_unit_range) limits the input to that range;
// once the run has given its result, what was limited is reported as a caution and as findings
// (starbench/sample_range.h), counted while the input was written.
//
// A run that uses the graphics card (uses_graphics_card) first waits for its turn
// (graphics_turn.h), so that such runs go one at a time, and a failure for want of graphics
// memory says so in plain words with what to try (graphics_memory_advice).

#pragma once

#include "external/exchange.h"
#include "external/subprocess.h"

#include <starbench/external_tools.h>
#include <starbench/process.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::detail {

/// What the program says while it runs, as a bridge reads it.
struct ToolRunState {
    /// The fraction of the work done that the program reported last, from 0 to 1, if it
    /// reported any.
    std::optional<double> progress;
    /// An error message the program reported in a form meant for machines, such as a JSON
    /// error event; preferred over its last lines in the error message of the bridge.
    std::string error;
    /// Files the program reported as written, in the order it reported them.
    std::vector<std::filesystem::path> written;
    /// What the message of a failure says after its own words: the program's error or its last
    /// lines, as a sentence; empty while the program runs and where it said nothing.
    std::string last_words;
    /// A note for the log once the result has been read and checked.
    std::string message;
};

/// What a bridge asks the program to do.
struct ToolRun {
    /// Arguments after the program's name.
    std::vector<std::string> arguments;
    /// The working directory; empty for the exchange folder.
    std::filesystem::path working_directory;
    /// Text files to write into the exchange folder before the program runs (name, content),
    /// such as a script.
    std::vector<std::pair<std::string, std::string>> files;
};

class Bridge : public Process {
  public:
    /// Where a run with these parameters runs its model (tool_device).
    [[nodiscard]] ExternalToolDevice device_of_run(const ParameterSet& parameters) const {
        return tool_device(parameters);
    }

  protected:
    /// The declaration must name the tool (external_tool); the bridge makes it not repeatable.
    explicit Bridge(ProcessDeclaration declaration);

    /// Unavailable while the tool's program is not found.
    [[nodiscard]] std::optional<std::string> check_available() const override;

    /// Accepts images with 1 or 3 channels, the ones external programs read; a bridge that has
    /// further conditions checks them after calling this.
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override;

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const final;

    /// The name of the program in messages, such as "GraXpert".
    [[nodiscard]] const std::string& tool_name() const;

    /// How the input is written.
    [[nodiscard]] virtual ExchangeInput input_form(const ParameterSet& parameters) const;

    /// The arguments for a run. input is the file the input is written to; the program writes
    /// its result into the folder.
    [[nodiscard]] virtual ToolRun prepare(const ParameterSet& parameters,
                                          const std::filesystem::path& input,
                                          const ExchangeFolder& folder) const = 0;

    /// Adjust options to the capabilities of the exact executable selected for this run.
    virtual void configure_request(const ParameterSet&, SubprocessRequest&, ToolRunState&,
                                   const ExecutionContext&) const {}

    /// Reads one line of the program's output. The default does nothing with it.
    virtual void read_line(OutputStream stream, std::string_view line, ToolRunState& state) const;

    /// The file of the result once the program has ended successfully. Throws ProcessError if
    /// the program's output names no result.
    [[nodiscard]] virtual std::filesystem::path result_file(const ParameterSet& parameters,
                                                            const ExchangeFolder& folder,
                                                            const ToolRunState& state) const = 0;

    /// An extra condition beyond the exit code: some programs report a failure only in their
    /// output. Returns the message, or nothing. The default accepts every run that exited with
    /// code 0.
    [[nodiscard]] virtual std::optional<std::string>
    failure_in_output(const SubprocessResult& result, const ToolRunState& state) const;

    /// A message for a known exit code, such as "not licensed"; nothing for the generic
    /// message.
    [[nodiscard]] virtual std::optional<std::string> exit_code_message(int exit_code) const;

    /// What the user can try after the program failed (a non-zero exit code or a signal), as a
    /// sentence that follows the program's own words; empty for none, the default.
    [[nodiscard]] virtual std::string failure_advice(const ParameterSet& parameters,
                                                     const ToolRunState& state) const;

    /// Where a run with these parameters runs its model (external_tools.h). The default: the
    /// processor.
    [[nodiscard]] virtual ExternalToolDevice tool_device(const ParameterSet& parameters) const;

    /// Whether a run with these parameters may use the graphics card (any device but the
    /// processor), so that it waits for the runs of such tools before it (graphics_turn.h).
    [[nodiscard]] bool uses_graphics_card(const ParameterSet& parameters) const {
        return tool_device(parameters) != ExternalToolDevice::processor;
    }

    /// What the user can try when a run that uses the graphics card ran out of its memory, as a
    /// sentence. The default: close other programs that use the graphics card.
    [[nodiscard]] virtual std::string graphics_memory_advice(const ParameterSet& parameters) const;
};

/// Whether a program's words say that it ran out of memory on the graphics card or in the
/// runtime of its model (such as "Failed to allocate memory", "out of memory").
[[nodiscard]] bool says_out_of_memory(std::string_view text);

/// The last meaningful lines of a program's output, for an error message: the last lines of
/// standard error, or of standard output if that is empty, at most three and 600 bytes.
[[nodiscard]] std::string last_messages(const SubprocessResult& result);

/// A real number as a program argument: the fewest digits that give it back, in the C locale.
[[nodiscard]] std::string argument_text(double value);

/// A path as a program argument, in UTF-8.
[[nodiscard]] std::string path_argument(const std::filesystem::path& path);

} // namespace starbench::detail
