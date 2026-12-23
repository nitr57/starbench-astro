// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_browser_window.h"

#include "background.h"
#include "file_browser_model.h"
#include "file_browser_preview.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "icons.h"
#include "list_rows.h"
#include "process_icon_file.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/spectral_curves.h>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStringView>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <iterator>
#include <utility>

namespace starbench::app {

using browser::Favourite;
using browser::Field;
using browser::FileBrowserModel;
using browser::FileEntry;
using browser::FileKind;
using browser::Grouping;
using browser::HeaderCache;

namespace {

const QString folder_key = QStringLiteral("file_browser/folder");
const QString recent_key = QStringLiteral("file_browser/recent");
const QString columns_key = QStringLiteral("file_browser/columns");
const QString hidden_key = QStringLiteral("file_browser/hidden_files");
const QString details_key = QStringLiteral("file_browser/details");
const QString preview_key = QStringLiteral("file_browser/preview");
const QString grouping_key = QStringLiteral("file_browser/grouping");

/// Folders kept as recent.
constexpr int recent_count = 8;
/// Files read by one task, and tasks at a time.
constexpr int files_per_task = 8;
constexpr int tasks_at_a_time = 6;
/// The width the details take at first: the labels and values of a frame side by side.
constexpr int details_width = 340;

/// The roles of the places: the path, and for a favourite its place among them plus 1.
constexpr int path_role = Qt::UserRole;
constexpr int favourite_role = Qt::UserRole + 1;

/// The pages of the row at the bottom.
enum FooterPage { messages_page, new_folder_page, replace_page, curve_page };

/// The kinds of curves the question of a curve's kind offers, in its order, as numbers (see
/// FileBrowserWindow::UseHandler).
constexpr int curve_kinds[] = {
    static_cast<int>(CurveKind::filter), FileBrowserWindow::colour_sensor_kind,
    static_cast<int>(CurveKind::sensor), static_cast<int>(CurveKind::white_reference)};

/// The threads of the browser, apart from the program's: a folder or a file on a network drive
/// that does not answer holds one of them and nothing else. They are never destroyed, so that
/// neither closing the window nor leaving the program waits for a drive that does not answer.
QThreadPool& listing_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(4);
        return made;
    }();
    return *pool;
}

QThreadPool& header_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(tasks_at_a_time);
        return made;
    }();
    return *pool;
}

/// The headers read in this session; used on the thread of the windows only.
HeaderCache& session_cache() {
    static HeaderCache cache;
    return cache;
}

/// What browsing read of files that are no images (read_contents), apart from the headers.
HeaderCache& contents_cache() {
    static HeaderCache cache;
    return cache;
}

FileBrowserWindow::SystemOpener system_default() {
    return [](const QString& path) { return QDesktopServices::openUrl(QUrl::fromLocalFile(path)); };
}

FileBrowserWindow::SystemOpener& system_opener() {
    static FileBrowserWindow::SystemOpener kept = system_default();
    return kept;
}

QString clean(const QString& folder) {
    return QDir::cleanPath(QDir::fromNativeSeparators(folder.trimmed()));
}

struct ReadResult {
    bool contents = false;
    QString path;
    std::int64_t size = 0;
    std::int64_t modified = 0;
    HeaderCache::Kept kept;
};

/// The file systems that hold no files of the user.
bool user_volume(const QStorageInfo& volume) {
    // A drive can answer during shutdown, after static containers have been destroyed.
    static constexpr QStringView system_types[]{
        u"tmpfs",       u"devtmpfs",  u"squashfs",    u"overlay",        u"proc",
        u"sysfs",       u"efivarfs",  u"ramfs",       u"autofs",         u"nsfs",
        u"tracefs",     u"cgroup2",   u"devpts",      u"mqueue",         u"debugfs",
        u"securityfs",  u"pstore",    u"bpf",         u"fusectl",        u"configfs",
        u"binfmt_misc", u"hugetlbfs", u"fuse.portal", u"fuse.gvfsd-fuse"};
    static constexpr QStringView system_places[]{u"/snap/", u"/boot", u"/run/user/", u"/var/snap/",
                                                 u"/sys",   u"/proc", u"/dev"};
    const QString type = QString::fromLatin1(volume.fileSystemType());
    if (std::ranges::find(system_types, QStringView(type)) != std::end(system_types)) {
        return false;
    }
    const QString root = volume.rootPath();
    return std::ranges::none_of(system_places,
                                [&](QStringView place) { return root.startsWith(place); });
}

/// A value of the details: one line, cut where the pane is too narrow (in the middle for a
/// path), and whole in its tooltip.
class ValueLabel : public QLabel {
  public:
    ValueLabel(QString text, Qt::TextElideMode mode)
        : QLabel(text), full_(std::move(text)), mode_(mode) {
        setTextInteractionFlags(Qt::TextSelectableByMouse);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setToolTip(full_);
    }

    [[nodiscard]] QSize minimumSizeHint() const override {
        return {1, QLabel::minimumSizeHint().height()};
    }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        setText(fontMetrics().elidedText(full_, mode_, contentsRect().width()));
    }

  private:
    QString full_;
    Qt::TextElideMode mode_;
};

/// The places at the left, which take folders dropped onto them into the Favourites.
class PlacesTree : public QTreeWidget {
  public:
    using Dropped = std::function<void(const QStringList& folders, int place)>;
    using Known = std::function<bool(const QString& folder)>;

    PlacesTree(QWidget* parent, Dropped dropped, Known known)
        : QTreeWidget(parent), dropped_(std::move(dropped)), known_(std::move(known)) {
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::DropOnly);
    }

  protected:
    void dragEnterEvent(QDragEnterEvent* event) override { accept(event); }
    void dragMoveEvent(QDragMoveEvent* event) override { accept(event); }
    void dropEvent(QDropEvent* event) override {
        const QStringList folders = folders_of(*event->mimeData());
        if (folders.isEmpty()) {
            event->ignore();
            return;
        }
        int place = -1;
        if (const QTreeWidgetItem* item = itemAt(event->position().toPoint())) {
            place = item->data(0, favourite_role).toInt() - 1;
        }
        event->acceptProposedAction();
        dropped_(folders, place);
    }

  private:
    template <typename Event> void accept(Event* event) {
        if (folders_of(*event->mimeData()).isEmpty()) {
            event->ignore();
            return;
        }
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }

    /// The folders of a drag: rows of folders of the table, or a path of a folder the window
    /// knows (the path field), never anything the drive would have to be asked about.
    [[nodiscard]] QStringList folders_of(const QMimeData& mime) const {
        if (mime.hasFormat(FileBrowserModel::folders_mime_type())) {
            return QString::fromUtf8(mime.data(FileBrowserModel::folders_mime_type()))
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        }
        if (mime.hasText()) {
            const QString text = clean(mime.text());
            if (!text.isEmpty() && known_(text)) {
                return {text};
            }
        }
        return {};
    }

    Dropped dropped_;
    Known known_;
};

/// Why a name cannot be the name of a file or folder in a folder; empty where it can.
QString name_problem(const QString& name) {
    if (name.isEmpty()) {
        return FileBrowserWindow::tr("Type a name.");
    }
    if (name == QStringLiteral(".") || name == QStringLiteral("..")) {
        return FileBrowserWindow::tr("“%1” names a folder that is always there.").arg(name);
    }
    static const QString not_allowed = QStringLiteral("/\\:*?\"<>|");
    for (const QChar character : name) {
        if (not_allowed.contains(character) || character.unicode() < 32) {
            return FileBrowserWindow::tr("A name cannot hold “%1”.").arg(character);
        }
    }
    return {};
}

/// What checking a file to save found.
struct SaveCheck {
    QString problem;
    bool exists = false;
};

/// Checks a file to save before the program writes it: its folder must be there and take files,
/// and a file there must be one that can be replaced. Asks the drive: on a thread.
SaveCheck check_save(const QString& path) {
    SaveCheck check;
    const QFileInfo file(path);
    const QFileInfo folder(file.absolutePath());
    if (!folder.exists()) {
        check.problem = FileBrowserWindow::tr("The folder %1 does not exist.")
                            .arg(browser::shown_path(folder.absoluteFilePath()));
        return check;
    }
    if (!folder.isDir()) {
        check.problem = FileBrowserWindow::tr("%1 is not a folder.")
                            .arg(browser::shown_path(folder.absoluteFilePath()));
        return check;
    }
    if (!folder.isWritable()) {
        check.problem = FileBrowserWindow::tr("You have no right to write into %1.")
                            .arg(browser::shown_path(folder.absoluteFilePath()));
        return check;
    }
    if (file.exists()) {
        if (file.isDir()) {
            check.problem = FileBrowserWindow::tr("“%1” is a folder; choose another name.")
                                .arg(file.fileName());
            return check;
        }
        if (!file.isWritable()) {
            check.problem =
                FileBrowserWindow::tr("“%1” exists and you have no right to replace it.")
                    .arg(file.fileName());
            return check;
        }
        check.exists = true;
    }
    return check;
}

} // namespace

