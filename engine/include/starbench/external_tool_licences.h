// SPDX-License-Identifier: GPL-3.0-or-later

// Licence agreements of external tools that the user must accept before Starbench runs them.
//
// The licence of some tools (ExternalToolDescription::needs_licence_acceptance, set for StarNet2
// and DeepSNR) allows another program to run them only if that program shows the user the full
// agreement and obtains the user's acceptance first; revised terms must be accepted again.
// Starbench never contains or copies such an agreement: it reads the one that came with the
// user's copy of the tool (external_tool_agreement).
//
// An acceptance is recorded per tool with a fingerprint of the agreement's text, so that revised
// terms ask again, and the date. Where acceptances are kept is the caller's choice, set with
// set_licence_acceptance: the command line, Python and the graphical program all use a
// FileLicenceAcceptanceStore on default_licence_acceptance_file(), so that an acceptance given in
// one of them holds in the others; tests use a store of their own. Without a store nothing is
// accepted, and a bridge of such a tool refuses to run (Process::unavailable_reason) and its
// version probe does not run either, with a message that says how to accept where the caller is.
//
// Threads. Every function may be called from any thread; a store must be safe to use from
// several threads.

#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// A store of acceptances cannot be read or written. The message names the file and the reason.
class LicenceStoreError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// The user's acceptance of the licence agreement of a tool.
struct LicenceAcceptance {
    /// The identifier of the tool, such as "starnet".
    std::string tool;
    /// The fingerprint of the agreement as it was accepted (ExternalToolAgreement::fingerprint).
    std::string fingerprint;
    /// The day of the acceptance, YYYY-MM-DD in UTC.
    std::string date;
    /// The file of the agreement that was accepted; empty when none was found.
    std::filesystem::path agreement;

    friend bool operator==(const LicenceAcceptance&, const LicenceAcceptance&) = default;
};

/// Where acceptances are kept.
class LicenceAcceptanceStore {
  public:
    LicenceAcceptanceStore() = default;
    LicenceAcceptanceStore(const LicenceAcceptanceStore&) = delete;
    LicenceAcceptanceStore& operator=(const LicenceAcceptanceStore&) = delete;
    LicenceAcceptanceStore(LicenceAcceptanceStore&&) = delete;
    LicenceAcceptanceStore& operator=(LicenceAcceptanceStore&&) = delete;
    virtual ~LicenceAcceptanceStore() = default;

    /// The acceptance recorded for a tool, if any. Throws LicenceStoreError.
    [[nodiscard]] virtual std::optional<LicenceAcceptance> find(std::string_view tool) const = 0;
    /// Records an acceptance in place of the tool's earlier one. Throws LicenceStoreError.
    virtual void record(const LicenceAcceptance& acceptance) = 0;
    /// Removes the tool's acceptance, if there is one. Throws LicenceStoreError.
    virtual void withdraw(std::string_view tool) = 0;
};

/// Acceptances in memory, for tests and for callers that keep them elsewhere.
class MemoryLicenceAcceptanceStore final : public LicenceAcceptanceStore {
  public:
    MemoryLicenceAcceptanceStore();
    ~MemoryLicenceAcceptanceStore() override;

    [[nodiscard]] std::optional<LicenceAcceptance> find(std::string_view tool) const override;
    void record(const LicenceAcceptance& acceptance) override;
    void withdraw(std::string_view tool) override;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

/// Acceptances in a JSON file, read at every question so that changes by other programs count at
/// once, and replaced as a whole at every change. A file that does not exist holds none; its
/// folder is made when the first acceptance is recorded.
class FileLicenceAcceptanceStore final : public LicenceAcceptanceStore {
  public:
    explicit FileLicenceAcceptanceStore(std::filesystem::path file);
    ~FileLicenceAcceptanceStore() override;

    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }

    [[nodiscard]] std::optional<LicenceAcceptance> find(std::string_view tool) const override;
    void record(const LicenceAcceptance& acceptance) override;
    void withdraw(std::string_view tool) override;

  private:
    std::filesystem::path file_;
};

