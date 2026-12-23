// SPDX-License-Identifier: GPL-3.0-or-later

// The File Browser (File › Browse Files...): a tool window that lists the image files of a folder
// with what their headers say (type, object, filter, exposure, date, temperature, gain and
// offset, binning, size, astrometric solution), so that frames can be told apart before they are
// opened or added to a window of frames. The same window, in a choosing mode, is what the program
// shows where it asks for files or a folder (file_dialogs.h).
//
// From top to bottom: a row with Back, Forward and Up, the path of the folder (typed folders are
// completed), Add to Favourites, Reload, and the switches Subfolders, Hidden Files, Details and
// Preview; a row of filters (the kind of file, Type, Filter, Exposure and Night, each with the
// counts of its values, a part of the name, Clear Filters) and the grouping; the places at the
// left (Places, Favourites, Recent, Drives), the table and, with Details (on unless the user
// switched it off), the preview of the current file and what its header gave at the right; at
// the bottom the summary of the files shown or selected, then a row with the progress of reading
// and its messages, and the buttons: the target (To: the workspace or an open window of frames)
// and Open or Add when browsing, Cancel and the button of the request when choosing. To save,
// a row above it takes the name and the format.
//
// Folders visited are a history: Back and Forward (the buttons, Alt+Left and Alt+Right, and the
// mouse's side buttons anywhere in the window) go through it, and a folder returned to gets back
// its selection and scroll position; Up (Alt+Up, Backspace in the list) goes to the folder above
// with the folder come from selected.
//
// The folder is listed and the headers are read on threads of their own, never on the thread of
// the window: a folder on a network drive that does not answer leaves the window usable. When the
// listing has not answered after a moment, the window says so and offers Stop Waiting; reading
// headers can be stopped with Stop. Headers are read in the order of the rows, at most a few
// files at a time, only of image files of the kind shown, and kept for the session
// (HeaderCache): a folder shown again is read only for files that changed. Nothing is written
// into the folders shown but a folder the user makes with New Folder; nothing of a file is read
// beyond its header but the rows of its preview.
//
// Opening a folder row, or Enter and a double click on it, goes into the folder; on files they
// open the selected files (and the window closes) or add them to the target (and it stays open
// for files of other folders), or, choosing, choose them. Rows are dragged out as files and
// folders, so that they can be dropped onto the workspace, a window of frames or the Favourites.
//
// A request for files that are no images (browser::Content::files) shows name, what the file
// holds, size and date, without the filters of headers, the grouping, the details and the
// preview; no header is read. A request for a program (browser::Content::programs) lists the
// files the system can run by default, the others muted under All files, and refuses to choose
// one of them with the reason.
//
// Browsing, the window is also the program's way to its own files that are no images. Its kinds
// (browser::browse_kinds) are All image files (the default) and each format, then process icons,
// scripts, arrangements and registration records, curves, texts and logs, and All files. Of the
// files that are no images of the kind shown it reads what they hold (browser::read_contents)
// instead of a header: the Contents column says it in a few words, and the details show it at
// length (the icons, the frames, the points, the first lines) in the place of the preview. Under
// a kind without images the columns are those of files (name, contents, size, date) and the
// filters of headers and the grouping are off. Opening (Enter, a double click, Open, the menu)
// does with a file what the program does with it elsewhere, by the main window's handlers
// (set_use_handler): images open or are added as always, files of process icons load their icons
// onto the workspace, an arrangement goes into Preprocessing, a registration record into Drizzle
// Integration, a curve is imported after the footer asked of which kind it is, a script of the
// script folder opens its process. A selection opens its images, else its files of process icons,
// else the current file, and names what it left out. A file the program has no use for (a text,
// a log, a PDF) is handed to the system's program for it; the menu offers that for every file
// that is no image, except a program or a file the system would run, which the browser never
// starts. Nothing is ever written, moved or deleted by these.

#pragma once

#include "file_browser_files.h"

#include <QHash>
#include <QPointer>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSplitter;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;
class QFormLayout;

