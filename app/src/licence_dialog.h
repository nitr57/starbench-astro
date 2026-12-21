// SPDX-License-Identifier: GPL-3.0-or-later

// The licence agreement of an external tool whose licence must be accepted before Starbench runs
// it (starbench/external_tool_licences.h): a dialog that names the product and shows the full
// agreement of the user's installation, read-only and scrollable, with its file and the
// product's official site, and the buttons Accept and Decline, Decline the default. Nothing is
// accepted unless the user presses Accept. The user can always choose the original file before
// accepting, and must do so if the only file found is in a shared folder.
//
// For an agreement that is accepted already, the same dialog shows it for review with Close.

#pragma once

#include <starbench/external_tool_licences.h>

#include <QDialog>
#include <QString>

#include <string_view>

namespace starbench::app {

class LicenceDialog final : public QDialog {
    Q_OBJECT

  public:
    /// The dialog for the agreement as it stands (external_tool_licence).
    static constexpr int select_file = 2;
    explicit LicenceDialog(const ExternalToolLicence& licence, QWidget* parent = nullptr);
};

/// What became of a question for acceptance.
enum class LicenceAnswer {
    /// The tool may run: it needs no acceptance, its program is not found (which its bridge
    /// reports itself), it was accepted before, or the user accepted it now.
    may_run,
    /// The user declined, or the acceptance could not be recorded (a message said why).
    declined,
};

/// Asks for the acceptance of the tool's agreement if it is needed and not given, with the
/// dialog over parent, and records it when the user accepts.
LicenceAnswer ask_for_licence(QWidget* parent, std::string_view tool);

/// Shows the tool's agreement as it stands: for review when it is accepted, for acceptance
/// otherwise (as ask_for_licence).
LicenceAnswer review_licence(QWidget* parent, std::string_view tool);

/// Whether the tool runs only after an acceptance that the user has yet to give: its program is
/// found, and its agreement is not accepted or has changed since.
[[nodiscard]] bool licence_pending(std::string_view tool);

/// The sentence of the state of a tool's acceptance, for the place where the tool is shown
/// (Edit › Settings › External Tools); empty for a tool that needs none.
[[nodiscard]] QString licence_state_text(const ExternalToolLicence& licence);

} // namespace starbench::app