FileBrowserWindow::FileBrowserWindow(QSettings* store, QWidget* parent)
    : QWidget(parent), store_(store), kinds_(browser::browse_kinds()),
      stop_(std::make_shared<std::atomic<bool>>(false)) {
    setWindowTitle(tr("File Browser"));
    setObjectName(QStringLiteral("file_browser"));
    lister_ = [](const QString& folder, bool subfolders, bool hidden,
                 const std::atomic<bool>& stop) {
        return browser::list_folder(folder, subfolders, hidden, stop, true);
    };
    model_ = new FileBrowserModel(this);

    // The row of the folder.
    const auto tool_button = [this](Icon icon, const QString& name, const QString& tip) {
        auto* button = new QToolButton(this);
        button->setObjectName(name);
        button->setIcon(line_icon(icon));
        button->setToolTip(tip);
        button->setAutoRaise(true);
        return button;
    };
    back_button_ = tool_button(Icon::chevron_left, QStringLiteral("back"),
                               tr("Back to the folder shown before (Alt+Left, or the mouse's "
                                  "back button)"));
    forward_button_ = tool_button(Icon::chevron_right, QStringLiteral("forward"),
                                  tr("Forward to the folder left by Back (Alt+Right, or the "
                                     "mouse's forward button)"));
    up_button_ = tool_button(Icon::chevron_up, QStringLiteral("up"),
                             tr("Up to the folder above (Alt+Up, or Backspace in the list)"));
    path_field_ = new QLineEdit(this);
    path_field_->setObjectName(QStringLiteral("path"));
    path_field_->setPlaceholderText(tr("Folder"));
    path_field_->setToolTip(tr("The folder shown; type another and press Enter. Its path can be "
                               "dragged onto the Favourites."));
    path_field_->setDragEnabled(true);
    auto* folders = new QFileSystemModel(this);
    folders->setFilter(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Drives);
    folders->setRootPath(QString());
    auto* completer = new QCompleter(folders, this);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    path_field_->setCompleter(completer);
    favourite_button_ = tool_button(Icon::pin, QStringLiteral("add_favourite"),
                                    tr("Adds the folder shown to the Favourites at the left, "
                                       "under a name you give it (Ctrl+D)."));
    reload_button_ = new QPushButton(tr("Reload"), this);
    reload_button_->setObjectName(QStringLiteral("reload"));
    reload_button_->setToolTip(tr("Lists the folder again and reads the headers of the files "
                                  "that changed (F5)."));
    const auto switch_button = [this](const QString& text, const QString& name,
                                      const QString& tip) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(name);
        button->setCheckable(true);
        button->setToolTip(tip);
        return button;
    };
    subfolders_button_ =
        switch_button(tr("Subfolders"), QStringLiteral("subfolders"),
                      tr("Lists the files of the folders below this one as well."));
    hidden_button_ = switch_button(tr("Hidden Files"), QStringLiteral("hidden_files"),
                                   tr("Lists hidden files and folders as well."));
    details_button_ = switch_button(tr("Details"), QStringLiteral("details_switch"),
                                    tr("Shows what the header of the current file says, and its "
                                       "preview, at the right."));
    preview_button_ = switch_button(tr("Preview"), QStringLiteral("preview_switch"),
                                    tr("Shows a small picture of the current file above its "
                                       "details, loaded in the background."));
    auto* folder_row = new QHBoxLayout;
    form_layout::set_row(*folder_row);
    folder_row->setSpacing(spacing::tight);
    folder_row->addWidget(back_button_);
    folder_row->addWidget(forward_button_);
    folder_row->addWidget(up_button_);
    folder_row->addSpacing(form_layout::column_spacing);
    folder_row->addWidget(path_field_, 1);
    folder_row->addWidget(favourite_button_);
    folder_row->addSpacing(form_layout::column_spacing);
    folder_row->addWidget(reload_button_);
    folder_row->addSpacing(form_layout::column_spacing);
    folder_row->addWidget(subfolders_button_);
    folder_row->addWidget(hidden_button_);
    folder_row->addWidget(details_button_);
    folder_row->addWidget(preview_button_);

    // The row of the filters.
    kind_box_ = new QComboBox(this);
    kind_box_->setObjectName(QStringLiteral("kind"));
    kind_box_->setToolTip(tr("Which files are listed: the image files of every format or of "
                             "one, the program's own files (process icons, scripts, "
                             "arrangements and records, curves, texts and logs), or all files. "
                             "Files that are no images show what they hold."));
    kind_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    const QString filter_names[browser::field_count] = {
        QStringLiteral("type_filter"), QStringLiteral("filter_filter"),
        QStringLiteral("exposure_filter"), QStringLiteral("night_filter")};
    const QString filter_tips[browser::field_count] = {
        tr("Shows only the files of one type (IMAGETYP)."),
        tr("Shows only the files of one filter (FILTER)."),
        tr("Shows only the files of one exposure (EXPTIME or EXPOSURE)."),
        tr("Shows only the files of one night: the date of the evening it began.")};
    auto* filter_row = new QHBoxLayout;
    form_layout::set_row(*filter_row);
    filter_row->addWidget(kind_box_);
    for (int field = 0; field < browser::field_count; ++field) {
        auto* box = new QComboBox(this);
        box->setObjectName(filter_names[field]);
        box->setToolTip(filter_tips[field]);
        box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        box->setMinimumContentsLength(10);
        filter_boxes_[field] = box;
        filter_row->addWidget(box);
        connect(box, &QComboBox::currentIndexChanged, this, &FileBrowserWindow::apply_filters);
    }
    name_field_ = new QLineEdit(this);
    name_field_->setObjectName(QStringLiteral("name_filter"));
    name_field_->setPlaceholderText(tr("Name contains"));
    name_field_->setToolTip(tr("Shows only the files and folders whose name contains this."));
    name_field_->setClearButtonEnabled(true);
    filter_row->addWidget(name_field_, 1);
    clear_filters_button_ = new QPushButton(tr("Clear Filters"), this);
    clear_filters_button_->setObjectName(QStringLiteral("clear_filters"));
    clear_filters_button_->setToolTip(tr("Shows every file of the kind again."));
    set_button_look(*clear_filters_button_, ButtonLook::quiet);
    filter_row->addWidget(clear_filters_button_);
    filter_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    grouping_label_ = new QLabel(tr("Group by"), this);
    grouping_box_ = new QComboBox(this);
    grouping_box_->setObjectName(QStringLiteral("grouping"));
    grouping_box_->setToolTip(tr("Groups the files under rows that say what each group adds up "
                                 "to."));
    grouping_box_->addItem(tr("Nothing"), static_cast<int>(Grouping::none));
    grouping_box_->addItem(tr("Night"), static_cast<int>(Grouping::night));
    grouping_box_->addItem(tr("Filter"), static_cast<int>(Grouping::filter));
    grouping_box_->addItem(tr("Exposure"), static_cast<int>(Grouping::exposure));
    grouping_box_->addItem(tr("Type"), static_cast<int>(Grouping::type));
    grouping_box_->addItem(tr("Object"), static_cast<int>(Grouping::object));
    grouping_box_->addItem(tr("Folder"), static_cast<int>(Grouping::folder));
    grouping_label_->setBuddy(grouping_box_);
    filter_row->addWidget(grouping_label_);
    filter_row->addWidget(grouping_box_);

    // The places.
    places_ = new PlacesTree(
        this,
        [this](const QStringList& dropped, int place) {
            for (const QString& folder : dropped) {
                add_favourite(folder, place, dropped.size() == 1);
                if (place >= 0) {
                    ++place;
                }
            }
        },
        [this](const QString& folder) {
            if (folder == folder_) {
                return true;
            }
            return std::any_of(
                model_->entries().begin(), model_->entries().end(),
                [&](const FileEntry& entry) { return entry.folder && entry.path == folder; });
        });
    places_->setObjectName(QStringLiteral("places"));
    places_->setHeaderHidden(true);
    places_->setRootIsDecorated(false);
    places_->setIndentation(10);
    places_->setContextMenuPolicy(Qt::CustomContextMenu);
    places_->setEditTriggers(QAbstractItemView::EditKeyPressed);
    places_->setMinimumWidth(140);

    // The table and the details.
    table_ = new QTreeView(this);
    table_->setObjectName(QStringLiteral("files"));
    table_->setModel(model_);
    table_->setUniformRowHeights(true);
    table_->setAllColumnsShowFocus(true);
    use_list_rows(*table_, {FileBrowserModel::file_size_column, FileBrowserModel::modified_column,
                            FileBrowserModel::format_column});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setTextElideMode(Qt::ElideMiddle);
    table_->setRootIsDecorated(false);
    table_->setItemsExpandable(true);
    table_->setDragEnabled(true);
    table_->setDragDropMode(QAbstractItemView::DragOnly);
    table_->setDefaultDropAction(Qt::CopyAction);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->setSortingEnabled(true);
    table_->sortByColumn(FileBrowserModel::name_column, Qt::AscendingOrder);
    table_->header()->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->header()->setStretchLastSection(false);
    table_->header()->setSectionsMovable(true);
    {
        const int character = table_->fontMetrics().averageCharWidth();
        const int widths[FileBrowserModel::column_count] = {
            30, 10, 12, 8, 8, 16, 9, 11, 5, 16, 5, 7, 14, 14, 10, 8, 12, 9, 9, 16, 6, 34};
        for (int column = 0; column < FileBrowserModel::column_count; ++column) {
            table_->header()->resizeSection(column, character * widths[column] + 16);
        }
    }
    wanted_columns_.assign(FileBrowserModel::column_count, false);
    for (int column = 0; column < FileBrowserModel::first_optional_column; ++column) {
        wanted_columns_[static_cast<std::size_t>(column)] = true;
    }
    if (store_ != nullptr && store_->contains(columns_key)) {
        const QStringList kept = store_->value(columns_key).toStringList();
        std::fill(wanted_columns_.begin(), wanted_columns_.end(), false);
        for (const QString& number : kept) {
            const int column = number.toInt();
            if (column >= 0 && column < FileBrowserModel::column_count) {
                wanted_columns_[static_cast<std::size_t>(column)] = true;
            }
        }
        wanted_columns_[FileBrowserModel::name_column] = true;
    }

    details_pane_ = new QWidget(this);
    details_pane_->setObjectName(QStringLiteral("details_pane"));
    preview_ = new FileBrowserPreview(details_pane_);
    details_ = new QScrollArea(details_pane_);
    details_->setObjectName(QStringLiteral("details"));
    details_->setWidgetResizable(true);
    details_->setFrameShape(QFrame::NoFrame);
    details_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* details_contents = new QWidget(details_);
    details_form_ = new QFormLayout(details_contents);
    form_layout::set_form(*details_form_);
    details_form_->setContentsMargins(0, 0, 0, 0);
    // What the header says, a table of facts rather than a form to fill in.
    details_form_->setVerticalSpacing(spacing::tight);
    details_form_->setRowWrapPolicy(QFormLayout::DontWrapRows);
    details_form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    details_->setWidget(details_contents);
    auto* pane_layout = new QVBoxLayout(details_pane_);
    pane_layout->setContentsMargins(form_layout::margin, 0, 0, 0);
    pane_layout->setSpacing(form_layout::row_spacing);
    contents_view_ = new QPlainTextEdit(details_pane_);
    contents_view_->setObjectName(QStringLiteral("contents_view"));
    contents_view_->setAccessibleName(tr("Contents of the current file"));
    contents_view_->setToolTip(tr("What the current file holds, as Starbench reads it; nothing "
                                  "of it can be changed here."));
    contents_view_->setReadOnly(true);
    contents_view_->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                            Qt::TextSelectableByKeyboard);
    contents_view_->setLineWrapMode(QPlainTextEdit::NoWrap);
    contents_view_->setFont(fixed_width_font(font()));
    contents_view_->hide();
    pane_layout->addWidget(preview_);
    pane_layout->addWidget(contents_view_, 1);
    pane_layout->addWidget(details_, 1);
    details_pane_->setMinimumWidth(260);

    table_split_ = new QSplitter(Qt::Horizontal, this);
    table_split_->setChildrenCollapsible(false);
    table_split_->addWidget(table_);
    table_split_->addWidget(details_pane_);
    table_split_->setStretchFactor(0, 1);

    // What is shown instead of the table: a folder that cannot be listed or does not answer.
    auto* message_page = new QWidget(this);
    message_title_ = new QLabel(message_page);
    message_title_->setObjectName(QStringLiteral("message"));
    message_title_->setWordWrap(true);
    QFont title_font = message_title_->font();
    title_font.setBold(true);
    message_title_->setFont(title_font);
    message_text_ = new SteadyText(message_page);
    message_text_->setObjectName(QStringLiteral("message_text"));
    message_text_->set_least_lines(2);
    stop_waiting_button_ = new QPushButton(tr("Stop Waiting"), message_page);
    stop_waiting_button_->setObjectName(QStringLiteral("stop_waiting"));
    stop_waiting_button_->setToolTip(tr("Gives up waiting for the folder; the window shows "
                                        "nothing of it when it answers late."));
    try_again_button_ = new QPushButton(tr("Try Again"), message_page);
    try_again_button_->setObjectName(QStringLiteral("try_again"));
    try_again_button_->setToolTip(tr("Lists the folder again (F5)."));
    auto* message_buttons = new QHBoxLayout;
    form_layout::set_row(*message_buttons);
    message_buttons->addWidget(stop_waiting_button_);
    message_buttons->addWidget(try_again_button_);
    message_buttons->addStretch(1);
    auto* message_layout = new QVBoxLayout(message_page);
    message_layout->setContentsMargins(form_layout::section_spacing, form_layout::section_spacing,
                                       form_layout::section_spacing, 0);
    message_layout->setSpacing(form_layout::row_spacing);
    message_layout->addWidget(message_title_);
    message_layout->addWidget(message_text_);
    message_layout->addLayout(message_buttons);
    message_layout->addStretch(1);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(table_split_);
    pages_->addWidget(message_page);

    auto* body = new QSplitter(Qt::Horizontal, this);
    body->setChildrenCollapsible(false);
    body->addWidget(places_);
    body->addWidget(pages_);
    body->setStretchFactor(1, 1);
    body->setSizes({170, 1000});

    // The summary, the name and format of a file to save, and the footer.
    summary_ = new SteadyText(this);
    summary_->setObjectName(QStringLiteral("summary"));
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    save_row_ = new QWidget(this);
    file_name_field_ = new QLineEdit(save_row_);
    file_name_field_->setObjectName(QStringLiteral("file_name"));
    file_name_field_->setToolTip(tr("The name of the file to save in the folder shown; a click "
                                    "on a file takes its name. Its extension and the format "
                                    "follow each other."));
    format_box_ = new QComboBox(save_row_);
    format_box_->setObjectName(QStringLiteral("save_format"));
    format_box_->setToolTip(tr("The format of the file; the extension of the name follows it, "
                               "and the list shows the files of this format."));
    auto* name_label = new QLabel(tr("Name"), save_row_);
    name_label->setBuddy(file_name_field_);
    auto* format_label = new QLabel(tr("Format"), save_row_);
    format_label->setBuddy(format_box_);
    auto* save_layout = new QHBoxLayout(save_row_);
    form_layout::set_row(*save_layout);
    save_layout->setContentsMargins(0, 0, 0, 0);
    save_layout->addWidget(name_label);
    save_layout->addWidget(file_name_field_, 1);
    save_layout->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    save_layout->addWidget(format_label);
    save_layout->addWidget(format_box_);
    compress_xisf_ = new QCheckBox(tr("Compress losslessly"), save_row_);
    compress_xisf_->setObjectName(QStringLiteral("compress_xisf"));
    compress_xisf_->setToolTip(tr("Compress the XISF image without changing the stored samples. "
                                  "Project layers and masks are always compressed."));
    save_layout->addWidget(compress_xisf_);
    checksum_xisf_ = new QCheckBox(tr("Add checksums"), save_row_);
    checksum_xisf_->setObjectName(QStringLiteral("checksum_xisf"));
    checksum_xisf_->setToolTip(tr("Add SHA-256 checksums to the data blocks of the XISF file, so "
                                  "that damage to the file is noticed when it is read."));
    save_layout->addWidget(checksum_xisf_);
    save_row_->hide();

    footer_ = new QStackedWidget(this);
    footer_->setObjectName(QStringLiteral("footer_messages"));
    auto* messages = new QWidget(footer_);
    progress_ = new QProgressBar(messages);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setTextVisible(false);
    progress_->setMaximumWidth(160);
    progress_->hide();
    stop_button_ = new QPushButton(tr("Stop"), messages);
    stop_button_->setObjectName(QStringLiteral("stop"));
    stop_button_->setToolTip(tr("Stops reading headers; the files read so far stay."));
    stop_button_->hide();
    notice_ = new QLabel(messages);
    notice_->setObjectName(QStringLiteral("notice"));
    notice_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    {
        QPalette palette = notice_->palette();
        palette.setColor(QPalette::WindowText, muted_text_colour());
        notice_->setPalette(palette);
    }
    auto* messages_layout = new QHBoxLayout(messages);
    form_layout::set_row(*messages_layout);
    messages_layout->setContentsMargins(0, 0, 0, 0);
    messages_layout->addWidget(progress_, 0, Qt::AlignVCenter);
    messages_layout->addWidget(stop_button_);
    messages_layout->addWidget(notice_, 1);
    footer_->addWidget(messages);

    auto* naming = new QWidget(footer_);
    auto* new_folder_label = new QLabel(tr("New folder"), naming);
    new_folder_field_ = new QLineEdit(naming);
    new_folder_field_->setObjectName(QStringLiteral("new_folder_name"));
    new_folder_field_->setToolTip(tr("The name of the new folder in the folder shown (Enter "
                                     "makes it, Esc does not)."));
    new_folder_label->setBuddy(new_folder_field_);
    auto* create_button = new QPushButton(tr("Create"), naming);
    create_button->setObjectName(QStringLiteral("create_folder"));
    create_button->setToolTip(tr("Makes the folder and selects it."));
    auto* keep_button = new QPushButton(tr("Do Not Create"), naming);
    keep_button->setObjectName(QStringLiteral("cancel_new_folder"));
    keep_button->setToolTip(tr("Makes no folder (Esc)."));
    auto* naming_layout = new QHBoxLayout(naming);
    form_layout::set_row(*naming_layout);
    naming_layout->setContentsMargins(0, 0, 0, 0);
    naming_layout->addWidget(new_folder_label);
    naming_layout->addWidget(new_folder_field_, 1);
    naming_layout->addWidget(create_button);
    naming_layout->addWidget(keep_button);
    footer_->addWidget(naming);

    auto* replacing = new QWidget(footer_);
    replace_question_ = new QLabel(replacing);
    replace_question_->setObjectName(QStringLiteral("replace_question"));
    replace_question_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    replace_button_ = new QPushButton(tr("Replace"), replacing);
    replace_button_->setObjectName(QStringLiteral("replace"));
    replace_button_->setToolTip(tr("Saves over the file that exists."));
    auto* other_name_button = new QPushButton(tr("Choose Another Name"), replacing);
    other_name_button->setObjectName(QStringLiteral("other_name"));
    other_name_button->setToolTip(tr("Leaves the file that exists as it is (Esc)."));
    auto* replacing_layout = new QHBoxLayout(replacing);
    form_layout::set_row(*replacing_layout);
    replacing_layout->setContentsMargins(0, 0, 0, 0);
    replacing_layout->addWidget(replace_question_, 1);
    replacing_layout->addWidget(replace_button_);
    replacing_layout->addWidget(other_name_button);
    footer_->addWidget(replacing);

    auto* curving = new QWidget(footer_);
    curve_question_ = new QLabel(curving);
    curve_question_->setObjectName(QStringLiteral("curve_question"));
    curve_question_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* curving_layout = new QHBoxLayout(curving);
    form_layout::set_row(*curving_layout);
    curving_layout->setContentsMargins(0, 0, 0, 0);
    curving_layout->addWidget(curve_question_, 1);
    const QString curve_texts[] = {tr("Filter"), tr("Colour Sensor Channel"),
                                   tr("Sensor Quantum Efficiency"), tr("White Reference")};
    const QString curve_tips[] = {
        tr("Imports the curve as the transmission of a filter."),
        tr("Imports the curve as the response of one channel of a colour sensor, which has the "
           "sensor's efficiency in it."),
        tr("Imports the curve as the quantum efficiency of a sensor."),
        tr("Imports the curve as a white reference, the spectrum that is to come out neutral.")};
    for (std::size_t i = 0; i < std::size(curve_kinds); ++i) {
        auto* button = new QPushButton(curve_texts[i], curving);
        const int kind = curve_kinds[i];
        const std::string_view identifier =
            kind == colour_sensor_kind ? curve_response_identifier(CurveResponse::colour_sensor)
                                       : curve_kind_identifier(static_cast<CurveKind>(kind));
        button->setObjectName(
            QStringLiteral("import_curve_") +
            QString::fromLatin1(identifier.data(), static_cast<qsizetype>(identifier.size())));
        button->setToolTip(curve_tips[i]);
        curve_buttons_.push_back(button);
        curving_layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, kind] {
            const QString path = curve_to_import_;
            show_footer(messages_page);
            if (!path.isEmpty()) {
                import_curve(path, kind);
            }
        });
    }
    auto* no_curve_button = new QPushButton(tr("Do Not Import"), curving);
    no_curve_button->setObjectName(QStringLiteral("no_curve"));
    no_curve_button->setToolTip(tr("Imports nothing (Esc)."));
    curving_layout->addWidget(no_curve_button);
    connect(no_curve_button, &QPushButton::clicked, this, [this] {
        show_footer(messages_page);
        table_->setFocus();
    });
    footer_->addWidget(curving);
    footer_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    new_folder_button_ = new QPushButton(tr("New Folder..."), this);
    new_folder_button_->setObjectName(QStringLiteral("new_folder"));
    new_folder_button_->setToolTip(tr("Makes a folder in the folder shown, under a name you give "
                                      "it here (Ctrl+Shift+N)."));
    new_folder_button_->hide();
    target_label_ = new QLabel(tr("To"), this);
    target_box_ = new QComboBox(this);
    target_box_->setObjectName(QStringLiteral("target"));
    target_box_->setToolTip(tr("Where Open puts the files: the workspace opens them as "
                               "images, a window of frames adds them to its list."));
    target_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    target_label_->setBuddy(target_box_);
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->setToolTip(tr("Closes the window without choosing (Esc)."));
    cancel_button_->hide();
    open_button_ = new QPushButton(tr("Open"), this);
    open_button_->setObjectName(QStringLiteral("open"));
    set_button_look(*open_button_, ButtonLook::primary);
    review_button_ = new QPushButton(tr("Review..."), this);
    review_button_->setObjectName(QStringLiteral("review_frames"));
    review_button_->setToolTip(tr("Adds the selected image files, or all image files shown when "
                                  "fewer than two are selected, to the own list of Frame Review, "
                                  "after the frames there."));
    auto* footer = new QHBoxLayout;
    form_layout::set_row(*footer);
    footer->addWidget(footer_, 1);
    footer->addWidget(review_button_);
    footer->addWidget(new_folder_button_);
    footer->addWidget(target_label_);
    footer->addWidget(target_box_);
    footer->addWidget(cancel_button_);
    footer->addWidget(open_button_);

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(folder_row);
    layout->addLayout(filter_row);
    layout->addWidget(body, 1);
    layout->addWidget(summary_);
    layout->addWidget(save_row_);
    layout->addLayout(footer);

    // Keys.
    const auto add_key = [this](const QKeySequence& keys, auto slot, QWidget* on = nullptr) {
        auto* action = new QAction(on != nullptr ? on : this);
        action->setShortcut(keys);
        action->setShortcutContext(on != nullptr ? Qt::WidgetShortcut
                                                 : Qt::WidgetWithChildrenShortcut);
        connect(action, &QAction::triggered, this, slot);
        (on != nullptr ? on : this)->addAction(action);
    };
    add_key(QKeySequence(Qt::ALT | Qt::Key_Left), &FileBrowserWindow::go_back);
    add_key(QKeySequence(Qt::ALT | Qt::Key_Right), &FileBrowserWindow::go_forward);
    add_key(QKeySequence(Qt::ALT | Qt::Key_Up), &FileBrowserWindow::go_up);
    add_key(QKeySequence(Qt::Key_Back), &FileBrowserWindow::go_back);
    add_key(QKeySequence(Qt::Key_Forward), &FileBrowserWindow::go_forward);
    add_key(QKeySequence(Qt::Key_F5), &FileBrowserWindow::reload);
    add_key(QKeySequence(Qt::CTRL | Qt::Key_D), [this] { add_favourite(folder_, -1, true); });
    add_key(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), [this] {
        if (new_folder_button_->isVisible()) {
            start_new_folder();
        }
    });
    add_key(
        QKeySequence(Qt::Key_Escape), [this] { show_footer(messages_page); }, new_folder_field_);
    for (QPushButton* button : footer_->widget(curve_page)->findChildren<QPushButton*>()) {
        add_key(
            QKeySequence(Qt::Key_Escape),
            [this] {
                show_footer(messages_page);
                table_->setFocus();
            },
            button);
    }
    // The mouse's side buttons go back and forward wherever the pointer is over the window.
    qApp->installEventFilter(this);

    waiting_timer_ = new QTimer(this);
    waiting_timer_->setSingleShot(true);
    waiting_timer_->setInterval(2000);
    connect(waiting_timer_, &QTimer::timeout, this, [this] {
        if (listing_) {
            waiting_ = true;
            show_message_page(tr("No answer from %1 yet.").arg(browser::shown_path(folder_)),
                              tr("A folder on a network drive can take a while to answer, or "
                                 "the drive may be gone. The window stays usable meanwhile."),
                              true);
        }
    });

    connect(back_button_, &QToolButton::clicked, this, &FileBrowserWindow::go_back);
    connect(forward_button_, &QToolButton::clicked, this, &FileBrowserWindow::go_forward);
    connect(up_button_, &QToolButton::clicked, this, &FileBrowserWindow::go_up);
    connect(favourite_button_, &QToolButton::clicked, this,
            [this] { add_favourite(folder_, -1, true); });
    connect(path_field_, &QLineEdit::returnPressed, this,
            [this] { show_folder(path_field_->text()); });
    connect(reload_button_, &QPushButton::clicked, this, &FileBrowserWindow::reload);
    connect(subfolders_button_, &QPushButton::toggled, this, [this](bool) { reload(); });
    connect(hidden_button_, &QPushButton::toggled, this, [this](bool on) {
        remember(hidden_key, on);
        reload();
    });
    connect(details_button_, &QPushButton::toggled, this, [this](bool on) {
        remember(details_key, on);
        details_pane_->setVisible(on);
        preview_button_->setEnabled(on);
        update_details();
    });
    connect(preview_button_, &QPushButton::toggled, this, [this](bool on) {
        remember(preview_key, on);
        preview_->setVisible(on);
        update_details();
    });
    connect(kind_box_, &QComboBox::currentIndexChanged, this, &FileBrowserWindow::apply_filters);
    connect(format_box_, &QComboBox::currentIndexChanged, this, &FileBrowserWindow::format_chosen);
    connect(file_name_field_, &QLineEdit::textEdited, this, &FileBrowserWindow::name_typed);
    connect(file_name_field_, &QLineEdit::returnPressed, this, &FileBrowserWindow::choose);
    connect(name_field_, &QLineEdit::textChanged, this, &FileBrowserWindow::apply_filters);
    connect(clear_filters_button_, &QPushButton::clicked, this, [this] {
        for (QComboBox* box : filter_boxes_) {
            box->setCurrentIndex(0);
        }
        name_field_->clear();
    });
    connect(grouping_box_, &QComboBox::currentIndexChanged, this, [this] {
        const auto grouping = static_cast<Grouping>(grouping_box_->currentData().toInt());
        remember(grouping_key, static_cast<int>(grouping));
        table_->setRootIsDecorated(grouping != Grouping::none);
        model_->set_grouping(grouping);
    });
    const auto go_to_place = [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, path_role).toString();
        if (!path.isEmpty()) {
            show_folder(path);
        }
    };
    connect(places_, &QTreeWidget::itemClicked, this, go_to_place);
    connect(places_, &QTreeWidget::itemActivated, this, go_to_place);
    connect(places_, &QTreeWidget::itemChanged, this, &FileBrowserWindow::place_edited);
    connect(places_, &QWidget::customContextMenuRequested, this,
            &FileBrowserWindow::show_places_menu);
    connect(table_, &QTreeView::activated, this, &FileBrowserWindow::activated);
    connect(table_, &QWidget::customContextMenuRequested, this,
            &FileBrowserWindow::show_table_menu);
    connect(table_->header(), &QWidget::customContextMenuRequested, this,
            &FileBrowserWindow::show_header_menu);
    connect(table_, &QTreeView::collapsed, this,
            [this](const QModelIndex& index) { collapsed_.insert(model_->group_key(index)); });
    connect(table_, &QTreeView::expanded, this,
            [this](const QModelIndex& index) { collapsed_.erase(model_->group_key(index)); });
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        update_summary();
        update_buttons();
    });
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &FileBrowserWindow::current_changed);
    connect(model_, &FileBrowserModel::arranged, this, &FileBrowserWindow::arranged);
    connect(model_, &QAbstractItemModel::dataChanged, this, [this] {
        update_summary();
        update_details();
    });
    connect(stop_waiting_button_, &QPushButton::clicked, this, &FileBrowserWindow::stop_waiting);
    connect(try_again_button_, &QPushButton::clicked, this, &FileBrowserWindow::reload);
    connect(stop_button_, &QPushButton::clicked, this, &FileBrowserWindow::stop_reading);
    connect(new_folder_button_, &QPushButton::clicked, this, &FileBrowserWindow::start_new_folder);
    connect(new_folder_field_, &QLineEdit::returnPressed, this,
            [this] { make_folder(new_folder_field_->text().trimmed()); });
    connect(create_button, &QPushButton::clicked, this,
            [this] { make_folder(new_folder_field_->text().trimmed()); });
    connect(keep_button, &QPushButton::clicked, this, [this] { show_footer(messages_page); });
    connect(replace_button_, &QPushButton::clicked, this, [this] {
        const QString path = to_replace_;
        show_footer(messages_page);
        if (!path.isEmpty()) {
            emit chosen({path}, format_box_->currentIndex());
        }
    });
    connect(other_name_button, &QPushButton::clicked, this, [this] {
        show_footer(messages_page);
        file_name_field_->setFocus();
    });
    connect(target_box_, &QComboBox::currentIndexChanged, this, [this] {
        notice_->clear();
        update_buttons();
    });
    connect(cancel_button_, &QPushButton::clicked, this, &FileBrowserWindow::cancelled);
    connect(review_button_, &QPushButton::clicked, this, [this] { review_frames(); });
    connect(open_button_, &QPushButton::clicked, this, [this] {
        if (choosing()) {
            choose();
        } else {
            use_selected();
        }
    });
    connect(&FileTargets::instance(), &FileTargets::targets_changed, this,
            &FileBrowserWindow::update_targets);

    // The switches and the grouping as they were left; Details on unless switched off.
    {
        const QSignalBlocker hidden_blocker(hidden_button_);
        hidden_button_->setChecked(store_ != nullptr && store_->value(hidden_key, false).toBool());
        const bool details = store_ == nullptr || store_->value(details_key, true).toBool();
        const bool preview = store_ == nullptr || store_->value(preview_key, true).toBool();
        const QSignalBlocker details_blocker(details_button_);
        const QSignalBlocker preview_blocker(preview_button_);
        details_button_->setChecked(details);
        details_pane_->setVisible(details);
        preview_button_->setChecked(preview);
        preview_button_->setEnabled(details);
        preview_->setVisible(preview);
        if (store_ != nullptr) {
            const int grouping = grouping_box_->findData(store_->value(grouping_key, 0).toInt());
            grouping_box_->setCurrentIndex(std::max(grouping, 0));
        }
    }

    update_kinds();
    apply_filters();
    update_targets();
    update_filter_boxes();
    update_places();
    check_favourites();
    update_columns();
    update_buttons();
    update_summary();
    find_drives();
}

