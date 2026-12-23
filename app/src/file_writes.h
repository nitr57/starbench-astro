// SPDX-License-Identifier: GPL-3.0-or-later

// The files the images of a main window are being saved and exported to.
//
// A save or an export is not cancelled: it goes on after its image was closed, and quitting waits
// for it (MainWindow::wait_for_writes). While the image is open its session reports how the write
// ended (ImageSession::step_finished); afterwards nobody would, so a failure then goes to the log
// and is told by failed_after_closing. GUI thread only.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <map>

namespace starbench::app {

class Log;

class FileWrites final : public QObject {
    Q_OBJECT

  public:
    /// The writes of the images that write to this log; made on first use, and gone with it.
    [[nodiscard]] static FileWrites& of(Log& log);

    /// A write to the file has started; returns its number, for end.
    int start(const QString& file_path);
    /// The write has ended, with the sentence that says why it failed, or an empty one; reported
    /// says whether the image was still open to report it.
    void end(int number, const QString& problem, bool reported);

    [[nodiscard]] int running() const noexcept { return static_cast<int>(files_.size()); }
    /// The names of the files being written, in the order the writes started.
    [[nodiscard]] QStringList files() const;

  signals:
    void ended(const QString& problem);
    void failed_after_closing(const QString& problem);

  private:
    explicit FileWrites(Log& log);

    Log& log_;
    std::map<int, QString> files_;
    int count_ = 0;
};

} // namespace starbench::app