/// The file of acceptances that the command line, Python and the graphical program share:
/// "licence-acceptances.json" in the user's data folder of Starbench, which also holds the
/// imported spectral curves (Qt's AppDataLocation for the organisation and application
/// "Starbench": $XDG_DATA_HOME/Starbench/Starbench or ~/.local/share/Starbench/Starbench on
/// Linux, ~/Library/Application Support/Starbench/Starbench on macOS,
/// %APPDATA%\Starbench\Starbench on Windows). Empty if there is no home folder. Asking for it
/// never creates anything.
[[nodiscard]] std::filesystem::path default_licence_acceptance_file();

/// Where acceptances are kept and how the user gives one, as the caller sets them.
struct LicenceAcceptanceSettings {
    /// The store; none means that nothing is accepted and nothing can be recorded.
    std::shared_ptr<LicenceAcceptanceStore> store;
    /// What the user does to read and accept an agreement where the engine runs, one or two
    /// sentences in which "{tool}" stands for the tool's identifier and "{name}" for its name.
    /// Empty for a sentence that names the graphical program, the command line and Python.
    std::string how_to_accept;
};

/// Sets the store and the advice of the questions that follow; replaces the earlier settings.
void set_licence_acceptance(LicenceAcceptanceSettings settings);
[[nodiscard]] LicenceAcceptanceSettings licence_acceptance();

/// The licence agreement of a tool as it is on this computer.
struct ExternalToolAgreement {
    std::string identifier;
    /// The program found for the tool (external_tool_status); empty if none was found, and then
    /// nothing below is known.
    std::filesystem::path program;
    /// The file of the agreement; empty if none was found.
    std::filesystem::path file;
    /// A file in a shared folder. Only a hint until the user explicitly selects it.
    std::filesystem::path suggestion;
    /// The folders in which it was looked for, in order.
    std::vector<std::filesystem::path> searched;
    /// The text of the file, in UTF-8 as the file holds it, with its line ends made '\n' and a
    /// byte order mark removed; empty without a file.
    std::string text;
    /// SHA-256 of the terms. A manually selected file also binds the program's hash.
    /// Empty if the agreement could not be read.
    std::string fingerprint;
    /// Why the agreement or the program could not be read, if one could not; else empty.
    std::string problem;
};

/// Where a tool's acceptance stands.
enum class LicenceState {
    not_needed,    ///< The tool needs no acceptance.
    no_program,    ///< Its program is not found, so there is no agreement to accept yet.
    accepted,      ///< Accepted, with the agreement as it is now.
    not_accepted,  ///< No acceptance is recorded (or the store cannot be read).
    terms_changed, ///< An acceptance is recorded, for an agreement other than the current one.
};

/// What is known about a tool's licence acceptance.
struct ExternalToolLicence {
    std::string identifier;
    LicenceState state = LicenceState::not_needed;
    /// The current agreement; its fields are empty for not_needed and no_program.
    ExternalToolAgreement agreement;
    /// The acceptance recorded for the tool, whatever its fingerprint.
    std::optional<LicenceAcceptance> acceptance;
    /// For not_accepted and terms_changed: why the tool does not run and how to accept, for the
    /// user, with the advice of the settings; else empty.
    std::string problem;
};

/// An explicit selection takes precedence over a recorded manual choice and automatic discovery.
/// Only product-specific folders qualify for automatic discovery. A shared folder can supply
/// a suggestion. The text must be at most 1 MiB. Throws std::invalid_argument for an unknown tool.
[[nodiscard]] ExternalToolAgreement external_tool_agreement(std::string_view identifier,
                                                            std::filesystem::path selection = {});

/// Where the tool's acceptance stands now. Throws std::invalid_argument for an unknown tool.
[[nodiscard]] ExternalToolLicence external_tool_licence(std::string_view identifier);

/// Records that the user has read and accepted the agreement, as external_tool_agreement gave it,
/// with today's date. Call it only on the user's own explicit acceptance. Throws
/// std::invalid_argument for an unknown tool or a tool that needs no acceptance, std::runtime_error
/// when the program is not found or the agreement has changed since it was read (it must then be
/// shown again), and LicenceStoreError when there is no store or it cannot be written.
void accept_external_tool_licence(const ExternalToolAgreement& agreement);

/// Removes the tool's acceptance, so that it does not run until accepted again. Throws
/// std::invalid_argument for an unknown tool and LicenceStoreError as the store does.
void withdraw_external_tool_licence(std::string_view identifier);

} // namespace starbench