FileBrowserWindow::~FileBrowserWindow() {
    // Reads still running end on their own and deliver nothing.
    stop_->store(true);
}

void FileBrowserWindow::set_lister(Lister lister) { lister_ = std::move(lister); }

void FileBrowserWindow::set_use_handler(browser::FileUse use, UseHandler handler) {
    handlers_[use] = std::move(handler);
}

FileBrowserWindow::SystemOpener FileBrowserWindow::set_system_opener(SystemOpener opener) {
    return std::exchange(system_opener(), opener ? std::move(opener) : system_default());
}

QPushButton* FileBrowserWindow::curve_kind_button(int kind) const {
    for (std::size_t i = 0; i < std::size(curve_kinds); ++i) {
        if (curve_kinds[i] == kind) {
            return curve_buttons_[i];
        }
    }
    return nullptr;
}

void FileBrowserWindow::set_waiting_delay(int milliseconds) {
    waiting_timer_->setInterval(milliseconds);
}

std::size_t FileBrowserWindow::cached_headers() { return session_cache().size(); }

void FileBrowserWindow::clear_header_cache() {
    session_cache() = HeaderCache{};
    contents_cache() = HeaderCache{};
}

QComboBox* FileBrowserWindow::filter_box(Field field) const {
    return filter_boxes_[static_cast<int>(field)];
}

