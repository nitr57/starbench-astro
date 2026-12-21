// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_browser_preview.h"

#include "background.h"
#include "display_stretch.h"
#include "file_io.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/display.h>
#include <starbench/image_preview.h>
#include <starbench/statistics.h>

#include <QCoreApplication>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QStorageInfo>
#include <QStringView>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <list>
#include <span>
#include <vector>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(FileBrowserPreview)
};

/// The height of the place of the picture.
constexpr int picture_height = 200;
/// The memory the pictures kept for the session take at most.
constexpr std::size_t cache_bytes = std::size_t{64} << 20U;

constexpr std::uint64_t megabyte = 1000U * 1000U;

/// The threads of the previews, apart from the program's and the browser's: a read that a
/// network drive holds keeps one of them and nothing else. Low priority, so that the reading of
/// headers and the rest of the program go first; never destroyed, so that nothing waits for them.
QThreadPool& preview_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(2);
        made->setThreadPriority(QThread::LowPriority);
        return made;
    }();
    return *pool;
}

/// The pictures made in this session, the one used last at the front; on the GUI thread only.
struct Kept {
    QString path;
    std::int64_t size = 0;
    std::int64_t modified = 0;
    PreviewPicture picture;
};

std::list<Kept>& kept_pictures() {
    static std::list<Kept> kept;
    return kept;
}

const PreviewPicture* find_kept(const QString& path, std::int64_t size, std::int64_t modified) {
    auto& kept = kept_pictures();
    for (auto entry = kept.begin(); entry != kept.end(); ++entry) {
        if (entry->path == path && entry->size == size && entry->modified == modified) {
            kept.splice(kept.begin(), kept, entry);
            return &kept.front().picture;
        }
    }
    return nullptr;
}

void keep(const QString& path, std::int64_t size, std::int64_t modified,
          const PreviewPicture& picture) {
    auto& kept = kept_pictures();
    kept.remove_if([&](const Kept& entry) { return entry.path == path; });
    kept.push_front(Kept{path, size, modified, picture});
    std::size_t bytes = 0;
    for (auto entry = kept.begin(); entry != kept.end(); ++entry) {
        bytes += static_cast<std::size_t>(entry->picture.picture.sizeInBytes());
        if (bytes > cache_bytes && entry != kept.begin()) {
            kept.erase(entry, kept.end());
            break;
        }
    }
}

QString size_text(std::uint64_t bytes) {
    return QLocale::c().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeSIFormat);
}

} // namespace

bool preview_needs_click(std::uint64_t bytes, std::uint64_t memory, bool network) {
    if (memory > 1000U * megabyte) {
        return true;
    }
    return bytes > (network ? 32U : 256U) * megabyte;
}

bool on_network_drive(const QString& path) {
    // Like the drive filters in user_volume, these must survive a late reply at shutdown.
    static constexpr QStringView network_types[]{
        u"nfs",        u"nfs4",        u"cifs",      u"smb3",  u"smbfs",
        u"fuse.sshfs", u"9p",          u"afs",       u"ncpfs", u"fuse.rclone",
        u"davfs",      u"fuse.davfs2", u"glusterfs", u"ceph",  u"fuse.gvfsd-fuse"};
    const QStorageInfo volume(path);
    if (!volume.isValid()) {
        return false;
    }
    const QString type = QString::fromLatin1(volume.fileSystemType()).toLower();
    // Windows names a network share by its root, "\\server\share\".
    return std::ranges::find(network_types, QStringView(type)) != std::end(network_types) ||
           volume.rootPath().startsWith(QStringLiteral("//"));
}

