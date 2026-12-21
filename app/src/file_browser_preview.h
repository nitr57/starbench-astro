// SPDX-License-Identifier: GPL-3.0-or-later

// The preview of the File Browser: a picture of the file the cursor is on, at the top of the
// details, that never holds the window or slows the list down.
//
// Loading. The picture is a reduced copy of the file (starbench/image_preview.h: every n-th row
// and column, read alone where the format allows it) made on a thread of the preview's own pool
// of two threads at low priority, never destroyed, so that neither closing the window nor leaving
// the program waits for a drive. A load starts a moment after the cursor stops (so that walking
// through a folder with the arrow keys starts nothing), one file at a time: moving to another
// file stops the load that is no longer wanted between two rows; one that cannot be stopped (a
// stalled network drive) is left to end, and what it delivers is dropped. A load whose reading
// would cost more than a preview may (preview_needs_click) waits for a click on "Show preview",
// which names what it costs.
//
// Showing. The picture is shown as the image window would show the file with its display stretch
// on (display_stretch.h): the display function stored in an XISF file, else the transfer the
// engine suggests from the statistics of the reduced samples, which is the identity for an image
// already stretched; colour images in colour; a mosaic in grey, as it is. A file in data numbers
// (most finite samples above 1, the rule of the calibration's check) is scaled by 1 / 65535
// first. One quiet line below says what is shown. Finished pictures are kept for the session by
// path, size and time of change, within a bound of memory.

#pragma once

#include <QImage>
#include <QString>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <memory>

class QLabel;
class QPushButton;
class QTimer;

namespace starbench::app {

class SteadyText;

/// What a preview of a file is, made on a thread of the preview's pool.
struct PreviewPicture {
    QImage picture;
    /// The line under the picture: what is shown and how it was reduced.
    QString caption;
    /// Not loaded because it would cost too much; click_text names the cost.
    bool needs_click = false;
    QString click_text;
};

/// Whether a preview reading bytes and holding memory waits for a click: on a network drive
/// above 32 MB read, elsewhere above 256 MB read, and anywhere above 1 GB of memory.
[[nodiscard]] bool preview_needs_click(std::uint64_t bytes, std::uint64_t memory, bool network);

/// Whether the file lies on a network drive (NFS, SMB, SSHFS and the like). Asks the file
/// system, which may wait for the drive: never on the thread of a window.
[[nodiscard]] bool on_network_drive(const QString& path);

/// Makes the preview of the image file, picture at most longest_side pixels a side. Without force
/// a costly read is not made (needs_click). Throws what the engine throws; ProcessCancelled when
/// stop becomes true.
[[nodiscard]] PreviewPicture make_preview(const QString& path, bool force,
                                          const std::atomic<bool>& stop, int longest_side = 384);

class FileBrowserPreview : public QWidget {
    Q_OBJECT

  public:
    enum class State { empty, waiting, loading, shown, needs_click, failed, no_image };

    explicit FileBrowserPreview(QWidget* parent = nullptr);
    ~FileBrowserPreview() override;

    /// Shows the preview of a file (empty for none); image false for a file that is no image.
    void show_file(const QString& path, std::int64_t size, std::int64_t modified, bool image);
    /// Loads the file shown although it is costly ("Show preview").
    void load_anyway();

    [[nodiscard]] State state() const noexcept { return state_; }
    [[nodiscard]] const QString& file() const noexcept { return path_; }
    [[nodiscard]] const QImage& picture() const noexcept { return picture_; }
    [[nodiscard]] SteadyText* caption() const noexcept { return caption_; }
    /// What the place of the picture says while it shows none.
    [[nodiscard]] QString message() const;
    [[nodiscard]] QPushButton* show_button() const noexcept { return show_button_; }
    /// For tests: the moment before a load starts (250 ms), and the pictures kept.
    void set_delay(int milliseconds);
    static void clear_cache();
    [[nodiscard]] static std::size_t cached_pictures();

  protected:
    void resizeEvent(QResizeEvent* event) override;

  private:
    void start(bool force);
    void show_picture();
    void set_state(State state, const QString& text);

    QString path_;
    std::int64_t size_ = 0;
    std::int64_t modified_ = 0;
    State state_ = State::empty;
    QImage picture_;
    int generation_ = 0;
    std::shared_ptr<std::atomic<bool>> stop_;
    QLabel* view_ = nullptr;
    SteadyText* caption_ = nullptr;
    QPushButton* show_button_ = nullptr;
    QTimer* delay_ = nullptr;
};

} // namespace starbench::app