QString FileBrowserWindow::starting_folder() const {
    if (store_ != nullptr) {
        const QString kept = store_->value(folder_key).toString();
        if (!kept.isEmpty()) {
            return kept;
        }
        const QString opened = remembered_file_folder(*store_);
        if (!opened.isEmpty()) {
            return opened;
        }
    }
    return QDir::homePath();
}

void FileBrowserWindow::remember(const QString& key, const QVariant& value) {
    if (store_ != nullptr) {
        store_->setValue(key, value);
    }
}

void FileBrowserWindow::set_request(const Request& request) {
    mode_ = request.mode;
    content_ = request.content;
    kinds_ = request.kinds.empty() ? browser::image_kinds() : request.kinds;
    confirm_replace_ = request.confirm_replace;
    several_folders_ = request.mode == Mode::choose_folder && request.several;
    model_->set_content(content_);
    // Files that are no images have no header to filter, group, detail or preview by.
    const bool images = content_ == browser::Content::images;
    for (QComboBox* box : filter_boxes_) {
        box->setVisible(images);
    }
    grouping_label_->setVisible(images);
    grouping_box_->setVisible(images);
    details_button_->setVisible(images);
    preview_button_->setVisible(images);
    details_pane_->setVisible(images && details_button_->isChecked());
    if (!images) {
        // Not remembered: the user's grouping stays for images.
        const QSignalBlocker blocker(grouping_box_);
        grouping_box_->setCurrentIndex(0);
        table_->setRootIsDecorated(false);
        model_->set_grouping(Grouping::none);
    }
    update_kinds();
    const int kind = std::clamp(request.kind, 0, static_cast<int>(kinds_.size()) - 1);
    {
        const QSignalBlocker kind_blocker(kind_box_);
        const QSignalBlocker format_blocker(format_box_);
        kind_box_->setCurrentIndex(kind);
        format_box_->setCurrentIndex(kind);
    }
    const bool save = mode_ == Mode::save_file;
    target_label_->setVisible(!choosing());
    target_box_->setVisible(!choosing());
    review_button_->setVisible(!choosing());
    cancel_button_->setVisible(choosing());
    new_folder_button_->setVisible(mode_ == Mode::choose_folder || save);
    offer_compression_ = save && request.compress_xisf.has_value();
    compress_xisf_->setChecked(request.compress_xisf.value_or(false));
    offer_checksums_ = save && request.checksum_xisf.has_value();
    checksum_xisf_->setChecked(request.checksum_xisf.value_or(false));
    update_compression();
    save_row_->setVisible(save);
    kind_box_->setVisible(!save);
    table_->setSelectionMode(mode_ == Mode::open_file || save ||
                                     (mode_ == Mode::choose_folder && !several_folders_)
                                 ? QAbstractItemView::SingleSelection
                                 : QAbstractItemView::ExtendedSelection);
    model_->set_quiet_files(mode_ == Mode::choose_folder);
    QString start = request.start;
    if (save) {
        const QString file = QDir::fromNativeSeparators(start);
        const qsizetype slash = file.lastIndexOf(QLatin1Char('/'));
        file_name_field_->setText(slash < 0 ? file : file.mid(slash + 1));
        start = slash < 0 ? QString() : file.left(std::max<qsizetype>(slash, 1));
        // The name without its extension is what is usually changed.
        const QString name = file_name_field_->text();
        const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
        file_name_field_->setSelection(0, static_cast<int>(dot > 0 ? dot : name.size()));
        name_typed();
    }
    apply_filters();
    update_buttons();
    show_folder(start.isEmpty() ? starting_folder() : start);
    if (save) {
        file_name_field_->setFocus();
    } else {
        table_->setFocus();
    }
}

void FileBrowserWindow::update_kinds() {
    const QSignalBlocker kind_blocker(kind_box_);
    const QSignalBlocker format_blocker(format_box_);
    kind_box_->clear();
    format_box_->clear();
    for (const FileKind& kind : kinds_) {
        kind_box_->addItem(kind.name);
        kind_box_->setItemData(kind_box_->count() - 1, kind.filter_text(), Qt::ToolTipRole);
        format_box_->addItem(kind.name);
        format_box_->setItemData(format_box_->count() - 1, kind.filter_text(), Qt::ToolTipRole);
    }
}

const FileKind* FileBrowserWindow::current_kind() const {
    const int index =
        mode_ == Mode::save_file ? format_box_->currentIndex() : kind_box_->currentIndex();
    if (index < 0 || index >= static_cast<int>(kinds_.size())) {
        return nullptr;
    }
    return &kinds_[static_cast<std::size_t>(index)];
}

void FileBrowserWindow::set_kind(int kind) {
    (mode_ == Mode::save_file ? format_box_ : kind_box_)->setCurrentIndex(kind);
}

void FileBrowserWindow::set_browse_kind(browser::BrowseKind kind) {
    if (!choosing()) {
        set_kind(browser::browse_kind_index(kind));
    }
}

bool FileBrowserWindow::browsing_other_files() const {
    const FileKind* kind = current_kind();
    return !choosing() && kind != nullptr && !kind->holds_images() && !kind->every_file();
}

int FileBrowserWindow::kind() const {
    return mode_ == Mode::save_file ? format_box_->currentIndex() : kind_box_->currentIndex();
}

void FileBrowserWindow::show_folder(const QString& folder) {
    const QString cleaned = clean(folder);
    if (cleaned.isEmpty()) {
        return;
    }
    if (!folder_.isEmpty() && cleaned != folder_) {
        back_.push_back(folder_);
        forward_.clear();
    }
    navigate(QFileInfo(cleaned).absoluteFilePath());
}

void FileBrowserWindow::go_back() {
    if (back_.isEmpty()) {
        return;
    }
    forward_.push_back(folder_);
    navigate(back_.takeLast());
}

void FileBrowserWindow::go_forward() {
    if (forward_.isEmpty()) {
        return;
    }
    back_.push_back(folder_);
    navigate(forward_.takeLast());
}

void FileBrowserWindow::go_up() {
    QDir above(folder_);
    if (folder_.isEmpty() || !above.cdUp()) {
        return;
    }
    const QString from = folder_;
    show_folder(above.absolutePath());
    select_after_listing_ = from;
}

void FileBrowserWindow::reload() {
    if (!folder_.isEmpty()) {
        navigate(folder_);
    }
}

void FileBrowserWindow::set_subfolders(bool subfolders) {
    subfolders_button_->setChecked(subfolders);
}

void FileBrowserWindow::set_hidden_files(bool hidden) { hidden_button_->setChecked(hidden); }

void FileBrowserWindow::set_details(bool details) { details_button_->setChecked(details); }

void FileBrowserWindow::set_preview(bool preview) { preview_button_->setChecked(preview); }

bool FileBrowserWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress && watched == table_) {
        // Backspace in the list: the folder above, as in the file managers.
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Backspace && key->modifiers() == Qt::NoModifier) {
            go_up();
            return true;
        }
    }
    if (event->type() == QEvent::MouseButtonPress && watched->isWidgetType()) {
        const auto* press = static_cast<QMouseEvent*>(event);
        const Qt::MouseButton button = press->button();
        auto* widget = static_cast<QWidget*>(watched);
        if ((button == Qt::BackButton || button == Qt::ForwardButton) &&
            (widget == this || isAncestorOf(widget))) {
            if (button == Qt::BackButton) {
                go_back();
            } else {
                go_forward();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FileBrowserWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!sized_) {
        // The details at their width, the table the rest.
        sized_ = true;
        const int all = table_split_->width();
        if (all > details_width * 2) {
            table_split_->setSizes({all - details_width, details_width});
        }
    }
}

void FileBrowserWindow::navigate(const QString& folder) {
    // What the folder left showed, for a return to it.
    if (!folder_.isEmpty() && table_shown() && !listing_) {
        Visit visit;
        const QModelIndexList rows = table_->selectionModel()->selectedRows();
        visit.selected = model_->folders_of(rows) + model_->files_of(rows);
        if (const FileEntry* current = model_->entry(table_->currentIndex())) {
            visit.current = current->path;
        }
        visit.scroll = table_->verticalScrollBar()->value();
        visits_.insert(folder_, visit);
    }
    select_after_listing_.clear();
    // What runs for the folder shown before ends; what it delivers is kept in the cache but not
    // shown.
    stop_->store(true);
    stop_ = std::make_shared<std::atomic<bool>>(false);
    ++generation_;
    pending_.clear();
    queued_.clear();
    in_flight_ = 0;
    to_read_ = 0;
    read_ = 0;
    stopped_ = false;
    waiting_ = false;
    folder_ = clean(folder);
    path_field_->setText(browser::shown_path(folder_));
    notice_->clear();
    show_footer(messages_page);
    browser::Listing empty;
    empty.folder = folder_;
    model_->set_listing(std::move(empty));
    pages_->setCurrentIndex(0);
    listing_ = true;
    waiting_timer_->start();
    update_buttons();
    update_progress();

    const int generation = generation_;
    const auto stop = stop_;
    const Lister lister = lister_;
    const QString shown = folder_;
    const bool subfolders = subfolders_button_->isChecked();
    const bool hidden = hidden_button_->isChecked();
    run_in_background<browser::Listing>(
        listing_pool(), this,
        [lister, shown, subfolders, hidden, stop](const std::function<void(double)>&) {
            return lister(shown, subfolders, hidden, *stop);
        },
        [this, generation](Outcome<browser::Listing> outcome) {
            if (generation != generation_) {
                return;
            }
            listing_ = false;
            waiting_timer_->stop();
            waiting_ = false;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                show_message_page(tr("%1 cannot be listed.").arg(browser::shown_path(folder_)),
                                  failure->message, false);
                update_buttons();
                update_progress();
                return;
            }
            listed(std::get<browser::Listing>(outcome));
        });
}

void FileBrowserWindow::show_message_page(const QString& title, const QString& text, bool waiting) {
    message_title_->setText(title);
    message_text_->setText(text);
    stop_waiting_button_->setVisible(waiting);
    try_again_button_->setVisible(!waiting);
    pages_->setCurrentIndex(1);
    update_summary();
}

void FileBrowserWindow::listed(const browser::Listing& listing) {
    if (!listing.problem.isEmpty()) {
        show_message_page(tr("%1 cannot be listed.").arg(browser::shown_path(listing.folder)),
                          listing.problem, false);
        update_buttons();
        update_progress();
        return;
    }
    pages_->setCurrentIndex(0);
    if (!choosing()) {
        remember(folder_key, listing.folder);
    }
    if (store_ != nullptr) {
        QStringList recent = store_->value(recent_key).toStringList();
        recent.removeAll(listing.folder);
        recent.prepend(listing.folder);
        while (recent.size() > recent_count) {
            recent.removeLast();
        }
        store_->setValue(recent_key, recent);
    }
    update_places();

    model_->set_listing(listing);
    const FileKind* kind = current_kind();
    const bool any =
        std::any_of(listing.entries.begin(), listing.entries.end(), [&](const FileEntry& entry) {
            return entry.folder || kind == nullptr || kind->takes(entry);
        });
    if (!any && mode_ != Mode::save_file) {
        const int others = static_cast<int>(listing.entries.size());
        const bool images = kind == nullptr || kind->images_only();
        show_message_page(
            images ? tr("No image files in %1.").arg(browser::shown_path(listing.folder))
                   : tr("No files of the kind “%1” in %2.")
                         .arg(kind->name, browser::shown_path(listing.folder)),
            others > 0 || listing.other_files > 0
                ? tr("%n other file(s) are not shown; the choice of the kind at the left of the "
                     "filters shows them.",
                     nullptr, std::max(others, listing.other_files))
                : (listing.subfolders ? tr("The folders below it hold none either.")
                                      : tr("The folder is empty.")),
            false);
    }
    queue_unread();
    update_filter_boxes();
    update_columns(true);
    update_buttons();
    update_progress();
    update_summary();
    restore_visit();
}

void FileBrowserWindow::restore_visit() {
    QStringList selected;
    QString current;
    int scroll = -1;
    if (const auto visit = visits_.constFind(folder_); visit != visits_.constEnd()) {
        selected = visit->selected;
        current = visit->current;
        scroll = visit->scroll;
    }
    if (!select_after_listing_.isEmpty()) {
        // The folder come from by Up, or the folder just made.
        selected = {select_after_listing_};
        current = select_after_listing_;
        scroll = -1;
    }
    select_after_listing_.clear();
    if (selected.isEmpty() && current.isEmpty() && scroll < 0) {
        return;
    }
    QItemSelection selection;
    for (const QString& path : selected) {
        const QModelIndex row = model_->index_of(path);
        if (row.isValid()) {
            selection.select(row, row.siblingAtColumn(FileBrowserModel::column_count - 1));
        }
    }
    if (const QModelIndex row = model_->index_of(current); row.isValid()) {
        table_->selectionModel()->setCurrentIndex(row, QItemSelectionModel::NoUpdate);
    }
    table_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    if (scroll >= 0) {
        // The rows are laid out when the event loop next runs.
        QTimer::singleShot(0, this, [this, scroll, folder = folder_] {
            if (folder == folder_) {
                table_->verticalScrollBar()->setValue(scroll);
            }
        });
    } else if (const QModelIndex row = model_->index_of(current); row.isValid()) {
        table_->scrollTo(row);
    }
}