PreviewPicture make_preview(const QString& path, bool force, const std::atomic<bool>& stop,
                            int longest_side) {
    PreviewPicture made;
    const ImagePreviewReader reader(to_path(path),
                                    PreviewOptions{static_cast<std::size_t>(longest_side)});
    if (!force) {
        const bool network = on_network_drive(path);
        if (preview_needs_click(reader.bytes_to_read(), reader.memory(), network)) {
            made.needs_click = true;
            made.click_text =
                reader.direct()
                    ? (network ? Texts::tr("Show preview: %1 over the network")
                                     .arg(size_text(reader.bytes_to_read()))
                               : Texts::tr("Show preview: reads %1")
                                     .arg(size_text(reader.bytes_to_read())))
                    : (network ? Texts::tr("Show preview: %1 over the network, decoded whole")
                                     .arg(size_text(reader.bytes_to_read()))
                               : Texts::tr("Show preview: decodes %1 whole")
                                     .arg(size_text(reader.memory())));
            return made;
        }
    }
    Image copy = reader.read(&stop);
    // Data numbers (floating point samples of 0 to 65535): most finite samples above 1, the rule
    // of the calibration's check, brought back to 0 to 1.
    std::size_t finite = 0;
    std::size_t above = 0;
    float highest = 0.0F;
    for (const float sample : copy.samples()) {
        if (std::isfinite(sample)) {
            ++finite;
            above += sample > 1.0F ? 1U : 0U;
            highest = std::max(highest, sample);
        }
    }
    const bool data_numbers = finite > 0 && 2 * above > finite;
    if (data_numbers) {
        const float scale = 1.0F / std::max(65535.0F, highest);
        for (float& sample : copy.samples()) {
            sample *= scale;
        }
    }
    const std::size_t shown = display_channel_count(copy);
    std::vector<ChannelStatistics> statistics = image_statistics(copy);
    statistics.resize(std::min(statistics.size(), shown));
    std::vector<DisplayTransfer> stored;
    if (const auto& function = copy.metadata().display_function; function && !data_numbers) {
        stored = display_transfers_of(*function, shown);
    }
    const DisplayStretch stretch = choose_display_stretch(true, statistics, shown, stored);
    made.picture = QImage(static_cast<int>(copy.width()), static_cast<int>(copy.height()),
                          QImage::Format_RGB32);
    const DisplayBuffer buffer{
        std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(made.picture.bits()),
                                 static_cast<std::size_t>(made.picture.sizeInBytes()) / 4U),
        copy.width(), copy.height(), static_cast<std::size_t>(made.picture.bytesPerLine()) / 4U};
    render_display(copy, DisplayView{}, stretch.transfers, buffer);

    QStringList parts;
    if (reader.mosaic()) {
        parts << Texts::tr("Mosaic, not debayered");
    }
    if (data_numbers) {
        parts << Texts::tr("data numbers scaled to 0 to 1");
    }
    if (stretch.transfers.empty()) {
        parts << (parts.isEmpty() ? Texts::tr("As stored") : Texts::tr("as stored"));
    } else if (stretch.from_file) {
        parts << (parts.isEmpty() ? Texts::tr("As the file says to show it")
                                  : Texts::tr("as the file says to show it"));
    } else {
        parts << (parts.isEmpty() ? Texts::tr("Stretched for display")
                                  : Texts::tr("stretched for display"));
    }
    if (reader.step() > 1) {
        parts << (reader.mosaic()
                      ? Texts::tr("cells of 2 × 2, 1 in %1 rows and columns").arg(reader.step())
                      : Texts::tr("1 in %1 rows and columns").arg(reader.step()));
    }
    if (!reader.direct()) {
        parts << Texts::tr("decoded whole");
    }
    made.caption = parts.join(QStringLiteral(" · "));
    return made;
}

FileBrowserPreview::FileBrowserPreview(QWidget* parent)
    : QWidget(parent), stop_(std::make_shared<std::atomic<bool>>(false)) {
    setObjectName(QStringLiteral("preview"));
    view_ = new QLabel(this);
    view_->setObjectName(QStringLiteral("preview_picture"));
    view_->setAlignment(Qt::AlignCenter);
    view_->setWordWrap(true);
    view_->setFixedHeight(picture_height);
    view_->setMinimumWidth(1);
    view_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    {
        QPalette palette = view_->palette();
        palette.setColor(QPalette::WindowText, muted_text_colour());
        palette.setColor(QPalette::Window, workspace_colour());
        view_->setPalette(palette);
        view_->setAutoFillBackground(true);
    }
    show_button_ = new QPushButton(view_);
    show_button_->setObjectName(QStringLiteral("show_preview"));
    show_button_->setToolTip(Texts::tr("Reads the file for its preview although that takes "
                                       "long or much memory; the window stays usable meanwhile."));
    show_button_->hide();
    auto* over = new QVBoxLayout(view_);
    over->addStretch(1);
    over->addWidget(show_button_, 0, Qt::AlignHCenter);
    over->addStretch(1);
    caption_ = new SteadyText(this);
    caption_->setObjectName(QStringLiteral("preview_caption"));
    caption_->set_least_lines(2);
    {
        QPalette palette = caption_->palette();
        palette.setColor(QPalette::WindowText, muted_text_colour());
        caption_->setPalette(palette);
    }
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing::tight);
    layout->addWidget(view_);
    layout->addWidget(caption_);

    delay_ = new QTimer(this);
    delay_->setSingleShot(true);
    delay_->setInterval(250);
    connect(delay_, &QTimer::timeout, this, [this] { start(false); });
    connect(show_button_, &QPushButton::clicked, this, &FileBrowserPreview::load_anyway);
    set_state(State::empty, QString());
}