namespace starbench::app {

class FileBrowserPreview;
class SteadyText;

namespace browser {
class FileBrowserModel;
}

class FileBrowserWindow : public QWidget {
    Q_OBJECT

  public:
    /// What the window is for: browsing (the tool window), or answering a request for image
    /// files to open (several, or one), a folder, or a file to save to.
    enum class Mode { browse, open_files, open_file, choose_folder, save_file };

    /// A request of a choosing mode.
    struct Request {
        Mode mode = Mode::open_files;
        /// The folder it starts in; to save, the file proposed (its folder and name). Empty for
        /// the folder the browser showed last.
        QString start;
        /// The kinds offered, in the order of the request; empty for the browser's own
        /// (browser::image_kinds).
        std::vector<browser::FileKind> kinds;
        /// The kind chosen at first.
        int kind = 0;
        /// Whether a file to save that exists asks before it is replaced.
        bool confirm_replace = true;
        /// For choose_folder: whether several folders of the list may be chosen at once.
        bool several = false;
        /// What the files asked for are: images, other files, or a program.
        browser::Content content = browser::Content::images;
        std::optional<bool> compress_xisf = {};
        std::optional<bool> checksum_xisf = {};
    };

    /// Lists a folder (list_folder with every file unless a test gives another).
    using Lister = std::function<browser::Listing(const QString& folder, bool subfolders,
                                                  bool hidden, const std::atomic<bool>& stop)>;

    /// store keeps the folder, the favourites and recent folders, the columns and the switches;
    /// it may be null.
    explicit FileBrowserWindow(QSettings* store, QWidget* parent = nullptr);
    ~FileBrowserWindow() override;

    /// What the main window does with the files of a use when browsing: it gets the files and,
    /// for a curve, the kind chosen (a starbench::CurveKind as a number, or colour_sensor_kind),
    /// and gives back what the browser says about it in its footer. Without a handler the browser
    /// says it cannot.
    using UseHandler = std::function<QString(const QStringList& files, int option)>;
    /// Beside the numbers of CurveKind: a curve of the kind filter that is the response of a
    /// colour sensor's channel (CurveResponse::colour_sensor).
    static constexpr int colour_sensor_kind = 3;
    void set_use_handler(browser::FileUse use, UseHandler handler);
    /// Hands a file to the system's program for it; QDesktopServices::openUrl unless a test
    /// replaces it. An empty function restores that; the one replaced is given back.
    using SystemOpener = std::function<bool(const QString& path)>;
    static SystemOpener set_system_opener(SystemOpener opener);

    /// Makes the window answer a request, and shows its starting folder.
    void set_request(const Request& request);
    [[nodiscard]] Mode mode() const noexcept { return mode_; }
    [[nodiscard]] browser::Content content() const noexcept { return content_; }

    /// Shows the folder, after the one shown in the history of Back.
    void show_folder(const QString& folder);
    /// The folder shown, absolute, with '/' as separator.
    [[nodiscard]] const QString& folder() const noexcept { return folder_; }
    /// Where the window starts: the folder shown last, else the folder of the image opened
    /// last, else the home folder.
    [[nodiscard]] QString starting_folder() const;

    void go_back();
    void go_forward();
    void go_up();
    void reload();

    /// The target of Open: empty for the workspace, else the identifier of a window of frames
    /// (file_targets.h). One that is not open leaves the workspace chosen.
    void set_target(const QString& identifier);
    [[nodiscard]] QString target() const;

    /// Opens the selected image files, or adds them to the target; names what it left out.
    void open_selected();
    /// What opening does when browsing: the images of the selection as open_selected, else its
    /// files of process icons, else the current file (or the first selected) by its use.
    void use_selected();
    /// The image files Review... opens Frame Review on: those selected when two or more are,
    /// else every image file shown, in the order of the list.
    [[nodiscard]] QStringList review_files() const;
    /// Opens Frame Review on review_files(); false where there are fewer than two.
    bool review_frames();
    /// Hands the file to the system's program (set_system_opener), unless the system would run
    /// it; says in the footer what happened. Returns whether it was handed over.
    bool open_with_system(const QString& path);
    /// Asks in the footer of which kind the curve file is; import_curve imports it as that kind.
    void ask_curve_kind(const QString& path);
    void import_curve(const QString& path, int kind);
    /// Browsing: chooses the kind of browse_kinds.
    void set_browse_kind(browser::BrowseKind kind);
    /// What the primary button does in a choosing mode: chooses the selected files, the folder,
    /// or the file named (after the checks and the question of a file that exists).
    void choose();
    /// Stops reading headers.
    void stop_reading();
    /// Gives up waiting for the folder to be listed.
    void stop_waiting();