void FileBrowserWindow::queue_unread() {
    // What the session has read already at once; the rest in the order of the rows, the image
    // files of the kind shown only, the shown ones first.
    // Files that are no images: only what describe_file can tell, and browsing what
    // read_contents can; programs: nothing.
    const FileKind* kind = current_kind();
    std::vector<FileBrowserModel::Read> known;
    std::vector<Pending> more;
    const auto queue = [&](const FileEntry& entry) {
        Reading reading = Reading::header;
        bool wanted = false;
        if (content_ == browser::Content::images) {
            wanted = entry.image || (!choosing() && browser::contents_readable(entry.path));
            reading = entry.image ? Reading::header : Reading::contents;
        } else if (content_ == browser::Content::files) {
            wanted = !entry.image && browser::describable(entry.path);
            reading = Reading::description;
        }
        if (entry.folder || !wanted || queued_.count(entry.path) > 0 ||
            (kind != nullptr && !kind->takes(entry))) {
            return;
        }
        queued_.insert(entry.path);
        const HeaderCache& cache =
            reading == Reading::contents ? contents_cache() : session_cache();
        if (const auto* kept = cache.find(entry.path, entry.size, entry.modified)) {
            known.push_back({entry.path, *kept});
        } else {
            more.push_back({reading, entry.path, entry.size, entry.modified});
        }
    };
    for (const FileEntry* entry : model_->shown_entries()) {
        queue(*entry);
    }
    for (const FileEntry& entry : model_->entries()) {
        queue(entry);
    }
    // pending_ is read from its end: the new files come next, in their order.
    pending_.insert(pending_.end(), more.rbegin(), more.rend());
    to_read_ += static_cast<int>(more.size());
    if (!known.empty()) {
        model_->set_read(known);
    }
    for (int task = in_flight_; task < tasks_at_a_time && !pending_.empty(); ++task) {
        read_next();
    }
}

void FileBrowserWindow::read_next() {
    if (pending_.empty() || stop_->load()) {
        finish_reading_if_done();
        return;
    }
    std::vector<Pending> chunk;
    while (!pending_.empty() && static_cast<int>(chunk.size()) < files_per_task) {
        chunk.push_back(std::move(pending_.back()));
        pending_.pop_back();
    }
    ++in_flight_;
    const int generation = generation_;
    const auto stop = stop_;
    run_in_background<std::vector<ReadResult>>(
        header_pool(), this,
        [chunk = std::move(chunk), stop](const std::function<void(double)>&) {
            std::vector<ReadResult> results;
            for (const Pending& file : chunk) {
                if (stop->load()) {
                    break;
                }
                ReadResult result{
                    file.reading == Reading::contents, file.path, file.size, file.modified, {}};
                try {
                    switch (file.reading) {
                    case Reading::description:
                        result.kept.description = browser::describe_file(file.path);
                        break;
                    case Reading::contents: {
                        browser::FileContents read = browser::read_contents(file.path);
                        result.kept.use = read.use;
                        result.kept.description = std::move(read.description);
                        result.kept.contents = std::move(read.contents);
                        break;
                    }
                    case Reading::header:
                        result.kept.header = browser::read_file_header(file.path);
                        break;
                    }
                } catch (...) {
                    result.kept.problem = failure_from(std::current_exception()).message;
                }
                results.push_back(std::move(result));
            }
            return results;
        },
        [this, generation](Outcome<std::vector<ReadResult>> outcome) {
            auto* results = std::get_if<std::vector<ReadResult>>(&outcome);
            if (results != nullptr) {
                for (const ReadResult& result : *results) {
                    (result.contents ? contents_cache() : session_cache())
                        .keep(result.path, result.size, result.modified, result.kept);
                }
            }
            if (generation != generation_) {
                return;
            }
            --in_flight_;
            if (results != nullptr) {
                std::vector<FileBrowserModel::Read> reads;
                reads.reserve(results->size());
                for (ReadResult& result : *results) {
                    reads.push_back({result.path, std::move(result.kept)});
                }
                read_ += static_cast<int>(reads.size());
                model_->set_read(reads);
                update_filter_boxes();
                update_columns();
            }
            update_progress();
            read_next();
        });
}

void FileBrowserWindow::finish_reading_if_done() {
    if (in_flight_ > 0 || !pending_.empty()) {
        return;
    }
    if (stopped_ && read_ < to_read_) {
        set_notice(tr("Stopped: %1 of %n header(s) read.", nullptr, to_read_).arg(read_));
    }
    update_progress();
    update_buttons();
}

void FileBrowserWindow::stop_reading() {
    if (pending_.empty() && in_flight_ == 0) {
        return;
    }
    stopped_ = true;
    stop_->store(true);
    pending_.clear();
    finish_reading_if_done();
}

void FileBrowserWindow::stop_waiting() {
    if (!listing_) {
        return;
    }
    // The listing still runs; whatever it finds is not shown.
    stop_->store(true);
    ++generation_;
    listing_ = false;
    waiting_ = false;
    waiting_timer_->stop();
    show_message_page(tr("Stopped waiting for %1.").arg(browser::shown_path(folder_)),
                      tr("Try Again lists it again; Back and the places lead elsewhere."), false);
    update_buttons();
    update_progress();
}

bool FileBrowserWindow::reading() const { return listing_ || in_flight_ > 0 || !pending_.empty(); }

bool FileBrowserWindow::waiting() const { return waiting_; }

bool FileBrowserWindow::table_shown() const { return pages_->currentIndex() == 0; }

void FileBrowserWindow::update_progress() {
    const bool headers = in_flight_ > 0 || !pending_.empty();
    progress_->setVisible(headers);
    stop_button_->setVisible(headers);
    progress_->setRange(0, std::max(to_read_, 1));
    progress_->setValue(std::min(read_, to_read_));
    progress_->setToolTip(content_ == browser::Content::images
                              ? tr("%1 of %n header(s) read.", nullptr, to_read_).arg(read_)
                              : tr("%1 of %n file(s) read.", nullptr, to_read_).arg(read_));
}

void FileBrowserWindow::show_footer(int page) {
    footer_->setCurrentIndex(page);
    if (page != replace_page) {
        to_replace_.clear();
    }
    if (page != curve_page) {
        curve_to_import_.clear();
    }
}

void FileBrowserWindow::set_notice(const QString& text) {
    show_footer(messages_page);
    notice_->setText(text);
    notice_->setToolTip(text);
}

void FileBrowserWindow::apply_filters() {
    // Files that are no images have no header to filter or group by: under a kind of them the
    // choices are off, and kept for the images.
    const bool headers = !browsing_other_files();
    for (QComboBox* box : filter_boxes_) {
        box->setEnabled(headers);
    }
    grouping_label_->setEnabled(headers);
    grouping_box_->setEnabled(headers);
    if (content_ == browser::Content::images) {
        const auto grouping =
            headers ? static_cast<Grouping>(grouping_box_->currentData().toInt()) : Grouping::none;
        if (grouping != model_->grouping()) {
            table_->setRootIsDecorated(grouping != Grouping::none);
            model_->set_grouping(grouping);
        }
    }
    browser::Filters filters;
    for (int field = 0; field < browser::field_count; ++field) {
        const QVariant value = filter_boxes_[field]->currentData();
        if (value.isValid() && headers) {
            filters.values[field] = value.toString();
        }
    }
    filters.name = name_field_->text().trimmed();
    if (const FileKind* kind = current_kind(); kind != nullptr && !kind->every_file()) {
        filters.kind = *kind;
    }
    model_->set_filters(filters);
    clear_filters_button_->setEnabled(filters.any());
    if (!listing_ && !folder_.isEmpty()) {
        queue_unread();
        update_progress();
    }
    update_columns();
    update_summary();
}

void FileBrowserWindow::update_filter_boxes() {
    const QString all[browser::field_count] = {tr("All types"), tr("All filters"),
                                               tr("All exposures"), tr("All nights")};
    const QString none[browser::field_count] = {tr("No type"), tr("No filter"), tr("No exposure"),
                                                tr("No date")};
    for (int field = 0; field < browser::field_count; ++field) {
        QComboBox* box = filter_boxes_[field];
        const QVariant chosen = box->currentData();
        const QSignalBlocker blocker(box);
        box->clear();
        box->addItem(all[field]);
        bool found = !chosen.isValid();
        for (const auto& [value, count] :
             browser::field_values(model_->entries(), static_cast<Field>(field))) {
            box->addItem(
                QStringLiteral("%1 (%2)").arg(value.isEmpty() ? none[field] : value).arg(count),
                value);
            if (chosen.isValid() && chosen.toString() == value) {
                box->setCurrentIndex(box->count() - 1);
                found = true;
            }
        }
        if (!found) {
            // A value chosen before the files that have it are read again stays chosen.
            box->addItem(QStringLiteral("%1 (0)").arg(
                             chosen.toString().isEmpty() ? none[field] : chosen.toString()),
                         chosen);
            box->setCurrentIndex(box->count() - 1);
        }
    }
    clear_filters_button_->setEnabled(model_->filters().any());
}

bool FileBrowserWindow::column_shown(int column) const {
    return column >= 0 && column < FileBrowserModel::column_count &&
           !table_->isColumnHidden(column);
}

void FileBrowserWindow::set_column_wanted(int column, bool wanted) {
    if (column <= FileBrowserModel::name_column || column >= FileBrowserModel::column_count) {
        return;
    }
    wanted_columns_[static_cast<std::size_t>(column)] = wanted;
    QStringList kept;
    for (int number = 0; number < FileBrowserModel::column_count; ++number) {
        if (wanted_columns_[static_cast<std::size_t>(number)]) {
            kept << QString::number(number);
        }
    }
    remember(columns_key, kept);
    update_columns();
}

void FileBrowserWindow::update_columns(bool fresh) {
    if (content_ != browser::Content::images || browsing_other_files()) {
        // Files that are no images: the name, what they hold where something does, the size and
        // the date.
        for (int column = 0; column < FileBrowserModel::column_count; ++column) {
            const bool shown =
                column == FileBrowserModel::name_column ||
                column == FileBrowserModel::file_size_column ||
                column == FileBrowserModel::modified_column ||
                (column == FileBrowserModel::contents_column &&
                 (content_ == browser::Content::programs || model_->column_has_values(column)));
            table_->setColumnHidden(column, !shown);
        }
        return;
    }
    // A column the user wants is shown once a file of the folder has a value in it; the name,
    // the type and what the file system gives always are. What a file holds is for requests of
    // other files, and for browsing a kind that lists them besides images.
    const FileKind* kind = current_kind();
    table_->setColumnHidden(FileBrowserModel::contents_column,
                            choosing() || (kind != nullptr && kind->images_only()) ||
                                !model_->column_has_values(FileBrowserModel::contents_column));
    for (int column = 0; column < FileBrowserModel::contents_column; ++column) {
        const bool always = column == FileBrowserModel::name_column ||
                            column == FileBrowserModel::type_column ||
                            column == FileBrowserModel::file_size_column ||
                            column == FileBrowserModel::modified_column ||
                            column == FileBrowserModel::format_column;
        const bool wanted = wanted_columns_[static_cast<std::size_t>(column)];
        const bool shown = wanted && (always || (!fresh && !table_->isColumnHidden(column)) ||
                                      model_->column_has_values(column));
        table_->setColumnHidden(column, !shown);
    }
}

void FileBrowserWindow::arranged() {
    if (model_->grouping() != Grouping::none) {
        for (int row = 0; row < model_->rowCount(); ++row) {
            const QModelIndex group = model_->index(row, 0);
            table_->setFirstColumnSpanned(row, QModelIndex(), true);
            table_->setExpanded(group, collapsed_.count(model_->group_key(group)) == 0);
        }
    }
    update_summary();
    update_buttons();
    update_details();
}

QStringList FileBrowserWindow::selected_files() const {
    return model_->files_of(table_->selectionModel()->selectedRows());
}

QStringList FileBrowserWindow::review_files() const {
    const QStringList chosen = selected_files();
    const QSet<QString> wanted(chosen.begin(), chosen.end());
    QStringList selected;
    QStringList shown;
    for (const FileEntry* entry : model_->shown_entries()) {
        if (entry->folder || !entry->image) {
            continue;
        }
        shown << entry->path;
        if (wanted.contains(entry->path)) {
            selected << entry->path;
        }
    }
    return selected.size() >= 2 ? selected : shown;
}

bool FileBrowserWindow::review_frames() {
    const QStringList files = review_files();
    if (files.size() < 2) {
        return false;
    }
    FrameReviewRequest request;
    request.files = files;
    return FrameReviews::instance().request(request);
}

void FileBrowserWindow::update_summary() {
    if (!table_shown()) {
        summary_->clear();
        return;
    }
    const FileKind* kind = current_kind();
    const QStringList chosen = selected_files();
    std::vector<const FileEntry*> files;
    int all = 0;
    int other_kinds = 0;
    for (const FileEntry& entry : model_->entries()) {
        if (entry.folder) {
            continue;
        }
        if (kind != nullptr && !kind->takes(entry)) {
            ++other_kinds;
        } else {
            ++all;
        }
    }
    if (!chosen.isEmpty()) {
        const QSet<QString> wanted(chosen.begin(), chosen.end());
        for (const FileEntry& entry : model_->entries()) {
            if (wanted.contains(entry.path)) {
                files.push_back(&entry);
            }
        }
    } else {
        for (const FileEntry* entry : model_->shown_entries()) {
            if (!entry->folder) {
                files.push_back(entry);
            }
        }
    }
    const QString summary = browser::files_summary(files);
    const bool images = kind == nullptr || kind->images_only();
    QString head;
    if (!chosen.isEmpty()) {
        head = tr("%n file(s) selected", nullptr, static_cast<int>(files.size()));
    } else if (static_cast<int>(files.size()) == all) {
        head = images ? tr("%n image file(s)", nullptr, all) : tr("%n file(s)", nullptr, all);
    } else {
        head = (images ? tr("%1 of %n image file(s) shown", nullptr, all)
                       : tr("%1 of %n file(s) shown", nullptr, all))
                   .arg(static_cast<int>(files.size()));
    }
    QString text = summary.isEmpty() ? head : head + QStringLiteral(" · ") + summary;
    if (other_kinds > 0) {
        text += QStringLiteral(" · ") +
                tr("%n file(s) of other kinds not listed", nullptr, other_kinds);
    }
    summary_->setText(text);
}

