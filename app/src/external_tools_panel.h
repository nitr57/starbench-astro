// SPDX-License-Identifier: GPL-3.0-or-later

// The part of Edit › Settings for external tools: for each program of another author that some
// processes run (starbench/external_tools.h), whether it was found and where, the version it
// reports, a field for its path with a file chooser, a Test button that runs its version command,
// and a sentence on where the tool comes from; Skyshot also has a field for the folder of its
// index, with a folder chooser. Below them, the time limit of a run. Starbench never downloads or
// installs a tool.
//
// Test applies the path of its field at once, so that it tests what the field shows. OK stores
// and applies every field (store); Cancel puts back the stored paths (restore).
//
// A tool whose licence agreement must be accepted (StarNet2, DeepSNR) has a line on the state
// of its acceptance (licence_dialog.h), a button that shows the agreement (for acceptance, or
// for review once accepted) and one that withdraws the acceptance. The agreement is shown for
// acceptance when the user sets the tool's program: when a program is chosen with Choose (which
// applies it at once, as Test does), before Test runs the program, and for a path typed in the
// field when OK stores it.

#pragma once

#include "external_tool_settings.h"

#include <QWidget>

#include <atomic>
#include <memory>
#include <vector>

class QBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QSpinBox;
class QThreadPool;

namespace starbench {
struct ExternalToolStatus;
}

namespace starbench::app {

class SteadyText;

class ExternalToolsPanel : public QWidget {
    Q_OBJECT

  public:
    ExternalToolsPanel(QSettings& store, QThreadPool& pool, QWidget* parent = nullptr);
    ~ExternalToolsPanel() override;

    /// The choice as the panel shows it.
    [[nodiscard]] ExternalToolChoice choice() const;

    /// Stores what the panel shows and applies it to the engine.
    void store();
    /// Applies the stored choice again, undoing what Test applied.
    void restore();

    /// Applies the path of a tool's field and runs its version command on a thread of the pool;
    /// the tool's line shows the outcome when it ends.
    void test(int tool);
    /// Asks for the program of a tool with a file dialog.
    void choose(int tool);
    /// Shows the licence agreement of a tool: for acceptance, or for review once accepted.
    void review(int tool);
    /// Withdraws the acceptance of a tool's licence agreement.
    void withdraw(int tool);
    /// Asks for the folder of Skyshot's index with a folder dialog.
    void choose_skyshot_index();

  signals:
    /// A test has ended and the tool's line shows its outcome.
    void tested(int tool);

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    struct Row {
        QString identifier;
        SteadyText* status = nullptr;
        QLineEdit* path = nullptr;
        QPushButton* test = nullptr;
        std::shared_ptr<std::atomic<bool>> cancel;
        /// For a tool whose licence agreement must be accepted: its state and buttons.
        SteadyText* licence = nullptr;
        QPushButton* review = nullptr;
        QPushButton* withdraw = nullptr;
        /// The user declined the agreement when the panel last showed it.
        bool declined = false;
    };

    void show_status(Row& row, const ExternalToolStatus& status);
    void show_licence(Row& row);
    /// Asks for the acceptance of the tool's agreement if it waits for it; whether the tool may
    /// run.
    bool ask(Row& row);

    QSettings& store_;
    QThreadPool& pool_;
    std::vector<Row> rows_;
    QLineEdit* skyshot_index_ = nullptr;
    QSpinBox* time_limit_;
    /// The row of the time limit, which is set level with the label of the first tool's program.
    QBoxLayout* limit_layout_ = nullptr;
    QLabel* first_program_label_ = nullptr;
};

} // namespace starbench::app