    void set_subfolders(bool subfolders);
    void set_hidden_files(bool hidden);
    void set_details(bool details);
    void set_preview(bool preview);
    /// Chooses the kind of file shown, by its place in the choice.
    void set_kind(int kind);
    [[nodiscard]] int kind() const;
    [[nodiscard]] QStringList recent_folders() const;

    /// The Favourites, in the user's order.
    [[nodiscard]] std::vector<browser::Favourite> favourites() const;
    /// Adds a folder to the Favourites at place (-1: at the end) under its folder's name, unless
    /// it is one already; with ask_name, its name is then edited in place.
    void add_favourite(const QString& folder, int place = -1, bool ask_name = false);
    void rename_favourite(int index, const QString& name);
    void remove_favourite(int index);
    /// Moves a favourite by steps (-1 up, 1 down).
    void move_favourite(int index, int steps);
    /// The favourites whose folder was not found when they were last looked at.
    [[nodiscard]] QStringList missing_favourites() const;

    /// Leaves the question of a new folder's name or of replacing a file, if one is asked;
    /// false when none was.
    bool dismiss_footer();
    /// Asks in the window for the name of a new folder in the folder shown.
    void start_new_folder();
    /// Makes the folder of that name, or says why it cannot be made; false then.
    bool make_folder(const QString& name);

    /// Whether the folder is being listed or headers are being read.
    [[nodiscard]] bool reading() const;
    /// Whether a check of a file to save is running.
    [[nodiscard]] bool checking() const noexcept { return checking_; }
    /// Whether the window says that the folder has not answered.
    [[nodiscard]] bool waiting() const;
    /// Whether the table is shown (else a message about the folder is).
    [[nodiscard]] bool table_shown() const;

    /// For tests: another way to list folders, and the time before the window says that the
    /// folder has not answered (2 s).
    void set_lister(Lister lister);
    void set_waiting_delay(int milliseconds);
    /// The headers kept for the session; clear_header_cache forgets them.
    [[nodiscard]] static std::size_t cached_headers();
    static void clear_header_cache();