void FileBrowserWindow::update_buttons() {
    back_button_->setEnabled(!back_.isEmpty());
    forward_button_->setEnabled(!forward_.isEmpty());
    QDir above(folder_);
    up_button_->setEnabled(!folder_.isEmpty() && above.cdUp());
    favourite_button_->setEnabled(store_ != nullptr && !folder_.isEmpty());
    const int count = static_cast<int>(selected_files().size());
    review_button_->setEnabled(review_files().size() >= 2);
    switch (mode_) {
    case Mode::browse: {
        // Without an image among them, the files are used as the program uses them.
        const QStringList chosen = selected_files();
        const FileEntry* other = nullptr;
        bool image = false;
        for (const FileEntry& entry : model_->entries()) {
            if (!entry.folder && chosen.contains(entry.path)) {
                image = image || entry.image;
                if (!entry.image && other == nullptr) {
                    other = &entry;
                }
            }
        }
        if (!image && other != nullptr) {
            open_button_->setText(tr("Open"));
            open_button_->setToolTip(use_explanation(*other) + QLatin1Char(' ') +
                                     tr("(Enter or a double click)"));
        } else if (target().isEmpty()) {
            open_button_->setText(tr("Open"));
            open_button_->setToolTip(
                tr("Opens the selected files as images and closes the browser (Enter)."));
        } else {
            open_button_->setText(count == 0 ? tr("Add") : tr("Add %1").arg(count));
            open_button_->setToolTip(tr("Adds the selected files to %1 (Enter); the browser "
                                        "stays open for files of other folders.")
                                         .arg(target_box_->currentText()));
        }
        open_button_->setEnabled(count > 0);
        break;
    }
    case Mode::open_files:
        open_button_->setText(tr("Open"));
        open_button_->setToolTip(tr("Takes the selected files (Enter or a double click)."));
        open_button_->setEnabled(count > 0);
        break;
    case Mode::open_file:
        open_button_->setText(tr("Choose"));
        open_button_->setToolTip(tr("Takes the selected file (Enter or a double click)."));
        open_button_->setEnabled(count == 1);
        break;
    case Mode::choose_folder: {
        const auto selected =
            static_cast<int>(model_->folders_of(table_->selectionModel()->selectedRows()).size());
        open_button_->setText(selected > 1 ? tr("Choose %n Selected Folder(s)", nullptr, selected)
                              : selected == 1 ? tr("Choose Selected Folder")
                                              : tr("Choose This Folder"));
        open_button_->setToolTip(
            selected > 1    ? tr("Takes the selected folders.")
            : selected == 1 ? tr("Takes the selected folder.")
            : several_folders_
                ? tr("Takes the folder shown; a folder of the list is entered by Enter or a "
                     "double click, and several are selected with Ctrl or Shift and a click.")
                : tr("Takes the folder shown; a folder of the list is entered by Enter or a "
                     "double click."));
        open_button_->setEnabled(!folder_.isEmpty());
        break;
    }
    case Mode::save_file:
        open_button_->setText(tr("Save"));
        open_button_->setToolTip(tr("Saves under the name given, in the folder shown (Enter in "
                                    "the name)."));
        open_button_->setEnabled(!folder_.isEmpty() && !checking_);
        break;
    }
}

void FileBrowserWindow::update_targets() {
    const QString chosen = target_box_->currentData().toString();
    const QSignalBlocker blocker(target_box_);
    target_box_->clear();
    target_box_->addItem(tr("Workspace"), QString());
    for (const FileTarget& target : FileTargets::instance().targets()) {
        target_box_->addItem(target.name, target.identifier);
    }
    target_box_->setCurrentIndex(std::max(target_box_->findData(chosen), 0));
    update_buttons();
}

void FileBrowserWindow::set_target(const QString& identifier) {
    update_targets();
    target_box_->setCurrentIndex(std::max(target_box_->findData(identifier), 0));
    update_buttons();
}

QString FileBrowserWindow::target() const { return target_box_->currentData().toString(); }

void FileBrowserWindow::open_selected() {
    const QStringList files = selected_files();
    if (files.isEmpty()) {
        return;
    }
    QSet<QString> others;
    for (const FileEntry& entry : model_->entries()) {
        if (!entry.folder && !entry.image) {
            others.insert(entry.path);
        }
    }
    QStringList images;
    for (const QString& file : files) {
        if (!others.contains(file)) {
            images << file;
        }
    }
    const auto left_out = static_cast<int>(files.size() - images.size());
    if (images.isEmpty()) {
        set_notice(tr("No image file among the %n selected: the program opens FITS, XISF, "
                      "TIFF and camera raw files.",
                      nullptr, left_out));
        return;
    }
    const QString identifier = target();
    if (identifier.isEmpty()) {
        emit open_requested(images);
        if (left_out > 0) {
            // What was left out is said, so the browser stays open.
            set_notice(
                tr("Opened %n image file(s).", nullptr, static_cast<int>(images.size())) +
                QLatin1Char(' ') +
                tr("%n file(s) left out: no image files; open them alone.", nullptr, left_out));
            return;
        }
        // The files are handed over: the browser has done its part.
        emit close_requested();
        return;
    }
    const FileTarget* chosen = FileTargets::instance().target(identifier);
    if (chosen == nullptr) {
        set_notice(tr("The window is closed; choose another target."));
        update_targets();
        return;
    }
    chosen->add(images);
    QString text =
        tr("Added %n file(s) to %1.", nullptr, static_cast<int>(images.size())).arg(chosen->name);
    if (left_out > 0) {
        text += QLatin1Char(' ') + tr("%n file(s) left out: no image files.", nullptr, left_out);
    }
    set_notice(text);
}

browser::FileUse FileBrowserWindow::use_of(const FileEntry& entry) const {
    if (entry.folder || entry.image) {
        return browser::FileUse::none;
    }
    if (entry.state == FileEntry::State::read || !browser::contents_readable(entry.path)) {
        return entry.use;
    }
    // Not read (stopped): what its name says.
    const QString suffix = QFileInfo(entry.path).suffix().toLower();
    if (suffix == QLatin1String(process_icon_extension)) {
        return browser::FileUse::process_icons;
    }
    if (suffix == QStringLiteral("py")) {
        return browser::FileUse::script;
    }
    if (suffix == QStringLiteral("csv") || suffix == QStringLiteral("tsv") ||
        suffix == QStringLiteral("dat")) {
        return browser::FileUse::curve;
    }
    return browser::FileUse::text;
}

QString FileBrowserWindow::use_explanation(const FileEntry& entry) const {
    switch (use_of(entry)) {
    case browser::FileUse::process_icons:
        return tr("Open loads its process icons onto the workspace, as File › Load Process "
                  "Icons does.");
    case browser::FileUse::arrangement:
        return tr("Open loads the arrangement into Preprocessing, as its Load button does.");
    case browser::FileUse::registration_record:
        return tr("Open reads the record in Drizzle Integration, as its Registration Record "
                  "field does.");
    case browser::FileUse::curve:
        return tr("Open imports the curve among the curves of Spectrophotometric Colour "
                  "Calibration, as its Import Curve does, after asking of which kind it is.");
    case browser::FileUse::script:
        return tr("Open opens the process of the script if it is one of the script folder; "
                  "Starbench runs no other script.");
    case browser::FileUse::text:
    case browser::FileUse::none:
        break;
    }
    if (browser::runs_when_opened(entry)) {
        return tr("Starbench has no use for it, and the system would run it: the browser starts "
                  "no programs.");
    }
    return tr("Starbench has no use for it: Open hands it to the system's program for it.");
}

void FileBrowserWindow::use_selected() {
    const QStringList files = selected_files();
    if (files.isEmpty()) {
        return;
    }
    QHash<QString, const FileEntry*> by_path;
    for (const FileEntry& entry : model_->entries()) {
        by_path.insert(entry.path, &entry);
    }
    std::vector<const FileEntry*> chosen;
    for (const QString& file : files) {
        if (const FileEntry* entry = by_path.value(file)) {
            chosen.push_back(entry);
        }
    }
    // Images first, as Open has always done; it names what it leaves out.
    if (std::any_of(chosen.begin(), chosen.end(),
                    [](const FileEntry* entry) { return entry->image; })) {
        open_selected();
        return;
    }
    // Files of process icons together.
    QStringList icons;
    for (const FileEntry* entry : chosen) {
        if (use_of(*entry) == browser::FileUse::process_icons) {
            icons << entry->path;
        }
    }
    const auto left_out = static_cast<int>(files.size() - icons.size());
    if (!icons.isEmpty()) {
        use_files(browser::FileUse::process_icons, icons, 0, left_out);
        return;
    }
    // Else one file: the current one where it is selected.
    const FileEntry* one = model_->entry(table_->currentIndex());
    if (one == nullptr || !files.contains(one->path)) {
        one = chosen.empty() ? nullptr : chosen.front();
    }
    if (one == nullptr) {
        return;
    }
    const browser::FileUse use = use_of(*one);
    const auto others = static_cast<int>(files.size()) - 1;
    if (one->state == FileEntry::State::unread && browser::contents_readable(one->path) &&
        reading()) {
        set_notice(tr("What “%1” holds is still being read; open it again in a moment.")
                       .arg(QFileInfo(one->path).fileName()));
        return;
    }
    switch (use) {
    case browser::FileUse::curve:
        ask_curve_kind(one->path);
        return;
    case browser::FileUse::arrangement:
    case browser::FileUse::registration_record:
    case browser::FileUse::script:
    case browser::FileUse::process_icons:
        use_files(use, {one->path}, 0, others);
        return;
    case browser::FileUse::text:
    case browser::FileUse::none:
        break;
    }
    if (open_with_system(one->path) && others > 0) {
        set_notice(notice_->text() + QLatin1Char(' ') +
                   tr("%n other file(s) left out: open them one at a time.", nullptr, others));
    }
}

void FileBrowserWindow::use_files(browser::FileUse use, const QStringList& files, int option,
                                  int left_out) {
    const auto found = handlers_.find(use);
    QString text = found != handlers_.end() && found->second
                       ? found->second(files, option)
                       : tr("Starbench cannot use “%1” from this window.")
                             .arg(QFileInfo(files.front()).fileName());
    if (left_out > 0) {
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                tr("%n other file(s) left out: open them one kind at a time.", nullptr, left_out);
    }
    set_notice(text);
}

bool FileBrowserWindow::open_with_system(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    const auto found = std::find_if(model_->entries().begin(), model_->entries().end(),
                                    [&](const FileEntry& entry) { return entry.path == path; });
    FileEntry probe;
    probe.path = path;
    probe.program = found != model_->entries().end() && found->program;
    if (browser::runs_when_opened(probe)) {
        set_notice(tr("Starbench has no use for “%1”, and the system would run it: the browser "
                      "starts no programs.")
                       .arg(name));
        return false;
    }
    if (!system_opener()(path)) {
        set_notice(tr("The system has no program to open “%1”.").arg(name));
        return false;
    }
    set_notice(tr("Handed “%1” to the system's program for it.").arg(name));
    return true;
}

void FileBrowserWindow::ask_curve_kind(const QString& path) {
    curve_to_import_ = path;
    curve_question_->setText(tr("Import “%1” as").arg(QFileInfo(path).fileName()));
    curve_question_->setToolTip(browser::shown_path(path));
    footer_->setCurrentIndex(curve_page);
    curve_buttons_.front()->setFocus();
}

void FileBrowserWindow::import_curve(const QString& path, int kind) {
    use_files(browser::FileUse::curve, {path}, kind, 0);
}

void FileBrowserWindow::choose() {
    switch (mode_) {
    case Mode::browse:
        open_selected();
        return;
    case Mode::open_files:
    case Mode::open_file: {
        const QStringList files = selected_files();
        if (files.isEmpty() || (mode_ == Mode::open_file && files.size() != 1)) {
            return;
        }
        if (content_ == browser::Content::programs) {
            const QModelIndex row = model_->index_of(files.front());
            const FileEntry* entry = model_->entry(row);
            const QString why =
                entry != nullptr ? FileBrowserModel::not_runnable_text(*entry) : QString();
            if (!why.isEmpty()) {
                set_notice(
                    tr("“%1” cannot be chosen. %2").arg(QFileInfo(files.front()).fileName(), why));
                return;
            }
        }
        emit chosen(files, kind_box_->currentIndex());
        return;
    }
    case Mode::choose_folder: {
        const QStringList folders = model_->folders_of(table_->selectionModel()->selectedRows());
        if (folder_.isEmpty()) {
            return;
        }
        emit chosen(folders.isEmpty()  ? QStringList{folder_}
                    : several_folders_ ? folders
                                       : QStringList{folders.front()},
                    kind_box_->currentIndex());
        return;
    }
    case Mode::save_file:
        break;
    }
    if (checking_ || folder_.isEmpty()) {
        return;
    }
    const QString name = file_name_field_->text().trimmed();
    const QString problem =
        name_problem(QFileInfo(name).fileName().isEmpty() ? name : QFileInfo(name).fileName());
    if (!problem.isEmpty() && !(name.contains(QLatin1Char('/')) && QDir::isAbsolutePath(name))) {
        set_notice(problem);
        return;
    }
    const QString path = save_path();
    checking_ = true;
    update_buttons();
    run_in_background<SaveCheck>(
        listing_pool(), this,
        [path](const std::function<void(double)>&) { return check_save(path); },
        [this, path](Outcome<SaveCheck> outcome) {
            checking_ = false;
            update_buttons();
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                save_checked(path, failure->message, false);
                return;
            }
            const SaveCheck& check = std::get<SaveCheck>(outcome);
            save_checked(path, check.problem, check.exists);
        });
}

