// SPDX-License-Identifier: GPL-3.0-or-later

// The images opened last: the list of File › Open Recent and of the empty workspace, newest
// first. An image enters the list when it has opened (the main window notes it then, whichever
// way it was opened: File › Open, a drop, the File Browser, the list itself), at its top and only
// once. The list keeps the last most_kept images; the empty workspace shows the first
// shown_on_workspace of them, the menu all of them. It lives in the program's settings (a
// test's scratch settings in the tests), so that it is there at the next start.
//
// Opening an image of the list goes through the main window's opening of files, as File › Open
// does. A file that is gone by then says so in the status line and the console, and leaves the
// list. File › Open Recent › Clear Recent empties it.

#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

class QMenu;
class QSettings;

namespace starbench::app {

class RecentImages : public QObject {
    Q_OBJECT

  public:
    /// The images kept, and those the empty workspace shows.
    static constexpr int most_kept = 10;
    static constexpr int shown_on_workspace = 4;
    /// The key of the list in the settings.
    static const char* const key;

    explicit RecentImages(QSettings& store, QObject* parent = nullptr);

    /// The files, newest first, as absolute paths.
    [[nodiscard]] QStringList files() const;
    /// Puts the file at the top of the list.
    void note(const QString& file_path);
    /// Takes the file from the list.
    void forget(const QString& file_path);
    /// Empties the list.
    void clear();

  signals:
    void changed();

  private:
    void store(const QStringList& files);

    QSettings& store_;
};

/// Fills the menu File › Open Recent each time it is about to show: an entry per image of the
/// list, named by its file with its folder in the tooltip and the status line, which calls open
/// with the file's path; after a separator Clear Recent. Without images the menu says so in a
/// disabled entry.
void fill_open_recent_menu(QMenu& menu, RecentImages& recent,
                           std::function<void(const QString&)> open);

/// The folder of a file as the lists of recent images show it: with the user's home folder
/// written as "~", in the separators of the system.
[[nodiscard]] QString recent_folder_text(const QString& file_path);

} // namespace starbench::app
