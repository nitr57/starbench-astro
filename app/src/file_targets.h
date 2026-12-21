// SPDX-License-Identifier: GPL-3.0-or-later

// The windows that take image files, as the File Browser (file_browser_window.h) offers them as
// targets: the windows of the frames (Preprocessing, Calibration, Integration, Star Alignment,
// Local Normalisation, Cosmetic Correction, Debayer) add themselves while they exist, and their
// Browse... buttons ask for the browser through this relay, so that none of them needs to know
// the main window. The main window answers browse_requested by opening the browser with that
// window as its target.

#pragma once

#include <QObject>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

namespace starbench::app {

/// A window that takes image files.
struct FileTarget {
    /// As the window's command is known ("integration").
    QString identifier;
    /// As the user knows the window ("Integration").
    QString name;
    QPointer<QWidget> window;
    /// Adds the files to the window's list.
    std::function<void(const QStringList& paths)> add;
};

class FileTargets : public QObject {
    Q_OBJECT

  public:
    /// The one relay of the program.
    static FileTargets& instance();

    /// Offers the window as a target until it is destroyed; one of the same identifier is
    /// replaced.
    void add_target(QWidget* window, const QString& identifier, const QString& name,
                    std::function<void(const QStringList& paths)> add);

    /// The windows that exist, in the order they were added.
    [[nodiscard]] std::vector<FileTarget> targets() const;
    /// The target of that identifier, if its window exists.
    [[nodiscard]] const FileTarget* target(const QString& identifier) const;

    /// Asks for the browser, with the window of identifier as its target, in folder (or where
    /// it was left when folder is empty).
    void request_browse(const QString& identifier, const QString& folder);

  signals:
    void browse_requested(const QString& identifier, const QString& folder);
    void targets_changed();

  private:
    explicit FileTargets(QObject* parent = nullptr);
    void forget_gone();

    std::vector<FileTarget> targets_;
};

/// The Browse... button of a window of frames: offers the window as a target under identifier
/// and name, adding with add, and asks for the File Browser with the window as target, in the
/// folder Add Files of the window used last (remembered_frame_folder). Files the browser adds
/// make their folder the one remembered.
[[nodiscard]] QPushButton* make_browse_button(QWidget* window, QSettings* store,
                                              const QString& identifier, const QString& name,
                                              std::function<void(const QStringList& paths)> add);

} // namespace starbench::app