QString FileBrowserWindow::save_path() const {
    QString name = QDir::fromNativeSeparators(file_name_field_->text().trimmed());
    if (name.isEmpty()) {
        return {};
    }
    const FileKind* kind = current_kind();
    if (kind != nullptr && !kind->every_file() && !kind->extension().isEmpty() &&
        !kind->takes(name)) {
        name += QLatin1Char('.') + kind->extension();
    }
    return QDir::cleanPath(QDir::isAbsolutePath(name) ? name : folder_ + QLatin1Char('/') + name);
}

void FileBrowserWindow::save_checked(const QString& path, const QString& problem, bool exists) {
    if (!problem.isEmpty()) {
        set_notice(problem);
        return;
    }
    if (exists && confirm_replace_) {
        to_replace_ = path;
        replace_question_->setText(
            tr("“%1” exists in this folder. Replace it?").arg(QFileInfo(path).fileName()));
        replace_question_->setToolTip(browser::shown_path(path));
        footer_->setCurrentIndex(replace_page);
        replace_button_->setFocus();
        return;
    }
    emit chosen({path}, format_box_->currentIndex());
}

void FileBrowserWindow::update_compression() {
    const auto* kind = current_kind();
    const bool xisf = kind && kind->extension() == QStringLiteral("xisf");
    compress_xisf_->setVisible(offer_compression_ && xisf);
    checksum_xisf_->setVisible(offer_checksums_ && xisf);
}

bool FileBrowserWindow::compress_xisf() const {
    return !compress_xisf_->isHidden() && compress_xisf_->isChecked();
}

bool FileBrowserWindow::checksum_xisf() const {
    return !checksum_xisf_->isHidden() && checksum_xisf_->isChecked();
}

void FileBrowserWindow::format_chosen() {
    update_compression();
    const FileKind* kind = current_kind();
    if (kind == nullptr) {
        return;
    }
    // The extension follows the format: one of a kind offered is replaced, none is added.
    const QString name = file_name_field_->text().trimmed();
    const QString extension = kind->extension();
    if (!name.isEmpty() && !extension.isEmpty() && !kind->takes(name)) {
        const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
        const bool known =
            dot > 0 && std::any_of(kinds_.begin(), kinds_.end(), [&](const FileKind& other) {
                return !other.every_file() && other.takes(name);
            });
        file_name_field_->setText((known ? name.left(dot) : name) + QLatin1Char('.') + extension);
    }
    apply_filters();
}

void FileBrowserWindow::name_typed() {
    // The format follows a typed extension: the first kind that takes the name.
    const QString name = file_name_field_->text().trimmed();
    const FileKind* kind = current_kind();
    if (name.isEmpty() || (kind != nullptr && kind->takes(name))) {
        return;
    }
    for (std::size_t i = 0; i < kinds_.size(); ++i) {
        if (!kinds_[i].every_file() && kinds_[i].takes(name)) {
            const QSignalBlocker blocker(format_box_);
            format_box_->setCurrentIndex(static_cast<int>(i));
            update_compression();
            apply_filters();
            return;
        }
    }
}

void FileBrowserWindow::activated(const QModelIndex& index) {
    const FileEntry* entry = model_->entry(index);
    if (entry == nullptr) {
        return;
    }
    if (entry->folder) {
        show_folder(entry->path);
        return;
    }
    switch (mode_) {
    case Mode::browse:
        use_selected();
        return;
    case Mode::choose_folder:
        return;
    case Mode::save_file:
        file_name_field_->setText(QFileInfo(entry->path).fileName());
        name_typed();
        choose();
        return;
    case Mode::open_files:
    case Mode::open_file:
        choose();
        return;
    }
}

void FileBrowserWindow::current_changed() {
    if (mode_ == Mode::save_file) {
        // A click on a file takes its name.
        const FileEntry* entry = model_->entry(table_->currentIndex());
        if (entry != nullptr && !entry->folder) {
            file_name_field_->setText(QFileInfo(entry->path).fileName());
            name_typed();
            show_footer(messages_page);
        }
    }
    update_details();
}

std::vector<Favourite> FileBrowserWindow::favourites() const {
    return store_ == nullptr ? std::vector<Favourite>() : browser::read_favourites(*store_);
}

void FileBrowserWindow::store_favourites(const std::vector<Favourite>& favourites) {
    if (store_ == nullptr) {
        return;
    }
    browser::write_favourites(*store_, favourites);
    update_places();
}

void FileBrowserWindow::add_favourite(const QString& folder, int place, bool ask_name) {
    const QString cleaned = clean(folder);
    if (store_ == nullptr || cleaned.isEmpty()) {
        return;
    }
    std::vector<Favourite> kept = favourites();
    const auto found = std::find_if(kept.begin(), kept.end(),
                                    [&](const Favourite& entry) { return entry.path == cleaned; });
    int index = 0;
    if (found != kept.end()) {
        index = static_cast<int>(found - kept.begin());
    } else {
        index = place < 0 || place > static_cast<int>(kept.size()) ? static_cast<int>(kept.size())
                                                                   : place;
        kept.insert(kept.begin() + index, Favourite{browser::folder_name(cleaned), cleaned});
        store_favourites(kept);
        check_favourites();
    }
    if (ask_name) {
        // The name is asked for in its place.
        for (QTreeWidgetItemIterator item(places_); *item != nullptr; ++item) {
            if ((*item)->data(0, favourite_role).toInt() == index + 1) {
                places_->setCurrentItem(*item);
                places_->editItem(*item, 0);
                break;
            }
        }
    }
}

void FileBrowserWindow::rename_favourite(int index, const QString& name) {
    std::vector<Favourite> kept = favourites();
    if (index < 0 || index >= static_cast<int>(kept.size())) {
        return;
    }
    const QString trimmed = name.trimmed();
    kept[static_cast<std::size_t>(index)].name =
        trimmed.isEmpty() ? browser::folder_name(kept[static_cast<std::size_t>(index)].path)
                          : trimmed;
    store_favourites(kept);
}

void FileBrowserWindow::remove_favourite(int index) {
    std::vector<Favourite> kept = favourites();
    if (index < 0 || index >= static_cast<int>(kept.size())) {
        return;
    }
    kept.erase(kept.begin() + index);
    store_favourites(kept);
}

void FileBrowserWindow::move_favourite(int index, int steps) {
    std::vector<Favourite> kept = favourites();
    const int to = index + steps;
    if (index < 0 || index >= static_cast<int>(kept.size()) || to < 0 ||
        to >= static_cast<int>(kept.size())) {
        return;
    }
    const Favourite moved = kept[static_cast<std::size_t>(index)];
    kept.erase(kept.begin() + index);
    kept.insert(kept.begin() + to, moved);
    store_favourites(kept);
}

QStringList FileBrowserWindow::missing_favourites() const { return missing_; }

void FileBrowserWindow::check_favourites() {
    // Whether the folders are there asks their drives: on a thread of the browser.
    QStringList paths;
    for (const Favourite& favourite : favourites()) {
        paths << favourite.path;
    }
    if (paths.isEmpty()) {
        return;
    }
    run_in_background<QStringList>(
        listing_pool(), this,
        [paths](const std::function<void(double)>&) {
            QStringList missing;
            for (const QString& path : paths) {
                if (!QFileInfo(path).isDir()) {
                    missing << path;
                }
            }
            return missing;
        },
        [this](Outcome<QStringList> outcome) {
            if (const auto* missing = std::get_if<QStringList>(&outcome)) {
                missing_ = *missing;
                update_places();
            }
        });
}

QStringList FileBrowserWindow::recent_folders() const {
    return store_ == nullptr ? QStringList() : store_->value(recent_key).toStringList();
}

void FileBrowserWindow::update_places() {
    const QSignalBlocker blocker(places_);
    places_->clear();
    const auto add_section = [this](const QString& title, const QString& name) {
        auto* section = new QTreeWidgetItem(places_, {title});
        section->setFlags(Qt::ItemIsEnabled);
        section->setData(0, Qt::AccessibleDescriptionRole, name);
        QFont font = places_->font();
        font.setBold(true);
        section->setFont(0, font);
        section->setForeground(0, muted_text_colour());
        section->setExpanded(true);
        return section;
    };
    const auto add_place = [](QTreeWidgetItem* section, const QString& name, const QString& path) {
        auto* item = new QTreeWidgetItem(section, {name});
        item->setData(0, path_role, path);
        item->setToolTip(0, browser::shown_path(path));
        item->setIcon(0, line_icon(Icon::folder));
        return item;
    };
    QTreeWidgetItem* places = add_section(tr("Places"), QStringLiteral("places"));
    // What the sections above Recent show, so that Recent does not show it again.
    QStringList shown;
    const auto same_folder = [](const QString& path) { return QDir::cleanPath(path); };
    const auto add_known = [&](QTreeWidgetItem* section, const QString& name, const QString& path) {
        shown << same_folder(path);
        return add_place(section, name, path);
    };
    add_known(places, tr("Home"), QDir::homePath());
    // The desktop and the documents folder where the system names them and they are folders
    // of their own: without one, the system gives the home folder.
    const auto add_standard = [&](const QString& name, QStandardPaths::StandardLocation which) {
        const QString path = QStandardPaths::writableLocation(which);
        if (!path.isEmpty() && !shown.contains(same_folder(path)) && QFileInfo(path).isDir()) {
            add_known(places, name, path);
        }
    };
    add_standard(tr("Desktop"), QStandardPaths::DesktopLocation);
    add_standard(tr("Documents"), QStandardPaths::DocumentsLocation);
    if (store_ != nullptr) {
        const QString opened = remembered_file_folder(*store_);
        if (!opened.isEmpty()) {
            add_known(places, tr("Opened Last"), opened);
        }
    }
    QTreeWidgetItem* favourites_section =
        add_section(tr("Favourites"), QStringLiteral("favourites"));
    favourites_section->setToolTip(0, tr("Folders you keep at hand: add one by the button beside "
                                         "the path (Ctrl+D), the menu of a folder, or by "
                                         "dragging a folder or the path here."));
    const std::vector<Favourite> kept = favourites();
    for (std::size_t i = 0; i < kept.size(); ++i) {
        QTreeWidgetItem* item = add_known(favourites_section, kept[i].name, kept[i].path);
        item->setData(0, favourite_role, static_cast<int>(i) + 1);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        if (missing_.contains(kept[i].path)) {
            item->setForeground(0, muted_text_colour());
            item->setIcon(0, line_icon(Icon::warning));
            item->setToolTip(0, tr("%1 is not there: a drive that is not plugged in, or a folder "
                                   "moved or renamed. It stays among the Favourites.")
                                    .arg(browser::shown_path(kept[i].path)));
        }
    }
    if (kept.empty()) {
        auto* hint = new QTreeWidgetItem(favourites_section, {tr("Drop folders here")});
        hint->setFlags(Qt::ItemIsEnabled);
        hint->setForeground(0, muted_text_colour());
        hint->setToolTip(0, favourites_section->toolTip(0));
    }
    // Recent: the folders visited that no row above leads to already.
    QStringList recent;
    for (const QString& folder : recent_folders()) {
        if (!shown.contains(same_folder(folder))) {
            recent << folder;
        }
    }
    if (!recent.isEmpty()) {
        QTreeWidgetItem* section = add_section(tr("Recent"), QStringLiteral("recent"));
        for (const QString& folder : recent) {
            add_place(section, browser::folder_name(folder), folder);
        }
    }
    if (!drives_.isEmpty()) {
        QTreeWidgetItem* section = add_section(tr("Drives"), QStringLiteral("drives"));
        for (const QString& drive : drives_) {
            add_place(section, browser::shown_path(drive), drive);
        }
    }
    places_->expandAll();
}

void FileBrowserWindow::place_edited(QTreeWidgetItem* item) {
    const int index = item->data(0, favourite_role).toInt() - 1;
    if (index < 0) {
        return;
    }
    const QString name = item->text(0);
    // Stored after the editor has closed, since storing makes the list anew.
    QTimer::singleShot(0, this, [this, index, name] { rename_favourite(index, name); });
}

void FileBrowserWindow::find_drives() {
    // Asking a drive for its state can wait for a network drive: on a thread of the browser.
    run_in_background<QStringList>(
        listing_pool(), this,
        [](const std::function<void(double)>&) {
            QStringList roots;
            for (const QStorageInfo& volume : QStorageInfo::mountedVolumes()) {
                if (volume.isValid() && user_volume(volume) && !roots.contains(volume.rootPath())) {
                    roots << volume.rootPath();
                }
            }
            std::sort(roots.begin(), roots.end());
            return roots;
        },
        [this](Outcome<QStringList> outcome) {
            if (const auto* roots = std::get_if<QStringList>(&outcome)) {
                drives_ = *roots;
                update_places();
            }
        });
}

