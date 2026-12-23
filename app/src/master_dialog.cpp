// SPDX-License-Identifier: GPL-3.0-or-later

#include "master_dialog.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "log.h"
#include "preprocessing_frames.h"
#include "small_widgets.h"
#include "style.h"

#include <starbench/frame_combination.h>
#include <starbench/image_io.h>
#include <starbench/superbias.h>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThreadPool>
#include <QUrl>
#include <QVBoxLayout>

#include <filesystem>
#include <initializer_list>
#include <optional>
#include <algorithm>
#include <utility>
#include <vector>

namespace starbench::app {

using calibration::Master;

namespace {

QString kind_title(Master kind) {
    switch (kind) {
    case Master::bias:
        return MakeMasterDialog::tr("Make Master Bias");
    case Master::dark:
        return MakeMasterDialog::tr("Make Master Dark");
    case Master::flat:
        return MakeMasterDialog::tr("Make Master Flat");
    case Master::flat_dark:
    case Master::defect_map:
    case Master::defect_list:
        break;
    }
    return MakeMasterDialog::tr("Make Master Flat-Dark");
}

constexpr const char* help_property = "starbench_help";

/// The folder the dialogue keeps (remembered_frame_folder), as a window of its own.
QString folder_key() { return QStringLiteral("make_master"); }

QString kind_word(Master kind) {
    switch (kind) {
    case Master::bias:
        return QStringLiteral("bias");
    case Master::dark:
        return QStringLiteral("dark");
    case Master::flat:
        return QStringLiteral("flat");
    case Master::flat_dark:
    case Master::defect_map:
    case Master::defect_list:
        break;
    }
    return QStringLiteral("flat_dark");
}

/// The name of the master: its kind, and for a dark its exposure, for a flat its filter, its
/// exposure and its night, as Preprocessing names its masters (master_flat_L_0.5s_2026-11-13).
QString master_file_name(Master kind, const preprocessing::Frame* first) {
    QStringList parts{QStringLiteral("master"), kind_word(kind)};
    if (first != nullptr && first->header) {
        const preprocessing::FrameHeader& header = *first->header;
        if (kind == Master::flat && !header.filter.isEmpty()) {
            parts << header.filter;
        }
        if (kind != Master::bias && header.exposure) {
            parts << preprocessing::number_text(*header.exposure) + QStringLiteral("s");
        }
        if (kind == Master::flat && header.night) {
            parts << preprocessing::night_text(*header.night);
        }
    }
    QString name = parts.join(QLatin1Char('_'));
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("_"));
    return name + QStringLiteral(".fits");
}

/// The files found in the folders, and the first frame's header.
struct Found {
    QStringList files;
    std::optional<preprocessing::Frame> first;
};

/// What combine_frames made, for the message and the console.
struct Made {
    /// Whether the master was written: not when its file appeared while the work went on.
    bool written = true;
    /// What became of the model, when one was to be made after the master was written.
    enum class Model { none, written, cancelled, failed, appeared };
    Model model = Model::none;
    QString model_failure;
    std::size_t frames = 0;
    FrameRejection rejection = FrameRejection::none;
    std::vector<std::string> warnings;
    /// The noise the superbias left out, per channel; empty without one.
    std::vector<double> superbias_noise;
    std::vector<std::string> superbias_warnings;
    /// Where the rejection and combination ran (device_report_lines), and why on the CPU
    /// although a device was chosen; empty if it is not so.
    QStringList device_lines;
    QString device_note;
};

/// Asks whether the file, which exists, may be replaced.
bool ask_replace(QWidget* parent, const QString& file) {
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("replace_master"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(MakeMasterDialog::tr("Replace File?"));
    box.setText(MakeMasterDialog::tr("%1 exists. Replace it?").arg(QDir::toNativeSeparators(file)));
    QPushButton* replace = box.addButton(MakeMasterDialog::tr("Replace"), QMessageBox::AcceptRole);
    QPushButton* keep = box.addButton(MakeMasterDialog::tr("Keep It"), QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.exec();
    return box.clickedButton() == replace;
}

QString rejection_text(FrameRejection rejection) {
    switch (rejection) {
    case FrameRejection::automatic:
        return MakeMasterDialog::tr("Automatic");
    case FrameRejection::none:
        return MakeMasterDialog::tr("None");
    case FrameRejection::min_max:
        return MakeMasterDialog::tr("Min/max");
    case FrameRejection::percentile_clipping:
        return MakeMasterDialog::tr("Percentile clipping");
    case FrameRejection::sigma_clipping:
        return MakeMasterDialog::tr("Sigma clipping");
    case FrameRejection::robust_sigma_clipping:
        return MakeMasterDialog::tr("Robust sigma clipping");
    case FrameRejection::winsorised_sigma_clipping:
        break;
    }
    return MakeMasterDialog::tr("Robust winsorised sigma clipping");
}

} // namespace

MakeMasterDialog::MakeMasterDialog(Master kind, QThreadPool& pool, Log& log, const QString& bias,
                                   const QString& folder, QWidget* parent, QSettings* store)
    : QDialog(parent), kind_(kind), pool_(pool), log_(log), bias_(bias.trimmed()),
      folder_(folder.trimmed()), store_(store) {
    setWindowTitle(kind_title(kind));
    setObjectName(QStringLiteral("make_master"));
    setAcceptDrops(true);

    auto* intro = new QLabel(
        tr("Combines the frames into their mean, with the rejection of samples that do not "
           "belong to the others, and writes it with 32-bit floating-point samples."),
        this);
    intro->setWordWrap(true);

    auto* add_files_button = new QPushButton(tr("Add Files..."), this);
    add_files_button->setObjectName(QStringLiteral("add_files"));
    auto* add_folder_button = new QPushButton(tr("Add Folder..."), this);
    add_folder_button->setObjectName(QStringLiteral("add_folder"));
    auto* browse_button =
        make_browse_button(this, store_, folder_key(), tr("Make Master"),
                           [this](const QStringList& paths) { add_files(paths); });
    // The list first: the review buttons ask for its frames as they are made.
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("frames"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setTextElideMode(Qt::ElideMiddle);
    list_->setMinimumHeight(fontMetrics().height() * 8);
    {
        FrameReviewButtons::Hooks hooks;
        hooks.name = tr("Make Master");
        hooks.frames = [this] { return frames(); };
        hooks.leave_out = [this](const QStringList& rejected) {
            const QSet<QString> leaving(rejected.begin(), rejected.end());
            int removed = 0;
            for (int row = list_->count() - 1; row >= 0; --row) {
                if (leaving.contains(list_->item(row)->data(Qt::UserRole).toString())) {
                    delete list_->takeItem(row);
                    ++removed;
                }
            }
            update_state();
            return removed;
        };
        hooks.state = [this] { return frames().join(QLatin1Char('\n')); };
        hooks.keep = [this]() -> std::function<void()> {
            return [this, kept = frames()] {
                list_->clear();
                for (const QString& path : kept) {
                    auto* item = new QListWidgetItem(QDir::toNativeSeparators(path), list_);
                    item->setData(Qt::UserRole, path);
                    item->setToolTip(QDir::toNativeSeparators(path));
                }
                update_state();
            };
        };
        hooks.message = [this](const QString& text) { show_message(text, false); };
        review_buttons_ = new FrameReviewButtons(std::move(hooks), this);
    }
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("frames_count"));
    remove_button_ = new QPushButton(tr("Remove"), this);
    remove_button_->setObjectName(QStringLiteral("remove"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    clear_button_ = new QPushButton(tr("Clear"), this);
    clear_button_->setObjectName(QStringLiteral("clear"));
    set_button_look(*clear_button_, ButtonLook::quiet);
    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    buttons->addWidget(add_files_button);
    buttons->addWidget(add_folder_button);
    buttons->addWidget(browse_button);
    buttons->addWidget(review_buttons_);
    buttons->addStretch(1);
    buttons->addWidget(count_);
    buttons->addWidget(remove_button_);
    buttons->addWidget(clear_button_);

    rejection_ = new QComboBox(this);
    rejection_->setObjectName(QStringLiteral("rejection"));
    for (const FrameRejection rejection :
         {FrameRejection::automatic, FrameRejection::none, FrameRejection::min_max,
          FrameRejection::percentile_clipping, FrameRejection::sigma_clipping,
          FrameRejection::robust_sigma_clipping, FrameRejection::winsorised_sigma_clipping}) {
        rejection_->addItem(rejection_text(rejection),
                            to_qstring(frame_rejection_identifier(rejection)));
    }
    watch_for_help(rejection_,
                   tr("Rejection: Automatic chooses by the number of frames: none for 1 or 2, "
                      "for 3 to 5 percentile clipping, or min/max without a "
                      "normalisation, robust sigma clipping for 6 to 9, robust winsorised "
                      "sigma clipping for 10 and more; it is Integration's method of that name."));
    normalisation_ = new QComboBox(this);
    normalisation_->setObjectName(QStringLiteral("normalisation"));
    const std::initializer_list<std::pair<FrameNormalisation, QString>> normalisations{
        {FrameNormalisation::none, tr("None")},
        {FrameNormalisation::multiplicative, tr("Multiplicative")},
        {FrameNormalisation::additive, tr("Additive")},
        {FrameNormalisation::additive_with_scaling, tr("Additive with scaling")}};
    for (const auto& [normalisation, label] : normalisations) {
        normalisation_->addItem(label, to_qstring(frame_normalisation_identifier(normalisation)));
    }
    normalisation_->setCurrentIndex(kind == Master::flat ? 1 : 0);
    watch_for_help(normalisation_,
                   tr("Normalisation: flats are brought to the level of the first by a factor, "
                      "since their light changes from frame to frame; bias and dark "
                      "frames are used as they are."));
    subtract_ = new QComboBox(this);
    subtract_->setObjectName(QStringLiteral("subtract"));
    subtract_->addItem(tr("Nothing"), QString());
    if ((kind == Master::dark || kind == Master::flat) && !bias_.isEmpty()) {
        subtract_->addItem(tr("Master bias: %1").arg(QFileInfo(bias_).fileName()), bias_);
        // A flat needs the bias taken off; a dark made without it would hold the dark current
        // only, which the calibration then needs to be told.
        if (kind == Master::flat) {
            subtract_->setCurrentIndex(1);
        }
    }
    watch_for_help(
        subtract_,
        tr("Subtract: a master subtracted from every frame first. A master dark made without the "
           "bias "
           "holds the dark current only: set Contains the bias to No then. A master flat "
           "needs the bias taken off, here or by a master flat-dark in the calibration."));

    output_ = new QLineEdit(this);
    output_->setObjectName(QStringLiteral("output_file"));
    if (!folder_.isEmpty()) {
        output_->setText(
            QDir::toNativeSeparators(QDir(folder_).filePath(master_file_name(kind, nullptr))));
    }
    output_->setMinimumWidth(fontMetrics().averageCharWidth() * 40);
    choose_button_ = new QPushButton(tr("Choose..."), this);
    choose_button_->setObjectName(QStringLiteral("choose_output"));
    auto* output_row = new QHBoxLayout;
    form_layout::set_row(*output_row);
    output_row->addWidget(output_, 1);
    output_row->addWidget(choose_button_);

    auto* grid = new QGridLayout;
    form_layout::set_grid(*grid);
    grid->addWidget(new QLabel(tr("Rejection"), this), 0, 0);
    grid->addWidget(rejection_, 0, 1);
    grid->addWidget(new QLabel(tr("Normalisation"), this), 1, 0);
    grid->addWidget(normalisation_, 1, 1);
    grid->addWidget(new QLabel(tr("Subtract"), this), 2, 0);
    grid->addWidget(subtract_, 2, 1);
    grid->addWidget(new QLabel(tr("Master file"), this), 3, 0);
    grid->addLayout(output_row, 3, 1);
    if (kind == Master::bias) {
        superbias_ = new QComboBox(this);
        superbias_->setObjectName(QStringLiteral("superbias"));
        superbias_->addItem(tr("None"), QStringLiteral("none"));
        superbias_->addItem(tr("Columns"), QStringLiteral("columns"));
        superbias_->addItem(tr("Rows"), QStringLiteral("rows"));
        superbias_->addItem(tr("Columns and rows"), QStringLiteral("both"));
        watch_for_help(
            superbias_,
            tr("Superbias: models the master bias without its noise: its large-scale structure, "
               "from a "
               "multiscale median transform, plus the trimmed means of its columns, rows or "
               "both. The model is written next to the master, named after it with _superbias, "
               "and taken as the master bias."));
        superbias_layers_ = new QSpinBox(this);
        superbias_layers_->setObjectName(QStringLiteral("superbias_layers"));
        superbias_layers_->setRange(1, static_cast<int>(max_superbias_layers));
        superbias_layers_->setValue(static_cast<int>(SuperbiasOptions{}.layers));
        watch_for_help(
            superbias_layers_,
            tr("Layers: the layers of scales 1, 2, 4, ... pixels the transform removes; what "
               "remains "
               "is the large-scale structure. Fewer suit small sensors and masters of many "
               "frames."));
        auto* superbias_row = new QHBoxLayout;
        form_layout::set_row(*superbias_row);
        superbias_row->addWidget(superbias_, 1);
        superbias_row->addWidget(new QLabel(tr("Layers"), this));
        superbias_row->addWidget(superbias_layers_);
        grid->addWidget(new QLabel(tr("Superbias"), this), 4, 0);
        grid->addLayout(superbias_row, 4, 1);
        connect(superbias_, &QComboBox::currentIndexChanged, this, &MakeMasterDialog::update_state);
    }

    if (kind == Master::flat) {
        sites_ = new QCheckBox(tr("Scale Bayer sites separately"), this);
        sites_->setChecked(true);
        large_flats_ = new QCheckBox(tr("Large-scale rejection"), this);
        watch_for_help(sites_, tr("With multiplicative normalisation, match each Bayer position "
                                  "to its own median in the first flat."));
        watch_for_help(large_flats_, tr("With multiplicative normalisation, grow rejected areas "
                                        "around bright and dark outliers in a second CPU pass."));
        grid->addWidget(sites_, 4, 1);
        grid->addWidget(large_flats_, 5, 1);
        connect(normalisation_, &QComboBox::currentIndexChanged, this,
                &MakeMasterDialog::update_state);
        connect(rejection_, &QComboBox::currentIndexChanged, this, &MakeMasterDialog::update_state);
    }

    overscan_ = new QLineEdit(this);
    overscan_->setObjectName(QStringLiteral("master_overscan"));
    overscan_->setPlaceholderText(tr("Off"));
    watch_for_help(overscan_, tr("Correct each frame before subtraction. Enter the image rectangle "
                                 "then each source > target as x,y,width,height. Example: "
                                 "8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000"));
    grid->addWidget(new QLabel(tr("Overscan"), this), 6, 0);
    grid->addWidget(overscan_, 6, 1);
    // A place of fixed height for what a making says, kept also while it says nothing, so that
    // the buttons below stay where they are.
    message_ = new SteadyText(this);
    message_->setObjectName(QStringLiteral("message"));
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_->set_least_lines(2);

    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_->hide();
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->hide();
    close_button_ = new QPushButton(tr("Close"), this);
    close_button_->setObjectName(QStringLiteral("close"));
    make_button_ = new QPushButton(tr("Make"), this);
    make_button_->setObjectName(QStringLiteral("make"));
    set_button_look(*make_button_, ButtonLook::primary);
    make_button_->setAutoDefault(false);
    close_button_->setAutoDefault(false);
    auto* commands = new QHBoxLayout;
    form_layout::set_row(*commands);
    commands->addStretch(1);
    commands->addWidget(progress_, 2, Qt::AlignVCenter);
    commands->addWidget(cancel_button_);
    commands->addWidget(close_button_);
    commands->addWidget(make_button_);

    // What the dialogue does, where the pointer rests on nothing that explains itself.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));
    explanation_->set_fallback(tr("Make Master: combines frames into a master file, which the "
                                  "calibration window then takes."));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addWidget(intro);
    layout->addLayout(buttons);
    workspace_ = new FrameWorkspace(this);
    layout->addWidget(workspace_);
    connect(workspace_, &FrameWorkspace::changed, this, &MakeMasterDialog::update_state);
    connect(workspace_, &FrameWorkspace::image_made, this, &MakeMasterDialog::image_made);
    connect(workspace_, &FrameWorkspace::selected, this, [this](const QStringList& names) {
        if (running_) {
            return;
        }
        if (list_->count() == 0 && !output_chosen_ && !names.isEmpty()) {
            workspace_->use_memory();
        }
        for (const auto& name : names) {
            const QString key = workspace_->remember(name);
            if (!frames().contains(key)) {
                auto* item = new QListWidgetItem(workspace_->label(key), list_);
                item->setData(Qt::UserRole, key);
            }
        }
        open_images_changed();
    });
    layout->addWidget(list_, 1);
    layout->addLayout(grid);
    layout->addWidget(message_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(commands);

    watch_for_help(add_files_button, tr("Add Files...: adds frames; a dialogue chooses them. "
                                        "Files and folders can also be dropped on the list."));
    watch_for_help(add_folder_button, tr("Add Folder...: adds the image files of a folder and "
                                         "its subfolders; several folders can be chosen "
                                         "at once."));
    watch_for_help(browse_button, tr("Browse...: opens the File Browser with this dialogue as its "
                                     "target, to choose frames by what their headers say."));
    watch_for_help(output_, tr("Master file: where the master is written, named after its kind "
                               "and the first frame's header until another name is chosen."));
    watch_for_help(choose_button_, tr("Choose...: chooses the master file. Make asks whether "
                                      "to replace it if it exists."));
    watch_for_help(make_button_, tr("Make: combines the frames into the master, in the "
                                    "background; the calibration window takes it. It asks first "
                                    "about each file that exists, the master and its superbias "
                                    "on their own, and replaces only those it may."));
    show_explanation(QString());

    inputs_ = {add_files_button, add_folder_button, browse_button,  rejection_,    normalisation_,
               subtract_,        output_,           choose_button_, close_button_, overscan_};
    if (superbias_ != nullptr) {
        inputs_.insert(inputs_.end(), {superbias_, superbias_layers_});
    }

    connect(add_files_button, &QPushButton::clicked, this, [this] {
        const QStringList files = file_dialogs::open_files(
            this, tr("Add Frames"), remembered_frame_folder(store_, folder_key()),
            image_files_filter());
        remember_frame_folder(store_, folder_key(), files);
        add_files(files);
    });
    connect(add_folder_button, &QPushButton::clicked, this, [this] {
        const QStringList folders = file_dialogs::choose_folders(
            this, tr("Add Folder"), remembered_frame_folder(store_, folder_key()));
        if (!folders.isEmpty()) {
            remember_frame_folder(store_, folder_key(), folders);
            add_files(folders);
        }
    });
    connect(remove_button_, &QPushButton::clicked, this, [this] {
        qDeleteAll(list_->selectedItems());
        update_state();
    });
    connect(clear_button_, &QPushButton::clicked, this, [this] {
        list_->clear();
        update_state();
    });
    connect(list_, &QListWidget::itemSelectionChanged, this, &MakeMasterDialog::update_state);
    connect(output_, &QLineEdit::textEdited, this, [this] { output_chosen_ = true; });
    connect(output_, &QLineEdit::textChanged, this, &MakeMasterDialog::update_state);
    connect(choose_button_, &QPushButton::clicked, this, &MakeMasterDialog::choose_output);
    connect(close_button_, &QPushButton::clicked, this, &QDialog::reject);
    connect(make_button_, &QPushButton::clicked, this, [this] { make(); });
    connect(cancel_button_, &QPushButton::clicked, this, &MakeMasterDialog::cancel);
    update_state();
}

MakeMasterDialog::~MakeMasterDialog() {
    if (cancel_) {
        cancel_->store(true);
    }
}

void MakeMasterDialog::set_open_sessions(OpenSessions sessions, const QString& bias_image) {
    workspace_->sessions = std::move(sessions);
    if ((kind_ == Master::dark || kind_ == Master::flat) && !bias_image.isEmpty()) {
        const auto key = workspace_->remember(bias_image);
        subtract_->addItem(workspace_->label(key), key);
        if (kind_ == Master::flat) {
            subtract_->setCurrentIndex(subtract_->count() - 1);
        }
    }
}

void MakeMasterDialog::open_images_changed() {
    if (running_) {
        return;
    }
    workspace_->refresh();
    for (int i = 0; i < list_->count(); ++i) {
        auto* item = list_->item(i);
        const auto key = item->data(Qt::UserRole).toString();
        if (const auto* image = workspace_->choice(key)) {
            item->setText(image->field_text());
            item->setToolTip(image->tooltip());
        }
    }
    for (int i = 1; i < subtract_->count(); ++i) {
        const auto key = subtract_->itemData(i).toString();
        if (workspace_->choice(key)) {
            subtract_->setItemText(i, workspace_->label(key));
        }
    }
    update_state();
}

void MakeMasterDialog::add_files(const QStringList& paths) {
    if (paths.isEmpty() || running_) {
        return;
    }
    ++reads_pending_;
    update_state();
    // Folders are searched, and the first frame's header read, on a thread of the pool.
    const bool first_wanted = list_->count() == 0;
    const Master kind = kind_;
    run_in_background<Found>(
        pool_, this,
        [paths, first_wanted, kind](const std::function<void(double)>& /*progress*/) {
            Found found;
            found.files = preprocessing::image_files(paths);
            if (first_wanted && !found.files.isEmpty()) {
                found.first = preprocessing::read_frame(
                    found.files.front(), kind == Master::bias   ? preprocessing::FrameKind::bias
                                         : kind == Master::flat ? preprocessing::FrameKind::flat
                                                                : preprocessing::FrameKind::dark);
            }
            return found;
        },
        [this](Outcome<Found> outcome) {
            --reads_pending_;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                show_message(failure->message, true);
            } else {
                const Found& found = std::get<Found>(outcome);
                QSet<QString> known;
                for (const QString& frame : frames()) {
                    known.insert(frame);
                }
                const bool was_empty = list_->count() == 0;
                for (const QString& file : found.files) {
                    const QString clean = QDir::cleanPath(file);
                    if (known.contains(clean)) {
                        continue;
                    }
                    known.insert(clean);
                    auto* item = new QListWidgetItem(QDir::toNativeSeparators(clean), list_);
                    item->setData(Qt::UserRole, clean);
                    item->setToolTip(QDir::toNativeSeparators(clean));
                }
                if (was_empty && found.first) {
                    suggest_name(*found.first);
                }
            }
            update_state();
            if (reads_pending_ == 0) {
                emit reading_finished();
            }
        });
}

void MakeMasterDialog::suggest_name(const preprocessing::Frame& first) {
    // Until the file is chosen or typed, in the folder given or that of the file shown.
    if (output_chosen_) {
        return;
    }
    QString folder = folder_;
    if (folder.isEmpty() && !output_->text().trimmed().isEmpty()) {
        folder = QFileInfo(output_file()).absolutePath();
    }
    if (folder.isEmpty()) {
        folder = QFileInfo(first.path).absoluteDir().absolutePath() + QStringLiteral("/masters");
    }
    const QSignalBlocker blocker(output_);
    output_->setText(
        QDir::toNativeSeparators(QDir(folder).filePath(master_file_name(kind_, &first))));
    update_state();
}

void MakeMasterDialog::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool MakeMasterDialog::eventFilter(QObject* watched, QEvent* event) {
    const bool helps = watched->property(help_property).isValid();
    if (helps && event->type() == QEvent::Enter) {
        show_explanation(watched->property(help_property).toString());
    } else if (helps && event->type() == QEvent::Leave) {
        show_explanation(QString());
    }
    return QDialog::eventFilter(watched, event);
}

void MakeMasterDialog::show_explanation(const QString& text) { explanation_->set_text(text); }

QStringList MakeMasterDialog::frames() const {
    QStringList paths;
    for (int row = 0; row < list_->count(); ++row) {
        paths << list_->item(row)->data(Qt::UserRole).toString();
    }
    return paths;
}

QString MakeMasterDialog::output_file() const {
    return QDir::cleanPath(QDir::fromNativeSeparators(output_->text().trimmed()));
}

void MakeMasterDialog::set_output_file(const QString& file) {
    output_chosen_ = true;
    output_->setText(QDir::toNativeSeparators(file));
}

void MakeMasterDialog::choose_output() {
    // Make asks whether to replace what exists when it starts.
    QString file =
        file_dialogs::save_file(this, tr("Master File"), output_file(),
                                tr("FITS (*.fits *.fit *.fts);;XISF (*.xisf)"), nullptr, false);
    if (file.isEmpty()) {
        return;
    }
    if (QFileInfo(file).suffix().isEmpty()) {
        file += QStringLiteral(".fits");
    }
    set_output_file(file);
}

void MakeMasterDialog::show_message(const QString& text, bool problem) {
    reason_shown_ = false;
    QPalette palette = message_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_->setPalette(palette);
    message_->setText(text);
}

void MakeMasterDialog::update_state() {
    count_->setText(tr("%n frame(s)", nullptr, list_->count()));
    if (sites_) {
        const bool active =
            !running_ && normalisation_->currentData() == QStringLiteral("multiplicative");
        sites_->setEnabled(active);
        large_flats_->setEnabled(active && rejection_->currentData() != QStringLiteral("none"));
    }
    for (QWidget* input : inputs_) {
        input->setEnabled(!running_);
    }
    remove_button_->setEnabled(!running_ && !list_->selectedItems().isEmpty());
    clear_button_->setEnabled(!running_ && list_->count() > 0);
    list_->setEnabled(!running_);
    make_button_->setVisible(!running_);
    workspace_->setEnabled(!running_);
    output_->setEnabled(!running_ && workspace_->files());
    choose_button_->setEnabled(!running_ && workspace_->files());
    const bool needs_file = workspace_->files() && output_->text().trimmed().isEmpty();
    const bool ready = list_->count() > 0 && !needs_file && !reading();
    make_button_->setEnabled(ready);
    const auto paths = frames();
    review_buttons_->setEnabled(!running_ && !reading() &&
        std::none_of(paths.begin(), paths.end(), [this](const auto& path) {
            return workspace_->choice(path) != nullptr;
        }));
    review_buttons_->list_changed();
    // Why Make cannot start, in the message line, unless it says something else.
    if (!running_ && (message_->text().isEmpty() || reason_shown_)) {
        const QString reason = reading()             ? tr("Searching folders...")
                               : list_->count() == 0 ? tr("Add the frames to combine.")
                               : needs_file ? tr("Choose the master file.")
                                                                     : QString();
        show_message(reason, false);
        reason_shown_ = !reason.isEmpty();
    }
    if (superbias_ != nullptr) {
        superbias_layers_->setEnabled(!running_ && superbias_->currentData().toString() !=
                                                       QStringLiteral("none"));
    }
    progress_->setVisible(running_);
    cancel_button_->setVisible(running_);
}

bool MakeMasterDialog::make() {
    if (running_) {
        return false;
    }
    const QStringList paths = frames();
    workspace_->refresh();
    const QString file = workspace_->files() ? output_file() : master_file_name(kind_, nullptr);
    auto sources = paths;
    sources << subtract_->currentData().toString();
    for (const auto& path : sources) {
        if (const auto why = workspace_->problem(path); !why.isEmpty()) {
            show_message(why, true);
            return false;
        }
    }
    if (paths.isEmpty()) {
        show_message(tr("Add the frames to combine."), true);
        return false;
    }
    if (workspace_->files()) {
        if (output_->text().trimmed().isEmpty() || !QDir::isAbsolutePath(file)) {
            show_message(tr("Choose the master file, with its whole path."), true);
            return false;
        }
        const auto format = format_from_extension(to_path(file));
        if (!format || !format_keeps_header(*format)) {
            show_message(tr("The master file must end in .fits, .fit, .fts or .xisf."), true);
            return false;
        }
        const QFileInfo info(file);
        // The folder is made, as the calibration's output folder is.
        if (!info.absoluteDir().exists() && !QDir().mkpath(info.absolutePath())) {
            show_message(
                tr("The folder %1 cannot be made.").arg(QDir::toNativeSeparators(info.absolutePath())),
                true);
            return false;
        }
        if (paths.contains(file)) {
            show_message(tr("The master file is one of the frames."), true);
            return false;
        }
        // An open image is read from memory, not from its file.
        const QString subtract = subtract_->currentData().toString();
        std::error_code error;
        if (!subtract.isEmpty() && workspace_->choice(subtract) == nullptr &&
            (file == QDir::cleanPath(subtract) ||
             std::filesystem::equivalent(to_path(file), to_path(subtract), error))) {
            show_message(tr("The master file is the master under Subtract."), true);
            return false;
        }
    }
    std::optional<SuperbiasOptions> superbias;
    QString superbias_file;
    if (superbias_ != nullptr && superbias_->currentData().toString() != QStringLiteral("none")) {
        const QString lines = superbias_->currentData().toString();
        SuperbiasOptions model;
        model.columns = lines != QStringLiteral("rows");
        model.rows = lines != QStringLiteral("columns");
        model.layers = static_cast<std::size_t>(superbias_layers_->value());
        superbias = model;
        superbias_file = QDir::cleanPath(
            QString::fromStdU16String(starbench::superbias_path(to_path(file)).u16string()));
        if (workspace_->files() && paths.contains(superbias_file)) {
            show_message(tr("The superbias would be written over one of the frames. Choose "
                            "another name for the master."),
                         true);
            return false;
        }
    }
    // Each file the work would replace, asked about now, the master and its model each on its
    // own: only a yes to the question about that file lets its write replace one; a file that
    // was not there is written without replacing. Nothing for a no.
    const auto may_replace = [this](const QString& destination) -> std::optional<bool> {
        if (!workspace_->files() || !QFileInfo::exists(destination)) {
            return false;
        }
        if (replace_question_ ? replace_question_(destination) : ask_replace(this, destination)) {
            return true;
        }
        show_message(tr("%1 exists and stays. Choose another name for the master.")
                         .arg(QDir::toNativeSeparators(destination)),
                     true);
        return std::nullopt;
    };
    const std::optional<bool> master_answer = may_replace(file);
    if (!master_answer) {
        return false;
    }
    const bool replace_master = *master_answer;
    bool replace_model = false;
    if (!superbias_file.isEmpty()) {
        const std::optional<bool> model_answer = may_replace(superbias_file);
        if (!model_answer) {
            return false;
        }
        replace_model = *model_answer;
    }

    std::vector<std::filesystem::path> inputs;
    for (const QString& path : paths) {
        inputs.push_back(to_path(path));
    }
    FrameCombinationOptions options;
    options.io = workspace_->begin(inputs);
    options.rejection =
        frame_rejection_from_identifier(rejection_->currentData().toString().toStdString())
            .value_or(FrameRejection::automatic);
    options.normalisation =
        frame_normalisation_from_identifier(normalisation_->currentData().toString().toStdString())
            .value_or(FrameNormalisation::none);
    options.cfa_sites = sites_ && sites_->isChecked();
    options.overscan = overscan_->text().toStdString();
    options.large_scale_flats = large_flats_ && large_flats_->isChecked();
    const QString subtract = subtract_->currentData().toString();
    if (!subtract.isEmpty()) {
        options.subtract = to_path(subtract);
        if (const auto* image = workspace_->choice(subtract)) {
            options.io.images.emplace(*options.subtract, frame_snapshot(*image->session()));
        }
    }
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    show_message(QString(), false);
    update_state();
    log_.info(tr("%1: combining %n frame(s) into %2.", nullptr, static_cast<int>(inputs.size()))
                  .arg(windowTitle(), QDir::toNativeSeparators(file)));
    run_in_background<Made>(
        pool_, this,
        [inputs, options, target = to_path(file), superbias, model = to_path(superbias_file),
         replace_master, replace_model, cancel = cancel_, hook = progress_hook_,
         device = device_source_ ? device_source_()
                                 : IntegrationDevice{}](const std::function<void(double)>& told) {
            const std::function<void(double)> progress = [&told, &hook](double fraction) {
                if (hook) {
                    hook(fraction);
                }
                told(fraction);
            };
            const double share = superbias ? 0.85 : 0.95;
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = [&progress, share](double fraction) { progress(fraction * share); };
            // Kept open by the pool; this reference keeps it for the run as well.
            const OpenedIntegrationDevice opened = open_integration_device(device);
            context.gpu.device = opened.gpu.get();
            FrameCombination combined = combine_frames(inputs, options, context);
            if (cancel->load()) {
                throw ProcessCancelled();
            }
            Made made_master;
            made_master.frames = inputs.size();
            made_master.rejection = combined.report.rejection;
            made_master.warnings = std::move(combined.report.warnings);
            // A file that appeared since Make asked is not replaced.
            SaveOptions save;
            save.replace_existing = replace_master;
            if (options.io.write_files) {
                try {
                    save_image(combined.image, target, save);
                } catch (const ImageIoError&) {
                    std::error_code ignored;
                    if (replace_master || !std::filesystem::exists(target, ignored)) {
                        throw;
                    }
                    made_master.written = false;
                    return made_master;
                }
            }
            const FrameCombinationReport& report = combined.report;
            made_master.device_note =
                opened.unopened.isEmpty() ? to_qstring(report.device_note) : opened.unopened;
            made_master.device_lines =
                device_report_lines(report.device, report.device_rows, combined.image.height(),
                                    report.device_cpu_pixels, {});
            if (superbias) {
                // The master is written: what becomes of the model is said with it.
                context.progress = [&progress, share](double fraction) {
                    progress(share + fraction * (0.99 - share));
                };
                try {
                    if (options.io.receive) {
                        auto result = make_superbias(combined.image, *superbias,
                                                     target.filename().string(), context);
                        made_master.superbias_noise = result.report.residual_noise;
                        made_master.superbias_warnings = std::move(result.report.warnings);
                        if (options.io.write_files) {
                            save.replace_existing = replace_model;
                            save_image(result.image, model, save);
                        }
                        options.io.receive(0, target, std::move(combined.image));
                        options.io.receive(0, model, std::move(result.image));
                    } else {
                        SuperbiasReport modelled =
                            write_superbias(target, model, *superbias, replace_model, context);
                        made_master.superbias_noise = std::move(modelled.residual_noise);
                        made_master.superbias_warnings = std::move(modelled.warnings);
                    }
                    made_master.model = Made::Model::written;
                } catch (const ProcessCancelled&) {
                    made_master.model = Made::Model::cancelled;
                } catch (const std::exception& failure) {
                    std::error_code ignored;
                    made_master.model = options.io.write_files && !replace_model &&
                                                std::filesystem::exists(model, ignored)
                                            ? Made::Model::appeared
                                            : Made::Model::failed;
                    made_master.model_failure = to_qstring(failure.what());
                }
            }
            if (options.io.receive && made_master.model != Made::Model::written) {
                options.io.receive(0, target, std::move(combined.image));
            }
            progress(1.0);
            return made_master;
        },
        [this, file, superbias_file](Outcome<Made> outcome) {
            workspace_->finish(std::holds_alternative<Made>(outcome));
            running_ = false;
            progress_->setValue(progress_steps);
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const QString text =
                    failure->kind == Failure::Kind::cancelled
                        ? tr("Cancelled; no master was written.")
                        : tr("The master could not be made: %1").arg(failure->message);
                show_message(text, failure->kind != Failure::Kind::cancelled);
                log_.warning(QStringLiteral("%1: %2").arg(windowTitle(), text));
            } else if (const Made& made_master = std::get<Made>(outcome); !made_master.written) {
                const QString text = tr("%1 appeared while the master was made, and stays; no "
                                        "master was written. Make again to be asked whether to "
                                        "replace it.")
                                         .arg(QDir::toNativeSeparators(file));
                show_message(text, true);
                log_.warning(QStringLiteral("%1: %2").arg(windowTitle(), text));
            } else {
                QString text = tr("Made %1 from %n frame(s), rejection %2.", nullptr,
                                  static_cast<int>(made_master.frames))
                                   .arg(QDir::toNativeSeparators(file),
                                        rejection_text(made_master.rejection).toLower());
                log_.info(QStringLiteral("%1: %2").arg(windowTitle(), text));
                for (const QString& line : made_master.device_lines) {
                    log_.info(QStringLiteral("%1: %2").arg(windowTitle(), line));
                }
                if (!made_master.device_note.isEmpty()) {
                    text += QLatin1Char(' ') + made_master.device_note;
                    log_.info(QStringLiteral("%1: %2").arg(windowTitle(), made_master.device_note));
                }
                for (const std::string& warning : made_master.warnings) {
                    text += QLatin1Char(' ') + tr("Warning: %1").arg(to_qstring(warning));
                    log_.warning(QStringLiteral("%1: %2").arg(windowTitle(), to_qstring(warning)));
                }
                QString model_problem;
                switch (made_master.model) {
                case Made::Model::written: {
                    QStringList noise;
                    for (const double value : made_master.superbias_noise) {
                        noise << QLocale::c().toString(value, 'g', 3);
                    }
                    const QString modelled = tr("Modelled it as %1, leaving out noise of %2.")
                                                 .arg(QDir::toNativeSeparators(superbias_file),
                                                      noise.join(QStringLiteral(", ")));
                    log_.info(QStringLiteral("%1: %2").arg(windowTitle(), modelled));
                    text += QLatin1Char(' ') + modelled;
                    for (const std::string& warning : made_master.superbias_warnings) {
                        text += QLatin1Char(' ') + tr("Warning: %1").arg(to_qstring(warning));
                        log_.warning(
                            QStringLiteral("%1: %2").arg(windowTitle(), to_qstring(warning)));
                    }
                    break;
                }
                case Made::Model::cancelled:
                    model_problem = tr("The model was cancelled; no superbias was written, and "
                                       "the master is taken.");
                    break;
                case Made::Model::failed:
                    model_problem = tr("The model could not be made, and the master is taken: %1")
                                        .arg(made_master.model_failure);
                    break;
                case Made::Model::appeared:
                    model_problem = tr("%1 appeared while the model was made, and stays; no "
                                       "superbias was written, and the master is taken.")
                                        .arg(QDir::toNativeSeparators(superbias_file));
                    break;
                case Made::Model::none:
                    break;
                }
                if (!model_problem.isEmpty()) {
                    log_.warning(QStringLiteral("%1: %2").arg(windowTitle(), model_problem));
                    text += QLatin1Char(' ') + model_problem;
                }
                show_message(text, !made_master.warnings.empty() ||
                                       !made_master.superbias_warnings.empty() ||
                                       !model_problem.isEmpty());
                // The master, or its model where that was written.
                if (workspace_->files()) {
                    emit made(kind_, made_master.model == Made::Model::written ? superbias_file : file);
                }
            }
            update_state();
            emit making_finished();
            if (close_when_done_) {
                close_when_done_ = false;
                close();
            }
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        });
    return true;
}

void MakeMasterDialog::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling..."), false);
    }
}

void MakeMasterDialog::closeEvent(QCloseEvent* event) {
    cancel();
    if (running_) {
        // Hidden until the work has ended: a master written before the cancellation is still
        // taken by the calibration window.
        close_when_done_ = true;
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void MakeMasterDialog::reject() {
    cancel();
    if (running_) {
        close_when_done_ = true;
        hide();
        return;
    }
    QDialog::reject();
}

void MakeMasterDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && event->mimeData() != nullptr && event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MakeMasterDialog::dropEvent(QDropEvent* event) {
    if (running_ || event->mimeData() == nullptr) {
        return;
    }
    QStringList files;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            files << url.toLocalFile();
        }
    }
    add_files(files);
    event->acceptProposedAction();
}

} // namespace starbench::app