FileBrowserPreview::~FileBrowserPreview() { stop_->store(true); }

void FileBrowserPreview::set_delay(int milliseconds) { delay_->setInterval(milliseconds); }

void FileBrowserPreview::clear_cache() { kept_pictures().clear(); }

std::size_t FileBrowserPreview::cached_pictures() { return kept_pictures().size(); }

QString FileBrowserPreview::message() const { return view_->text(); }

void FileBrowserPreview::set_state(State state, const QString& text) {
    state_ = state;
    if (state != State::shown) {
        picture_ = QImage();
        view_->setPixmap(QPixmap());
        view_->setText(text);
    }
    show_button_->setVisible(state == State::needs_click);
}

void FileBrowserPreview::show_file(const QString& path, std::int64_t size, std::int64_t modified,
                                   bool image) {
    if (path == path_ && size == size_ && modified == modified_ && state_ != State::empty) {
        return;
    }
    // What runs for the file shown before stops between two rows; what it delivers is dropped.
    stop_->store(true);
    stop_ = std::make_shared<std::atomic<bool>>(false);
    ++generation_;
    delay_->stop();
    path_ = path;
    size_ = size;
    modified_ = modified;
    caption_->clear();
    if (path.isEmpty()) {
        set_state(State::empty, Texts::tr("No file chosen."));
        return;
    }
    if (!image) {
        set_state(State::no_image, Texts::tr("No preview: not an image file."));
        return;
    }
    if (const PreviewPicture* kept = find_kept(path, size, modified)) {
        if (!kept->needs_click) {
            picture_ = kept->picture;
            caption_->setText(kept->caption);
            state_ = State::shown;
            show_button_->hide();
            show_picture();
            return;
        }
    }
    set_state(State::waiting, Texts::tr("Preview follows when the cursor rests."));
    delay_->start();
}

void FileBrowserPreview::load_anyway() {
    if (state_ == State::needs_click) {
        start(true);
    }
}

void FileBrowserPreview::start(bool force) {
    if (path_.isEmpty()) {
        return;
    }
    set_state(State::loading, Texts::tr("Loading the preview..."));
    const int generation = generation_;
    const auto stop = stop_;
    const QString path = path_;
    const std::int64_t size = size_;
    const std::int64_t modified = modified_;
    run_in_background<PreviewPicture>(
        preview_pool(), this,
        [path, force, stop](const std::function<void(double)>&) {
            return make_preview(path, force, *stop);
        },
        [this, generation, path, size, modified](Outcome<PreviewPicture> outcome) {
            if (const auto* made = std::get_if<PreviewPicture>(&outcome); made != nullptr) {
                if (!made->needs_click) {
                    keep(path, size, modified, *made);
                }
            }
            if (generation != generation_) {
                return;
            }
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                if (failure->kind == Failure::Kind::cancelled) {
                    return;
                }
                set_state(State::failed, Texts::tr("No preview: %1").arg(failure->message));
                return;
            }
            const PreviewPicture& made = std::get<PreviewPicture>(outcome);
            if (made.needs_click) {
                set_state(State::needs_click, QString());
                show_button_->setText(made.click_text);
                return;
            }
            picture_ = made.picture;
            caption_->setText(made.caption);
            state_ = State::shown;
            show_button_->hide();
            show_picture();
        });
}

void FileBrowserPreview::show_picture() {
    if (state_ != State::shown || picture_.isNull()) {
        return;
    }
    const QSize room = view_->contentsRect().size();
    if (room.isEmpty()) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap = QPixmap::fromImage(picture_.scaled(
        (QSizeF(room) * ratio).toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    pixmap.setDevicePixelRatio(ratio);
    view_->setText(QString());
    view_->setPixmap(pixmap);
}

void FileBrowserPreview::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    show_picture();
}

} // namespace starbench::app