void FileBrowserWindow::show_places_menu(const QPoint& position) {
    QTreeWidgetItem* item = places_->itemAt(position);
    if (item == nullptr || item->data(0, path_role).toString().isEmpty()) {
        return;
    }
    const QString path = item->data(0, path_role).toString();
    const int index = item->data(0, favourite_role).toInt() - 1;
    QMenu menu(this);
    if (index >= 0) {
        const int count = static_cast<int>(favourites().size());
        menu.addAction(tr("Rename"), this, [this, item] { places_->editItem(item, 0); });
        menu.addAction(tr("Remove from Favourites"), this,
                       [this, index] { remove_favourite(index); });
        menu.addAction(tr("Move Up"), this, [this, index] { move_favourite(index, -1); })
            ->setEnabled(index > 0);
        menu.addAction(tr("Move Down"), this, [this, index] { move_favourite(index, 1); })
            ->setEnabled(index + 1 < count);
    } else if (store_ != nullptr) {
        const std::vector<Favourite> kept = favourites();
        const bool known = std::any_of(kept.begin(), kept.end(),
                                       [&](const Favourite& entry) { return entry.path == path; });
        if (!known) {
            menu.addAction(tr("Add to Favourites"), this,
                           [this, path] { add_favourite(path, -1, true); });
        }
    }
    menu.addAction(tr("Copy Path"), this,
                   [path] { QApplication::clipboard()->setText(browser::shown_path(path)); });
    menu.exec(places_->viewport()->mapToGlobal(position));
}

void FileBrowserWindow::show_table_menu(const QPoint& position) {
    const QModelIndex index = table_->indexAt(position);
    const FileEntry* entry = model_->entry(index);
    QMenu menu(this);
    const QStringList files = selected_files();
    if (!files.isEmpty()) {
        menu.addAction(open_button_->text(), this, [this] {
            if (choosing()) {
                choose();
            } else {
                use_selected();
            }
        });
        if (!choosing() && !target().isEmpty()) {
            menu.addAction(tr("Open as Images"), this,
                           [this, files] { emit open_requested(files); });
        }
        // A file that is no image: the kinds of a curve, and the system's program for it.
        if (!choosing() && entry != nullptr && !entry->folder && !entry->image) {
            const QString path = entry->path;
            if (use_of(*entry) == browser::FileUse::curve) {
                for (std::size_t i = 0; i < std::size(curve_kinds); ++i) {
                    const int kind = curve_kinds[i];
                    menu.addAction(tr("Import as %1").arg(curve_buttons_[i]->text()), this,
                                   [this, path, kind] { import_curve(path, kind); });
                }
            }
            if (!browser::runs_when_opened(*entry)) {
                QAction* system = menu.addAction(tr("Open with the System's Program"), this,
                                                 [this, path] { open_with_system(path); });
                system->setObjectName(QStringLiteral("open_with_system"));
            }
        }
        if (!choosing() && review_files().size() >= 2) {
            menu.addAction(tr("Review Frames..."), this, [this] { review_frames(); })
                ->setObjectName(QStringLiteral("review_frames"));
        }
        menu.addAction(files.size() == 1 ? tr("Copy Path") : tr("Copy Paths"), this, [files] {
            QStringList shown;
            for (const QString& file : files) {
                shown << browser::shown_path(file);
            }
            QApplication::clipboard()->setText(shown.join(QLatin1Char('\n')));
        });
        menu.addSeparator();
    }
    const bool on_folder = entry != nullptr && entry->folder;
    const QString folder = on_folder ? entry->path : folder_;
    if (!folder.isEmpty() && store_ != nullptr) {
        const std::vector<Favourite> kept = favourites();
        const auto found = std::find_if(kept.begin(), kept.end(), [&](const Favourite& kept_one) {
            return kept_one.path == folder;
        });
        if (found == kept.end()) {
            menu.addAction(on_folder ? tr("Add to Favourites")
                                     : tr("Add This Folder to Favourites"),
                           this, [this, folder] { add_favourite(folder, -1, true); });
        } else {
            const int at = static_cast<int>(found - kept.begin());
            menu.addAction(on_folder ? tr("Remove from Favourites")
                                     : tr("Remove This Folder from Favourites"),
                           this, [this, at] { remove_favourite(at); });
        }
        menu.addSeparator();
    }
    if (new_folder_button_->isVisible()) {
        menu.addAction(tr("New Folder..."), this, &FileBrowserWindow::start_new_folder);
        menu.addSeparator();
    }
    menu.addAction(tr("Back"), this, &FileBrowserWindow::go_back)->setEnabled(!back_.isEmpty());
    menu.addAction(tr("Forward"), this, &FileBrowserWindow::go_forward)
        ->setEnabled(!forward_.isEmpty());
    menu.addAction(tr("Up"), this, &FileBrowserWindow::go_up)->setEnabled(up_button_->isEnabled());
    menu.exec(table_->viewport()->mapToGlobal(position));
}

void FileBrowserWindow::show_header_menu(const QPoint& position) {
    if (content_ != browser::Content::images) {
        // The columns of files that are no images are fixed.
        return;
    }
    QMenu menu(this);
    for (int column = FileBrowserModel::name_column + 1; column < FileBrowserModel::contents_column;
         ++column) {
        QAction* action = menu.addAction(FileBrowserModel::column_title(column));
        action->setCheckable(true);
        action->setChecked(wanted_columns_[static_cast<std::size_t>(column)]);
        connect(action, &QAction::toggled, this,
                [this, column](bool on) { set_column_wanted(column, on); });
        if (column + 1 == FileBrowserModel::first_optional_column) {
            menu.addSeparator();
        }
    }
    menu.exec(table_->header()->mapToGlobal(position));
}

bool FileBrowserWindow::dismiss_footer() {
    if (footer_->currentIndex() == messages_page) {
        return false;
    }
    show_footer(messages_page);
    (mode_ == Mode::save_file ? static_cast<QWidget*>(file_name_field_) : table_)->setFocus();
    return true;
}

void FileBrowserWindow::start_new_folder() {
    if (folder_.isEmpty()) {
        return;
    }
    new_folder_field_->setText(tr("New Folder"));
    new_folder_field_->selectAll();
    footer_->setCurrentIndex(new_folder_page);
    new_folder_field_->setFocus();
}

bool FileBrowserWindow::make_folder(const QString& name) {
    if (folder_.isEmpty() || checking_) {
        return false;
    }
    const QString problem = name_problem(name);
    if (!problem.isEmpty()) {
        set_notice(problem);
        return false;
    }
    const QString path = QDir::cleanPath(folder_ + QLatin1Char('/') + name);
    const bool known = std::any_of(
        model_->entries().begin(), model_->entries().end(),
        [&](const FileEntry& entry) { return entry.path.compare(path, Qt::CaseInsensitive) == 0; });
    if (known) {
        set_notice(tr("“%1” exists already in this folder.").arg(name));
        return false;
    }
    checking_ = true;
    show_footer(messages_page);
    notice_->setText(tr("Making “%1”...").arg(name));
    const QString folder = folder_;
    run_in_background<QString>(
        listing_pool(), this,
        [folder, name](const std::function<void(double)>&) {
            const QFileInfo place(folder);
            if (QFileInfo::exists(folder + QLatin1Char('/') + name)) {
                return tr("“%1” exists already in this folder.").arg(name);
            }
            if (!place.isWritable()) {
                return tr("You have no right to make folders in %1.")
                    .arg(browser::shown_path(folder));
            }
            if (!QDir(folder).mkdir(name)) {
                return tr("“%1” cannot be made in %2.").arg(name, browser::shown_path(folder));
            }
            return QString();
        },
        [this, folder, path, name](Outcome<QString> outcome) {
            checking_ = false;
            update_buttons();
            const QString refusal = std::holds_alternative<Failure>(outcome)
                                        ? std::get<Failure>(outcome).message
                                        : std::get<QString>(outcome);
            if (!refusal.isEmpty()) {
                set_notice(refusal);
                return;
            }
            set_notice(tr("Made the folder “%1”.").arg(name));
            if (folder == folder_) {
                visits_.remove(folder_);
                reload();
                select_after_listing_ = path;
            }
        });
    return true;
}

void FileBrowserWindow::update_details() {
    if (!details_button_->isChecked() || content_ != browser::Content::images) {
        preview_->show_file({}, 0, 0, false);
        return;
    }
    while (details_form_->rowCount() > 0) {
        details_form_->removeRow(0);
    }
    const FileEntry* entry = model_->entry(table_->currentIndex());
    // Browsing, a file that is no image shows what it holds in the place of the preview.
    const bool other = !choosing() && entry != nullptr && !entry->folder && !entry->image;
    preview_->setVisible(preview_button_->isChecked() && !other);
    contents_view_->setVisible(other && !entry->contents.isEmpty());
    if (other && contents_view_->toPlainText() != entry->contents) {
        contents_view_->setPlainText(entry->contents);
    }
    if (preview_button_->isChecked()) {
        if (entry != nullptr && !entry->folder) {
            preview_->show_file(entry->path, entry->size, entry->modified, entry->image);
        } else {
            preview_->show_file({}, 0, 0, false);
        }
    }
    // One line each, cut where the pane is narrow and whole in the tooltip; sentences wrap.
    const auto add = [this](const QString& label, const QString& value,
                            Qt::TextElideMode mode = Qt::ElideRight) {
        if (value.isEmpty()) {
            return;
        }
        details_form_->addRow(label, new ValueLabel(value, mode));
    };
    const auto add_sentences = [this](const QString& label, const QString& value) {
        if (value.isEmpty()) {
            return;
        }
        auto* shown = new QLabel(value);
        shown->setWordWrap(true);
        shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
        shown->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        details_form_->addRow(label, shown);
    };
    if (entry == nullptr) {
        add(tr("Folder"), browser::shown_path(folder_), Qt::ElideMiddle);
        return;
    }
    const QFileInfo info(entry->path);
    const auto modified = QDateTime::fromMSecsSinceEpoch(entry->modified)
                              .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    add(tr("Name"), info.fileName(), Qt::ElideMiddle);
    if (other) {
        const browser::FileUse use = use_of(*entry);
        if (use != browser::FileUse::none) {
            add(tr("Kind"), browser::use_text(use));
        } else {
            add_sentences(tr("Kind"), tr("Not an image file: the program reads FITS, XISF, "
                                         "TIFF and camera raw files."));
        }
        add_sentences(tr("Holds"), entry->description);
        add_sentences(tr("Open"), use_explanation(*entry));
        add(tr("Folder"), browser::shown_path(info.absolutePath()), Qt::ElideMiddle);
        add(tr("Modified"), modified);
        add(tr("File size"),
            QLocale::c().formattedDataSize(entry->size, 1, QLocale::DataSizeSIFormat));
        return;
    }
    if (entry->folder || !entry->image) {
        add(tr("Folder"), browser::shown_path(info.absolutePath()), Qt::ElideMiddle);
        add(tr("Modified"), modified);
        if (!entry->folder) {
            add(tr("File size"),
                QLocale::c().formattedDataSize(entry->size, 1, QLocale::DataSizeSIFormat));
            add_sentences(tr("Kind"), tr("Not an image file: the program reads FITS, XISF, "
                                         "TIFF and camera raw files."));
        }
        return;
    }
    if (entry->state == FileEntry::State::failed) {
        add_sentences(tr("Problem"), entry->problem);
    }
    if (entry->header) {
        // What a frame is checked for first, on top: type, target, filter, exposure, when, the
        // camera's settings, size, optics, the pattern, the solution and what differs.
        const browser::FileHeader& header = *entry->header;
        const auto& frame = header.frame;
        const auto number = [](const std::optional<double>& value) {
            return value ? preprocessing::number_text(*value) : QString();
        };
        add(tr("Type"), browser::type_text(header));
        add(tr("Object"), frame.object);
        add(tr("Filter"), frame.filter);
        if (frame.exposure) {
            add(tr("Exposure"), frame.exposure_from_name
                                    ? tr("%1 (from the file name)")
                                          .arg(preprocessing::exposure_text(*frame.exposure))
                                    : preprocessing::exposure_text(*frame.exposure));
        }
        add(tr("Began"), header.local_time);
        add(tr("Night"), frame.night ? preprocessing::night_text(*frame.night) : QString());
        add(tr("Temperature"),
            frame.temperature ? preprocessing::temperature_text(*frame.temperature) : QString());
        add(tr("Gain / offset"), browser::gain_offset_text(header));
        add(tr("Binning"), preprocessing::binning_text(frame));
        add(tr("Size"), browser::size_text(header));
        add(tr("Camera"), header.camera);
        QString optics = header.telescope;
        if (header.focal_length) {
            const QString focal = tr("%1 mm").arg(number(header.focal_length));
            optics = optics.isEmpty() ? focal : optics + QStringLiteral(" · ") + focal;
        }
        add(tr("Telescope"), optics);
        add(tr("Bayer pattern"), header.bayer_pattern);
        add(tr("Solution"), header.solved ? tr("Astrometric solution in the header") : tr("None"));
        add_sentences(tr("Differs"), entry->deviation_text);
        add(tr("Readout mode"), frame.readout_mode);
        add(tr("Frames"), number(frame.combined));
        add(tr("Pixel size"),
            header.pixel_size ? tr("%1 µm").arg(number(header.pixel_size)) : QString());
        // What an XISF file holds: a project opens with its layers, a file of several images
        // with a window for each.
        add(tr("Format"), header.project ? tr("Starbench project (XISF with layers)")
                          : frame.format == FileFormat::xisf ? tr("XISF, flat picture")
                                                             : format_text(frame.format));
        if (header.image_count > 1) {
            // Of FITS and TIFF files only the first image can be read (list_images).
            const auto count = static_cast<int>(header.image_count);
            add(tr("Images"),
                frame.format == FileFormat::fits || frame.format == FileFormat::tiff
                    ? tr("%n image(s); this describes the first, the only one Open opens", nullptr,
                         count)
                    : tr("%n image(s); this describes the first, and Open opens each", nullptr,
                         count));
        }
        add(tr("Samples"), browser::sample_format_text(frame.sample_format));
    }
    add(tr("Folder"), browser::shown_path(info.absolutePath()), Qt::ElideMiddle);
    if (entry->header) {
        // When the file says it was written (DATE, XISF:CreationTime), above when the file
        // system says the file changed: a copy changes the one and not the other.
        add(tr("Written"), entry->header->written);
    }
    add(tr("Modified"), modified);
    add(tr("File size"), QLocale::c().formattedDataSize(entry->size, 1, QLocale::DataSizeSIFormat));
}

} // namespace starbench::app
