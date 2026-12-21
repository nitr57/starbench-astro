// SPDX-License-Identifier: GPL-3.0-or-later

// The window of the Help menu: a dialog over the main window, as Edit › Settings is, with four
// tabs.
//
// - About: the logo, the version, what the program is, its licence with a button to the full
//   text, the copyright line and the authors (from AUTHORS), and the system information that a
//   bug report needs: the versions of Starbench and Qt, the operating system and the platform
//   plugin, the compiler and the build type, the graphics devices and the one in use, the
//   threads, and where the settings, the history and the star catalogue are kept. Copy puts that
//   information on the clipboard as plain text, without local paths; the window cuts long paths
//   in their middle and shows them whole in their tooltips.
// - What's New: the changelog of the repository (whats_new.h): the changes of this build not yet
//   in a published version, then the section of the running version, marked, then the earlier
//   ones; headings and lists, without links.
// - Licences: Starbench and the software and data of other authors in this build, with version
//   and licence, from the list behind THIRD-PARTY-NOTICES.txt of the packages
//   (starbench/notices.h); the full text of the one chosen, read-only and selectable.
// - Acknowledgements: the data the program rests on, with the credit their terms ask for, in the
//   words of the notices, and where the sources of the methods are named.
//
// Links open in the system's browser when they are clicked, and only then. Licence texts and the
// credits are shown as they are, untranslated.

#pragma once

#include <QDialog>
#include <QString>

#include <vector>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;

namespace starbench::app {

class ComputeDevices;

/// A line of the system information: what it is and its value.
struct InformationLine {
    QString label;
    QString value;
    /// A file or folder: cut in its middle where it does not fit, whole in its tooltip.
    bool path = false;
};

/// What the system information says about this run beyond the program and the system: what the
/// main window knows.
struct RunInformation {
    /// The GPU devices and the choice of the Device menu; none for a window without devices.
    const ComputeDevices* devices = nullptr;
    /// Threads of the program's pool, which runs the work of all images.
    int pool_threads = 0;
    /// The settings file.
    QString settings_file;
    /// The folder of the history; empty while the history keeps no folder.
    QString history_folder;
    /// The cache of the star catalogue, and the local catalogue (empty for none).
    QString catalogue_cache;
    QString local_catalogue;
    /// The file of the process icons; empty for none.
    QString process_icons_file;
};

/// The system information, line by line.
[[nodiscard]] std::vector<InformationLine> system_information(const RunInformation& run);

/// The lines as plain text, one "label: value" a line, for the clipboard and a bug report.
[[nodiscard]] QString information_text(const std::vector<InformationLine>& lines);

class AboutDialog : public QDialog {
    Q_OBJECT

  public:
    enum class Page { about, whats_new, licences, acknowledgements };

    explicit AboutDialog(const RunInformation& run, QWidget* parent = nullptr);

    /// Shows a tab; the licences with Starbench's own licence chosen unless one is chosen.
    void show_page(Page page);
    [[nodiscard]] Page page() const;

    /// The system information as Copy puts it on the clipboard.
    [[nodiscard]] const QString& system_information_text() const noexcept { return information_; }
    /// Puts the system information on the clipboard.
    void copy_information();

    /// Chooses an entry of the licences: 0 for Starbench, then the notices in their order.
    void choose_licence(int row);

    [[nodiscard]] QTabWidget& tabs() const noexcept { return *tabs_; }
    [[nodiscard]] QTreeWidget& licence_list() const noexcept { return *licence_list_; }
    [[nodiscard]] QPlainTextEdit& licence_text() const noexcept { return *licence_text_; }
    [[nodiscard]] QTextBrowser& acknowledgements() const noexcept { return *acknowledgements_; }
    [[nodiscard]] QTextBrowser& whats_new() const noexcept { return *whats_new_; }
    [[nodiscard]] QPushButton& copy_button() const noexcept { return *copy_; }

  protected:
    void changeEvent(QEvent* event) override;

  private:
    QWidget* make_about_page(const std::vector<InformationLine>& lines);
    QWidget* make_whats_new_page();
    QWidget* make_licences_page();
    QWidget* make_acknowledgements_page();
    void show_licence(int row);
    void fill_acknowledgements();

    QString information_;
    QTabWidget* tabs_ = nullptr;
    QTreeWidget* licence_list_ = nullptr;
    QPlainTextEdit* licence_text_ = nullptr;
    QTextBrowser* acknowledgements_ = nullptr;
    QTextBrowser* whats_new_ = nullptr;
    QPushButton* copy_ = nullptr;
    QLabel* copied_ = nullptr;
};

} // namespace starbench::app