    [[nodiscard]] browser::FileBrowserModel& model() const noexcept { return *model_; }
    [[nodiscard]] QTreeView* table() const noexcept { return table_; }
    [[nodiscard]] QLineEdit* path_field() const noexcept { return path_field_; }
    [[nodiscard]] QComboBox* filter_box(browser::Field field) const;
    [[nodiscard]] QComboBox* kind_box() const noexcept { return kind_box_; }
    [[nodiscard]] QLineEdit* name_field() const noexcept { return name_field_; }
    [[nodiscard]] QComboBox* grouping_box() const noexcept { return grouping_box_; }
    [[nodiscard]] QPushButton* details_button() const noexcept { return details_button_; }
    [[nodiscard]] QPushButton* preview_button() const noexcept { return preview_button_; }
    [[nodiscard]] QComboBox* target_box() const noexcept { return target_box_; }
    [[nodiscard]] QPushButton* open_button() const noexcept { return open_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QPushButton* new_folder_button() const noexcept { return new_folder_button_; }
    [[nodiscard]] QLineEdit* new_folder_field() const noexcept { return new_folder_field_; }
    [[nodiscard]] QLineEdit* file_name_field() const noexcept { return file_name_field_; }
    [[nodiscard]] bool compress_xisf() const;
    [[nodiscard]] bool checksum_xisf() const;
    [[nodiscard]] QComboBox* format_box() const noexcept { return format_box_; }
    [[nodiscard]] QPushButton* replace_button() const noexcept { return replace_button_; }
    [[nodiscard]] QPushButton* stop_button() const noexcept { return stop_button_; }
    [[nodiscard]] QPushButton* stop_waiting_button() const noexcept { return stop_waiting_button_; }
    [[nodiscard]] SteadyText* summary() const noexcept { return summary_; }
    [[nodiscard]] QLabel* message() const noexcept { return message_title_; }
    [[nodiscard]] QLabel* notice() const noexcept { return notice_; }
    [[nodiscard]] QTreeWidget* places() const noexcept { return places_; }
    [[nodiscard]] QScrollArea* details() const noexcept { return details_; }
    [[nodiscard]] QWidget* details_pane() const noexcept { return details_pane_; }
    [[nodiscard]] FileBrowserPreview* preview() const noexcept { return preview_; }
    /// What a file that is no image holds, in the place of the preview when browsing.
    [[nodiscard]] QPlainTextEdit* contents_view() const noexcept { return contents_view_; }
    /// The buttons of the question of a curve's kind, by CurveKind as a number and
    /// colour_sensor_kind.
    [[nodiscard]] QPushButton* curve_kind_button(int kind) const;
    [[nodiscard]] QToolButton* back_button() const noexcept { return back_button_; }
    [[nodiscard]] QToolButton* forward_button() const noexcept { return forward_button_; }
    [[nodiscard]] QToolButton* up_button() const noexcept { return up_button_; }
    [[nodiscard]] QToolButton* favourite_button() const noexcept { return favourite_button_; }
    /// Whether the column is shown.
    [[nodiscard]] bool column_shown(int column) const;
    void set_column_wanted(int column, bool wanted);

  signals:
    /// Open with the workspace as target.
    void open_requested(const QStringList& files);
    /// Open has handed the files over: the tool window closes.
    void close_requested();
    /// A choosing mode chose these paths, of the kind at this place of the request's kinds.
    void chosen(const QStringList& paths, int kind);
    /// A choosing mode was cancelled (Cancel).
    void cancelled();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    /// What is read of a file: its header, what it holds for a request (describe_file), or what
    /// it holds when browsing (read_contents).
    enum class Reading { header, description, contents };
    struct Pending {
        Reading reading = Reading::header;
        QString path;
        std::int64_t size = 0;
        std::int64_t modified = 0;
    };
    /// What a folder showed when it was left: given back when it is shown again.
    struct Visit {
        QString current;
        QStringList selected;
        int scroll = 0;
    };

    [[nodiscard]] bool choosing() const noexcept { return mode_ != Mode::browse; }
    void navigate(const QString& folder);
    void listed(const browser::Listing& listing);
    void restore_visit();
    void show_message_page(const QString& title, const QString& text, bool waiting);
    void queue_unread();
    void read_next();
    void finish_reading_if_done();
    void update_kinds();
    void update_filter_boxes();
    void update_columns(bool fresh = false);
    void update_summary();
    void update_buttons();
    void update_targets();
    void update_details();
    void update_places();
    void update_progress();
    void apply_filters();
    void arranged();
    void activated(const QModelIndex& index);
    void current_changed();
    void show_table_menu(const QPoint& position);
    void show_header_menu(const QPoint& position);
    void show_places_menu(const QPoint& position);
    void place_edited(QTreeWidgetItem* item);
    void check_favourites();
    void store_favourites(const std::vector<browser::Favourite>& favourites);
    void remember(const QString& key, const QVariant& value);
    void show_footer(int page);
    void set_notice(const QString& text);
    void update_compression();
    void format_chosen();
    void name_typed();
    void save_checked(const QString& path, const QString& problem, bool exists);
    [[nodiscard]] QString save_path() const;
    [[nodiscard]] const browser::FileKind* current_kind() const;
    [[nodiscard]] QStringList selected_files() const;
    /// Whether the kind shown is one of files that are no images, when browsing.
    [[nodiscard]] bool browsing_other_files() const;
    /// The use of the entry: what read_contents found, else what its name says.
    [[nodiscard]] browser::FileUse use_of(const browser::FileEntry& entry) const;
    /// What opening does with the file, in a sentence.
    [[nodiscard]] QString use_explanation(const browser::FileEntry& entry) const;
    void use_files(browser::FileUse use, const QStringList& files, int option, int left_out);
    void find_drives();

    QSettings* store_ = nullptr;
    Lister lister_;
    browser::FileBrowserModel* model_ = nullptr;
    Mode mode_ = Mode::browse;
    browser::Content content_ = browser::Content::images;
    std::vector<browser::FileKind> kinds_;
    bool several_folders_ = false;
    bool confirm_replace_ = true;

    QString folder_;
    QStringList back_;
    QStringList forward_;
    QHash<QString, Visit> visits_;
    /// The folder to select when the folder shown is listed (the one Up came from).
    QString select_after_listing_;
    /// Which listing and which reads belong to the folder shown.
    int generation_ = 0;
    std::shared_ptr<std::atomic<bool>> stop_;
    bool listing_ = false;
    bool waiting_ = false;
    std::vector<Pending> pending_;
    std::set<QString> queued_;
    int in_flight_ = 0;
    int to_read_ = 0;
    int read_ = 0;
    bool stopped_ = false;
    bool checking_ = false;
    QString to_replace_;
    QString curve_to_import_;
    std::map<browser::FileUse, UseHandler> handlers_;
    std::vector<bool> wanted_columns_;
    std::set<QString> collapsed_;
    QStringList drives_;
    QStringList missing_;
    bool sized_ = false;

    QToolButton* back_button_ = nullptr;
    QToolButton* forward_button_ = nullptr;
    QToolButton* up_button_ = nullptr;
    QLineEdit* path_field_ = nullptr;
    QToolButton* favourite_button_ = nullptr;
    QPushButton* reload_button_ = nullptr;
    QPushButton* subfolders_button_ = nullptr;
    QPushButton* hidden_button_ = nullptr;
    QPushButton* details_button_ = nullptr;
    QPushButton* preview_button_ = nullptr;
    QComboBox* kind_box_ = nullptr;
    QComboBox* filter_boxes_[browser::field_count] = {};
    QLineEdit* name_field_ = nullptr;
    QPushButton* clear_filters_button_ = nullptr;
    QLabel* grouping_label_ = nullptr;
    QComboBox* grouping_box_ = nullptr;
    QTreeWidget* places_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QSplitter* table_split_ = nullptr;
    QTreeView* table_ = nullptr;
    QWidget* details_pane_ = nullptr;
    FileBrowserPreview* preview_ = nullptr;
    QPlainTextEdit* contents_view_ = nullptr;
    QScrollArea* details_ = nullptr;
    QFormLayout* details_form_ = nullptr;
    QLabel* message_title_ = nullptr;
    SteadyText* message_text_ = nullptr;
    QPushButton* stop_waiting_button_ = nullptr;
    QPushButton* try_again_button_ = nullptr;
    SteadyText* summary_ = nullptr;
    QWidget* save_row_ = nullptr;
    QLineEdit* file_name_field_ = nullptr;
    QComboBox* format_box_ = nullptr;
    QCheckBox* compress_xisf_ = nullptr;
    QCheckBox* checksum_xisf_ = nullptr;
    bool offer_compression_ = false;
    bool offer_checksums_ = false;
    QStackedWidget* footer_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* stop_button_ = nullptr;
    QLabel* notice_ = nullptr;
    QLineEdit* new_folder_field_ = nullptr;
    QLabel* replace_question_ = nullptr;
    QPushButton* replace_button_ = nullptr;
    QLabel* curve_question_ = nullptr;
    std::vector<QPushButton*> curve_buttons_;
    QPushButton* new_folder_button_ = nullptr;
    QLabel* target_label_ = nullptr;
    QComboBox* target_box_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    QPushButton* open_button_ = nullptr;
    QPushButton* review_button_ = nullptr;
    QTimer* waiting_timer_ = nullptr;
};

} // namespace starbench::app
