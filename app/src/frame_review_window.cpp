// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_window.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_plot.h"
#include "frame_review_rules_panel.h"
#include "frame_review_view.h"
#include "list_rows.h"
#include "log.h"
#include "preprocessing_frames.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/process.h>

#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace starbench::app {

namespace {

/// The thread that reads the headers of a review's frames, one after the other.
QThreadPool& facts_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return *pool;
}

/// The most frames measured at once.
constexpr int most_parallel = 6;

/// The threads of the measurements: several frames at a time, together on half the cores, so
/// that reading frames and the program go on beside them. Finding the stars of one frame gains
/// little from many threads, several frames at once much more.
QThreadPool& measure_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(most_parallel);
        return made;
    }();
    return *pool;
}

/// How long what arrives is gathered before it is shown, and how often the numbers measured are
/// written to the cache folder while measuring.
constexpr int gather_milliseconds = 250;
constexpr int save_milliseconds = 5000;

/// A pause between two frames, in hours, beyond which the plots by time draw a gap.
constexpr double pause_hours = 2.0;

/// The thread that looks for the image files of folders added, so that a slow drive never holds
/// the window.
QThreadPool& list_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return *pool;
}

/// The local files and folders of a drag.
QStringList dragged_paths(const QMimeData* data) {
    QStringList paths;
    if (data == nullptr || !data->hasUrls()) {
        return paths;
    }
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile()) {
            paths << url.toLocalFile();
        }
    }
    return paths;
}

/// A pool for moving files, so that a slow drive never holds the window.
QThreadPool& move_pool() {
    static auto* pool = [] {
        auto* made = new QThreadPool;
        made->setMaxThreadCount(1);
        return made;
    }();
    return *pool;
}

const QString rate_key = QStringLiteral("frame_review/rate");
const QString stretch_key = QStringLiteral("frame_review/stretch");
const QString linked_key = QStringLiteral("frame_review/linked");
const QString mosaics_key = QStringLiteral("frame_review/mosaics");
const QString subfolder_key = QStringLiteral("frame_review/subfolder");
const QString plots_key = QStringLiteral("frame_review/plots");
const QString axis_key = QStringLiteral("frame_review/plot_axis");
const QString formula_key = QStringLiteral("frame_review/weight_formula");
const QString rules_key = QStringLiteral("frame_review/rules");
const QString per_filter_key = QStringLiteral("frame_review/per_filter");

bool takes_typing(const QWidget* widget) {
    return qobject_cast<const QLineEdit*>(widget) != nullptr ||
           qobject_cast<const QAbstractSpinBox*>(widget) != nullptr;
}

/// Calls a function when it goes: at the end of the work it is made in, however that ends.
class AtEnd {
  public:
    explicit AtEnd(const std::function<void()>& call) : call_(call) {}
    AtEnd(const AtEnd&) = delete;
    AtEnd& operator=(const AtEnd&) = delete;
    ~AtEnd() { call_(); }

  private:
    const std::function<void()>& call_;
};

} // namespace

// --- The measurements running -------------------------------------------------------------------

namespace review {

MeasuringLoad& MeasuringLoad::instance() {
    // Made on the thread of the windows by the first measurement, and kept with the pool of the
    // measurements, whose work may end after every window has gone.
    static auto* load = new MeasuringLoad;
    return *load;
}

std::function<void()> MeasuringLoad::start(std::size_t memory, bool alone) {
    ++running_;
    alone_ += alone ? 1 : 0;
    memory_ += memory;
    return [memory, alone] {
        QMetaObject::invokeMethod(
            &instance(), [memory, alone] { instance().end(memory, alone); }, Qt::QueuedConnection);
    };
}

void MeasuringLoad::end(std::size_t memory, bool alone) {
    running_ = std::max(0, running_ - 1);
    alone_ = std::max(0, alone_ - (alone ? 1 : 0));
    memory_ -= std::min(memory_, memory);
    emit ended();
}

MovesRunning& MovesRunning::instance() {
    // Made on the thread of the windows by the first move, and kept with the pool of the moves,
    // whose work may end after every window has gone.
    static auto* moves = new MovesRunning;
    return *moves;
}

std::function<void()> MovesRunning::start() {
    ++running_;
    return [] {
        QMetaObject::invokeMethod(
            &instance(),
            [] {
                instance().running_ = std::max(0, instance().running_ - 1);
                emit instance().ended();
            },
            Qt::QueuedConnection);
    };
}

} // namespace review

// --- The list -----------------------------------------------------------------------------------

namespace review {

int column_of(Measure measure) noexcept {
    switch (measure) {
    case Measure::fwhm:
        return fwhm_column;
    case Measure::eccentricity:
        return eccentricity_column;
    case Measure::stars:
        return stars_column;
    case Measure::background:
        return background_column;
    case Measure::noise:
        return noise_column;
    case Measure::weight:
        return weight_column;
    case Measure::psf_weight:
        return psf_weight_column;
    case Measure::psf_snr:
        return psf_snr_column;
    case Measure::airmass:
        return airmass_column;
    case Measure::focus_temperature:
        return focus_temperature_column;
    }
    return fwhm_column;
}

std::optional<Measure> measure_of(int column) noexcept {
    for (const Measure measure : all_measures()) {
        if (column_of(measure) == column) {
            return measure;
        }
    }
    return std::nullopt;
}

FrameModel::FrameModel(std::vector<ReviewFrame>& frames, QObject* parent)
    : QAbstractTableModel(parent), frames_(frames) {}

void FrameModel::reset() {
    beginResetModel();
    order_.resize(frames_.size());
    for (std::size_t index = 0; index < order_.size(); ++index) {
        order_[index] = static_cast<int>(index);
    }
    best_weight_ = 0.0;
    endResetModel();
}

void FrameModel::append(int first, int added) {
    if (added <= 0) {
        return;
    }
    const int rows = static_cast<int>(order_.size());
    beginInsertRows(QModelIndex(), rows, rows + added - 1);
    for (int frame = first; frame < first + added; ++frame) {
        order_.push_back(frame);
    }
    endInsertRows();
}

void FrameModel::set_order(std::vector<int> order) {
    beginResetModel();
    order_ = std::move(order);
    find_best_weight();
    endResetModel();
}

void FrameModel::find_best_weight() {
    double best = 0.0;
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        const double value = raw_weight(static_cast<int>(i));
        if (std::isfinite(value)) {
            best = std::max(best, value);
        }
    }
    best_weight_ = best;
}

void FrameModel::frame_changed(int frame) {
    const int row = row_of(frame);
    if (row >= 0) {
        emit dataChanged(index(row, 0), index(row, column_count - 1));
    }
}

void FrameModel::refresh_all() {
    find_best_weight();
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, column_count - 1));
    }
}

int FrameModel::frame_at(int row) const {
    return row >= 0 && row < static_cast<int>(order_.size()) ? order_[static_cast<std::size_t>(row)]
                                                             : -1;
}

int FrameModel::row_of(int frame) const {
    const auto found = std::find(order_.begin(), order_.end(), frame);
    return found == order_.end() ? -1 : static_cast<int>(found - order_.begin());
}

double FrameModel::raw_weight(int frame) const {
    const ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
    const auto& numbers = each.numbers;
    if (!formula_ || recorded_weights_) {
        return numbers ? numbers->weight : FrameMeasures::missing;
    }
    const FrameMeasures values{number(frame, stars_column),
                               number(frame, fwhm_column),
                               number(frame, eccentricity_column),
                               number(frame, background_column),
                               number(frame, noise_column),
                               number(frame, psf_weight_column),
                               number(frame, psf_snr_column),
                               each.facts ? each.facts->formula_exposure : FrameMeasures::missing};
    const double result = formula_->evaluate(values);
    return result >= 0 && std::isfinite(result) ? result : FrameMeasures::missing;
}

double FrameModel::relative_weight(int frame) const {
    return best_weight_ > 0 ? raw_weight(frame) / best_weight_ : FrameMeasures::missing;
}

double FrameModel::number(int frame, int column) const {
    const ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
    const double none = std::nan("");
    switch (column) {
    case number_column:
        return frame;
    case weight_column:
        return relative_weight(frame);
    case time_column:
        return each.facts && each.facts->moment ? static_cast<double>(*each.facts->moment) : none;
    case exposure_column:
        return each.facts && each.facts->header.frame.exposure ? *each.facts->header.frame.exposure
                                                               : none;
    default:
        break;
    }
    switch (column) {
    case psf_weight_column:
    case psf_snr_column: {
        if (!each.facts) {
            return none;
        }
        const auto [weight, snr] =
            psf_figures(*each.facts, each.numbers ? &*each.numbers : nullptr);
        return column == psf_weight_column ? weight : snr;
    }
    case airmass_column:
        return each.facts ? each.facts->airmass : none;
    case focus_temperature_column:
        return each.facts ? each.facts->focus_temperature : none;
    default:
        break;
    }
    if (!each.numbers) {
        return none;
    }
    switch (column) {
    case fwhm_column:
        return each.numbers->fwhm;
    case eccentricity_column:
        return each.numbers->eccentricity;
    case stars_column:
        return static_cast<double>(each.numbers->stars);
    case background_column:
        return each.numbers->background;
    case noise_column:
        return each.numbers->noise;
    default:
        return none;
    }
}

double FrameModel::value(int frame, Measure measure) const {
    return number(frame, column_of(measure));
}

int FrameModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(order_.size());
}

int FrameModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : column_count;
}

QVariant FrameModel::data(const QModelIndex& index, int role) const {
    const int frame = frame_at(index.row());
    if (frame < 0) {
        return {};
    }
    const ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
    const int column = index.column();
    if (role == Qt::CheckStateRole && column == kept_column) {
        return each.rejected ? Qt::Unchecked : Qt::Checked;
    }
    if (role == Qt::TextAlignmentRole && column != name_column && column != filter_column &&
        column != time_column && column != kept_column) {
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role == Qt::ToolTipRole) {
        if (column == kept_column) {
            return reason_of_ ? reason_of_(frame, true) : QString();
        }
        if (column == name_column) {
            QString text = QDir::toNativeSeparators(each.path);
            const QString problem =
                problem_of_
                    ? problem_of_(frame)
                    : (each.facts_problem.isEmpty() ? each.numbers_problem : each.facts_problem);
            if (!problem.isEmpty()) {
                text += QLatin1Char('\n') + problem;
            }
            return text;
        }
        if (column >= fwhm_column && !each.numbers_problem.isEmpty()) {
            return each.numbers_problem;
        }
        return {};
    }
    if (role == Qt::ForegroundRole) {
        if (column == kept_column && each.rejected) {
            return problem_colour();
        }
        if (each.rejected) {
            return muted_text_colour();
        }
        if (column == name_column && problem_of_ && !problem_of_(frame).isEmpty()) {
            return problem_colour();
        }
        return {};
    }
    if (role == Qt::FontRole && frame == reference_ && column == name_column) {
        QFont bold;
        bold.setBold(true);
        return bold;
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    if (const auto measure = measure_of(column)) {
        if (*measure == Measure::stars) {
            return each.numbers ? QString::number(each.numbers->stars) : QString();
        }
        return measure_value_text(*measure, number(frame, column));
    }
    switch (column) {
    case kept_column:
        return reason_of_ ? reason_of_(frame, false)
                          : (each.rejected ? FrameModel::tr("rejected") : QString());
    case number_column:
        return QString::number(frame + 1);
    case name_column:
        return QFileInfo(each.path).fileName();
    case time_column:
        return each.facts ? each.facts->header.local_time : QString();
    case exposure_column:
        return each.facts && each.facts->header.frame.exposure
                   ? preprocessing::exposure_text(*each.facts->header.frame.exposure)
                   : QString();
    case filter_column:
        return each.facts ? each.facts->header.frame.filter : QString();
    default:
        return {};
    }
}

QVariant FrameModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal) {
        return {};
    }
    if (role == Qt::ToolTipRole) {
        switch (section) {
        case kept_column:
            return FrameModel::tr("Unticked: rejected, by hand or by a rule (which one it says); "
                                  "X or the box rejects a frame by hand or keeps it.");
        case number_column:
            return FrameModel::tr("The frame's place in the set as the review opened it.");
        case fwhm_column:
            return FrameModel::tr("The median FWHM of the stars, in pixels.");
        case eccentricity_column:
            return FrameModel::tr("The median eccentricity of the stars: 0 for round stars.");
        case background_column:
            return FrameModel::tr("The background level, in the frame's units.");
        case noise_column:
            return FrameModel::tr("The noise of a pixel, in the frame's units.");
        case weight_column:
            return FrameModel::tr("The weight of the stars' signal against the noise, 1 for the "
                                  "best frame measured.");
        case stars_column:
            return FrameModel::tr("The stars found.");
        case psf_weight_column:
            return FrameModel::tr("The PSF signal weight by which Integration weighs frames, from "
                                  "the PSF signal calibration or debayering wrote into the "
                                  "header; empty for frames without it.");
        case psf_snr_column:
            return FrameModel::tr("The PSF signal to noise ratio, from the header as the PSF "
                                  "signal weight.");
        case airmass_column:
            return FrameModel::tr("The airmass from the header (AIRMASS, or from the altitude).");
        case focus_temperature_column:
            return FrameModel::tr("The focuser's temperature from the header (FOCTEMP or "
                                  "FOCUSTEM), in degrees Celsius.");
        default:
            return {};
        }
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case kept_column:
        return FrameModel::tr("Keep");
    case number_column:
        return QStringLiteral("#");
    case psf_weight_column:
    case psf_snr_column:
    case airmass_column:
    case focus_temperature_column:
        return measure_name(*measure_of(section));
    case name_column:
        return FrameModel::tr("Frame");
    case time_column:
        return FrameModel::tr("Time");
    case exposure_column:
        return FrameModel::tr("Exposure");
    case filter_column:
        return FrameModel::tr("Filter");
    case fwhm_column:
        return FrameModel::tr("FWHM");
    case eccentricity_column:
        return FrameModel::tr("Eccentricity");
    case stars_column:
        return FrameModel::tr("Stars");
    case background_column:
        return FrameModel::tr("Background");
    case noise_column:
        return FrameModel::tr("Noise");
    case weight_column:
        return FrameModel::tr("Weight");
    default:
        return {};
    }
}

Qt::ItemFlags FrameModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == kept_column) {
        flags |= Qt::ItemIsUserCheckable;
    }
    return flags;
}

bool FrameModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::CheckStateRole || index.column() != kept_column) {
        return false;
    }
    const int frame = frame_at(index.row());
    if (frame < 0) {
        return false;
    }
    const bool rejected = value.toInt() == Qt::Unchecked;
    emit mark_toggled(frame, rejected);
    return true;
}

void FrameModel::sort(int column, Qt::SortOrder order) {
    const bool ascending = order == Qt::AscendingOrder;
    const auto text_of = [this, column](int frame) -> QString {
        const ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
        if (column == name_column) {
            return QFileInfo(each.path).fileName();
        }
        if (column == filter_column) {
            return each.facts ? each.facts->header.frame.filter : QString();
        }
        return {};
    };
    beginResetModel();
    std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
        if (column == kept_column) {
            const bool ra = frames_[static_cast<std::size_t>(a)].rejected;
            const bool rb = frames_[static_cast<std::size_t>(b)].rejected;
            return ascending ? (!ra && rb) : (ra && !rb);
        }
        if (column == name_column || column == filter_column) {
            const QString ta = text_of(a);
            const QString tb = text_of(b);
            if (ta.isEmpty() != tb.isEmpty()) {
                return tb.isEmpty();
            }
            return ascending ? preprocessing::natural_less(ta, tb)
                             : preprocessing::natural_less(tb, ta);
        }
        const double va = number(a, column);
        const double vb = number(b, column);
        // Frames without the value last, whichever way.
        if (std::isnan(va) != std::isnan(vb)) {
            return std::isnan(vb);
        }
        if (std::isnan(va)) {
            return false;
        }
        return ascending ? va < vb : va > vb;
    });
    endResetModel();
}

} // namespace review

// --- The window ---------------------------------------------------------------------------------

FrameReviewWindow::FrameReviewWindow(QSettings* store, QWidget* parent)
    : QWidget(parent), store_(store) {
    setObjectName(QStringLiteral("frame_review"));
    setWindowTitle(tr("Frame Review"));
    // Several frames at once, together on half the cores (see measure_pool).
    const int cores = std::max(1, QThread::idealThreadCount());
    parallel_ = std::clamp(cores / 4, 1, most_parallel);
    measurement_ = [threads = static_cast<unsigned>(std::max(1, cores / 2 / parallel_))](
                       const QString& path, const std::atomic<bool>& stop) {
        return review::measure_frame(path, stop, threads);
    };

    cache_ = new review::FrameCache(this);
    model_ = new review::FrameModel(frames_, this);
    model_->set_problem_source([this](int frame) {
        if (cache_->state(frame) == review::FrameCache::State::failed) {
            return cache_->problem(frame);
        }
        return frames_[static_cast<std::size_t>(frame)].facts_problem;
    });
    model_->set_reason_source([this](int frame, bool whole) { return reason_of(frame, whole); });

    // The row of going through the frames and of how they are shown.
    first_button_ = new QPushButton(tr("First"), this);
    first_button_->setObjectName(QStringLiteral("first"));
    first_button_->setToolTip(tr("The first frame of the list (Home)."));
    previous_button_ = new QPushButton(tr("Previous"), this);
    previous_button_->setObjectName(QStringLiteral("previous"));
    previous_button_->setToolTip(tr("The frame before in the list (Left, Up, or the wheel over "
                                    "the list)."));
    play_button_ = new QPushButton(tr("Play"), this);
    play_button_->setObjectName(QStringLiteral("play"));
    play_button_->setToolTip(tr("Shows the frames one after the other at the rate set, round and "
                                "round, until Pause (Space)."));
    next_button_ = new QPushButton(tr("Next"), this);
    next_button_->setObjectName(QStringLiteral("next"));
    next_button_->setToolTip(tr("The next frame of the list (Right, Down, or the wheel over the "
                                "list)."));
    last_button_ = new QPushButton(tr("Last"), this);
    last_button_->setObjectName(QStringLiteral("last"));
    last_button_->setToolTip(tr("The last frame of the list (End)."));
    auto* rate_label = new QLabel(tr("Rate"), this);
    rate_box_ = new QDoubleSpinBox(this);
    rate_box_->setObjectName(QStringLiteral("rate"));
    rate_box_->setLocale(QLocale::c());
    rate_box_->setRange(0.5, 30.0);
    rate_box_->setDecimals(1);
    rate_box_->setSingleStep(0.5);
    rate_box_->setSuffix(tr(" frames/s"));
    rate_box_->setToolTip(tr("How many frames Play shows a second. A frame not read yet holds "
                             "the play until it is."));
    rate_label->setBuddy(rate_box_);
    fit_button_ = new QPushButton(tr("Fit"), this);
    fit_button_->setObjectName(QStringLiteral("fit"));
    fit_button_->setToolTip(tr("Shows each frame whole (F)."));
    actual_button_ = new QPushButton(tr("Actual Pixels"), this);
    actual_button_->setObjectName(QStringLiteral("actual_pixels"));
    actual_button_->setToolTip(tr("One pixel of the frame to one pixel of the screen (1); the "
                                  "full frame is read for it."));
    auto* stretch_label = new QLabel(tr("Stretch"), this);
    stretch_box_ = new QComboBox(this);
    stretch_box_->setObjectName(QStringLiteral("stretch"));
    stretch_box_->addItem(tr("One for all"));
    stretch_box_->addItem(tr("Each frame"));
    stretch_box_->setToolTip(
        tr("One for all shows every frame with the stretch of the reference frame, so that a "
           "brighter sky, haze or thin cloud shows as a change. Each frame stretches every frame "
           "by itself, so that its detail shows."));
    stretch_label->setBuddy(stretch_box_);
    link_box_ = new QCheckBox(tr("Link Channels"), this);
    link_box_->setObjectName(QStringLiteral("link_channels"));
    link_box_->setToolTip(tr("On, the channels of colour frames are stretched together and a "
                             "change of colour shows; off, each by itself."));
    auto* mosaic_label = new QLabel(tr("Mosaics"), this);
    mosaic_box_ = new QComboBox(this);
    mosaic_box_->setObjectName(QStringLiteral("mosaics"));
    mosaic_box_->addItem(tr("Grey"));
    mosaic_box_->addItem(tr("Quick colour"));
    mosaic_box_->setToolTip(
        tr("How frames of a colour camera that are not debayered are shown: in grey, the cells "
           "of the colour filter array averaged, or in a quick colour from their red, green and "
           "blue sites. Only the picture changes, no file."));
    mosaic_label->setBuddy(mosaic_box_);
    reference_button_ = new QPushButton(tr("Set as Reference"), this);
    reference_button_->setObjectName(QStringLiteral("set_reference"));
    reference_button_->setToolTip(tr("Makes the frame shown the reference: its stretch is the one "
                                     "for all, and C held shows it in the place of any frame."));
    auto* controls = new QHBoxLayout;
    form_layout::set_row(*controls);
    for (QWidget* widget :
         std::initializer_list<QWidget*>{first_button_, previous_button_, play_button_,
                                         next_button_, last_button_, rate_label, rate_box_}) {
        controls->addWidget(widget);
    }
    controls->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    controls->addWidget(fit_button_);
    controls->addWidget(actual_button_);
    controls->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    for (QWidget* widget : std::initializer_list<QWidget*>{stretch_label, stretch_box_, link_box_,
                                                           mosaic_label, mosaic_box_}) {
        controls->addWidget(widget);
    }
    controls->addStretch(1);
    controls->addWidget(reference_button_);

    // The list and the picture.
    list_ = new QTreeView(this);
    list_->setObjectName(QStringLiteral("frames"));
    list_->setModel(model_);
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    // Several rows for Remove Selected; the current row is the frame shown.
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setSelectionBehavior(QAbstractItemView::SelectRows);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setTextElideMode(Qt::ElideMiddle);
    use_list_rows(*list_);
    list_->header()->setSectionsClickable(true);
    list_->header()->setSortIndicatorShown(true);
    list_->header()->setSortIndicator(review::number_column, Qt::AscendingOrder);
    list_->header()->setStretchLastSection(false);
    {
        const int character = list_->fontMetrics().averageCharWidth();
        const std::array<int, review::column_count> widths{16, 5,  24, 16, 8, 7, 7, 8,
                                                           6,  10, 9,  7,  8, 8, 7, 8};
        for (int column = 0; column < review::column_count; ++column) {
            list_->header()->resizeSection(
                column, character * widths[static_cast<std::size_t>(column)] + 16);
        }
    }
    list_->installEventFilter(this);
    list_->viewport()->installEventFilter(this);

    view_ = new FrameReviewView(this);
    view_->installEventFilter(this);
    caption_ = new SteadyText(this);
    caption_->setObjectName(QStringLiteral("caption"));
    caption_->set_least_lines(1);
    caption_->set_most_lines(1);
    state_line_ = new SteadyText(this);
    state_line_->setObjectName(QStringLiteral("state"));
    state_line_->set_least_lines(1);
    state_line_->set_most_lines(1);
    {
        QPalette palette = state_line_->palette();
        palette.setColor(QPalette::WindowText, secondary_text_colour());
        state_line_->setPalette(palette);
    }
    auto* picture_part = new QWidget(this);
    auto* picture_column = new QVBoxLayout(picture_part);
    picture_column->setContentsMargins(0, 0, 0, 0);
    picture_column->setSpacing(form_layout::row_spacing);
    picture_column->addWidget(view_, 1);
    picture_column->addWidget(caption_);
    picture_column->addWidget(state_line_);

    // Above the list: which list it is, and the row that puts frames in and takes them out.
    source_line_ = new SteadyText(this);
    source_line_->setObjectName(QStringLiteral("source"));
    source_line_->set_least_lines(3);
    source_line_->set_most_lines(3);
    add_files_button_ = new QPushButton(tr("Add Files..."), this);
    add_files_button_->setObjectName(QStringLiteral("add_files"));
    add_files_button_->setToolTip(
        tr("Adds image files to the review's own list, after the frames there; a file in the "
           "review already is not added again. Files and folders can also be dropped here."));
    add_folder_button_ = new QPushButton(tr("Add Folder..."), this);
    add_folder_button_->setObjectName(QStringLiteral("add_folder"));
    add_folder_button_->setToolTip(tr("Adds the image files of a folder and its subfolders (FITS, "
                                      "XISF, TIFF, camera raw) to the review's own list."));
    remove_button_ = new QPushButton(tr("Remove Selected"), this);
    remove_button_->setObjectName(QStringLiteral("remove_selected"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    remove_button_->setToolTip(tr("Takes the selected frames out of the review. Their files stay "
                                  "where they are."));
    clear_button_ = new QPushButton(tr("Clear"), this);
    clear_button_->setObjectName(QStringLiteral("clear"));
    set_button_look(*clear_button_, ButtonLook::quiet);
    clear_button_->setToolTip(tr("Takes every frame out of the review, which then has an empty "
                                 "list of its own. No file is touched."));
    auto* list_buttons = new QHBoxLayout;
    form_layout::set_row(*list_buttons);
    list_buttons->addWidget(add_files_button_);
    list_buttons->addWidget(add_folder_button_);
    list_buttons->addWidget(remove_button_);
    list_buttons->addWidget(clear_button_);
    list_buttons->addStretch(1);
    auto* list_part = new QWidget(this);
    auto* list_column = new QVBoxLayout(list_part);
    list_column->setContentsMargins(0, 0, 0, 0);
    list_column->setSpacing(form_layout::row_spacing);
    list_column->addWidget(source_line_);
    list_column->addLayout(list_buttons);
    list_column->addWidget(list_, 1);

    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("split"));
    split->setChildrenCollapsible(false);
    split->addWidget(list_part);
    split->addWidget(picture_part);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);

    // The numbers.
    measure_button_ = new QPushButton(tr("Measure"), this);
    measure_button_->setObjectName(QStringLiteral("measure"));
    measure_button_->setToolTip(
        tr("Measures the stars of the frames not measured yet, those in view in the list first: "
           "FWHM, eccentricity, stars, background, noise and weight. Numbers measured once are "
           "kept until the file changes. The review works without them."));
    measure_anew_button_ = new QPushButton(tr("Measure Anew"), this);
    measure_anew_button_->setObjectName(QStringLiteral("measure_anew"));
    set_button_look(*measure_anew_button_, ButtonLook::quiet);
    measure_anew_button_->setToolTip(tr("Forgets the numbers kept of the frames in the review "
                                        "and measures them again."));
    auto* plot_label = new QLabel(tr("Plot"), this);
    for (std::size_t strip = 0; strip < plot_boxes_.size(); ++strip) {
        auto* box = new QComboBox(this);
        box->setObjectName(strip == 0 ? QStringLiteral("plotted")
                                      : QStringLiteral("plotted_%1").arg(strip + 1));
        if (strip > 0) {
            box->addItem(tr("None"), -1);
        }
        for (const review::Measure measure : review::all_measures()) {
            box->addItem(review::measure_title(measure), static_cast<int>(measure));
        }
        box->setToolTip(tr("The measures the plots show, one above the other over the list. A "
                           "click on a plot shows that frame; its menu adds a rule or rejects "
                           "the frames above or below a value."));
        plot_boxes_[strip] = box;
    }
    plot_label->setBuddy(plot_boxes_[0]);
    auto* axis_label = new QLabel(tr("Along"), this);
    axis_box_ = new QComboBox(this);
    axis_box_->setObjectName(QStringLiteral("plot_axis"));
    axis_box_->addItem(tr("List order"));
    axis_box_->addItem(tr("Time"));
    axis_box_->setToolTip(tr("The horizontal axis of the plots: the order of the list, or the "
                             "time of the exposures with the pauses between nights shown."));
    axis_label->setBuddy(axis_box_);
    count_label_ = new QLabel(this);
    count_label_->setObjectName(QStringLiteral("kept_count"));
    auto* numbers_row = new QHBoxLayout;
    form_layout::set_row(*numbers_row);
    numbers_row->addWidget(measure_button_);
    numbers_row->addWidget(measure_anew_button_);
    numbers_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    numbers_row->addWidget(plot_label);
    for (QComboBox* box : plot_boxes_) {
        numbers_row->addWidget(box);
    }
    numbers_row->addWidget(axis_label);
    numbers_row->addWidget(axis_box_);
    numbers_row->addStretch(1);
    numbers_row->addWidget(count_label_);
    plot_ = new FrameReviewPlot(this);
    rules_panel_ = new FrameReviewRulesPanel(this);
    rules_panel_->set_keep_limit([this](const review::Rule& rule, const review::Rule& changed) {
        // The limit of the first group with one stays where it is.
        const auto at = std::find(rules_.begin(), rules_.end(), rule);
        if (at == rules_.end()) {
            return std::nan("");
        }
        const auto k = static_cast<std::size_t>(at - rules_.begin());
        if (k >= outcome_.limits.size()) {
            return std::nan("");
        }
        const review::MeasureTable table = measure_table();
        const std::vector<double>& values = table[static_cast<std::size_t>(changed.measure)];
        for (std::size_t group = 0; group < outcome_.limits[k].size(); ++group) {
            const double limit = outcome_.limits[k][group];
            if (!std::isfinite(limit)) {
                continue;
            }
            std::vector<double> sorted;
            for (std::size_t frame = 0; frame < values.size(); ++frame) {
                if (grouping_.group_of[frame] == static_cast<int>(group) &&
                    std::isfinite(values[frame])) {
                    sorted.push_back(values[frame]);
                }
            }
            std::sort(sorted.begin(), sorted.end());
            return review::amount_at(changed, limit, review::statistics_of(sorted), sorted);
        }
        return std::nan("");
    });
    auto* rules_and_plots = new QSplitter(Qt::Horizontal, this);
    rules_and_plots->setObjectName(QStringLiteral("rules_and_plots"));
    rules_and_plots->setChildrenCollapsible(false);
    rules_and_plots->addWidget(rules_panel_);
    rules_and_plots->addWidget(plot_);
    rules_and_plots->setStretchFactor(0, 0);
    rules_and_plots->setStretchFactor(1, 1);
    auto* numbers_part = new QWidget(this);
    auto* numbers_column = new QVBoxLayout(numbers_part);
    numbers_column->setContentsMargins(0, 0, 0, 0);
    numbers_column->setSpacing(form_layout::row_spacing);
    numbers_column->addLayout(numbers_row);
    formula_bar_ = new QWidget(this);
    auto* formula_row = new QHBoxLayout(formula_bar_);
    form_layout::set_row(*formula_row);
    formula_field_ = new QLineEdit(this);
    formula_field_->setObjectName(QStringLiteral("review_weight_formula"));
    formula_field_->setMaxLength(512);
    formula_field_->setPlaceholderText(tr("Default weight"));
    formula_field_->setToolTip(
        tr("Changes the weight plot and rules. Use fwhm, eccentricity, "
           "stars (detected candidates), background, noise, exposure (seconds), psf_signal or snr. "
           "Missing values leave gaps. Example: stars / max(fwhm, 0.1)"));
    auto* formula_label = new QLabel(tr("Weight formula"), this);
    formula_label->setBuddy(formula_field_);
    formula_row->addWidget(formula_label);
    formula_row->addWidget(formula_field_, 1);
    auto* status = new SteadyText(this);
    status->set_possible_texts({tr("Invalid – previous weights")});
    formula_row->addWidget(status, 1);
    formula_row->setStretch(1, 3);
    numbers_column->addWidget(formula_bar_);
    numbers_column->addWidget(rules_and_plots, 1);

    // What the marks do.
    send_pages_ = new QStackedWidget(this);
    send_pages_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto* list_page = new QWidget(send_pages_);
    leave_out_button_ = new QPushButton(list_page);
    leave_out_button_->setObjectName(QStringLiteral("leave_out"));
    auto* list_row = new QHBoxLayout(list_page);
    form_layout::set_row(*list_row);
    list_row->addWidget(leave_out_button_);
    list_row->addStretch(1);
    auto* files_page = new QWidget(send_pages_);
    auto* target_label = new QLabel(tr("To"), files_page);
    target_box_ = new QComboBox(files_page);
    target_box_->setObjectName(QStringLiteral("target"));
    target_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    target_label->setBuddy(target_box_);
    add_kept_button_ = new QPushButton(tr("Add Kept"), files_page);
    add_kept_button_->setObjectName(QStringLiteral("add_kept"));
    add_kept_button_->setToolTip(tr("Adds the frames kept, in the order of the list, to the "
                                    "window of frames chosen under To."));
    auto* files_row = new QHBoxLayout(files_page);
    form_layout::set_row(*files_row);
    files_row->addWidget(target_label);
    files_row->addWidget(target_box_);
    files_row->addWidget(add_kept_button_);
    files_row->addStretch(1);
    send_pages_->addWidget(list_page);
    send_pages_->addWidget(files_page);
    // A new review has a list of its own.
    send_pages_->setCurrentIndex(1);

    auto* subfolder_label = new QLabel(tr("Subfolder"), this);
    subfolder_field_ = new QLineEdit(this);
    subfolder_field_->setObjectName(QStringLiteral("subfolder"));
    subfolder_field_->setToolTip(tr("The subfolder beside the files that Move Rejected Files "
                                    "moves them into; it is made where it is not there."));
    subfolder_label->setBuddy(subfolder_field_);
    move_button_ = new QPushButton(tr("Move Rejected Files..."), this);
    move_button_->setObjectName(QStringLiteral("move_rejected"));
    move_button_->setToolTip(tr("Moves the rejected files into the subfolder beside them, after "
                                "a question. Nothing is deleted or written over."));
    move_back_button_ = new QPushButton(tr("Move Back"), this);
    move_back_button_->setObjectName(QStringLiteral("move_back"));
    set_button_look(*move_back_button_, ButtonLook::quiet);
    move_back_button_->setToolTip(tr("Moves the files moved while this window is open back to "
                                     "where they were, unless their place has been taken."));
    auto* marks_row = new QHBoxLayout;
    form_layout::set_row(*marks_row);
    marks_row->addWidget(send_pages_);
    marks_row->addStretch(1);
    marks_row->addWidget(subfolder_label);
    marks_row->addWidget(subfolder_field_);
    marks_row->addWidget(move_button_);
    marks_row->addWidget(move_back_button_);

    // The message line, with the question of a move.
    message_ = new SteadyText(this);
    message_->setObjectName(QStringLiteral("message"));
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_->set_least_lines(2);
    question_ = new QStackedWidget(this);
    question_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* no_question = new QWidget(question_);
    auto* answers = new QWidget(question_);
    confirm_button_ = new QPushButton(tr("Move"), answers);
    confirm_button_->setObjectName(QStringLiteral("confirm_move"));
    cancel_button_ = new QPushButton(tr("Cancel"), answers);
    cancel_button_->setObjectName(QStringLiteral("cancel_move"));
    auto* answers_row = new QHBoxLayout(answers);
    form_layout::set_row(*answers_row);
    answers_row->addWidget(confirm_button_);
    answers_row->addWidget(cancel_button_);
    auto* add_answers = new QWidget(question_);
    add_confirm_button_ = new QPushButton(tr("Add"), add_answers);
    add_confirm_button_->setObjectName(QStringLiteral("confirm_add"));
    add_cancel_button_ = new QPushButton(tr("Cancel"), add_answers);
    add_cancel_button_->setObjectName(QStringLiteral("cancel_add"));
    auto* add_row = new QHBoxLayout(add_answers);
    form_layout::set_row(*add_row);
    add_row->addWidget(add_confirm_button_);
    add_row->addWidget(add_cancel_button_);
    auto* replace_answers = new QWidget(question_);
    replace_button_ = new QPushButton(tr("Replace"), replace_answers);
    replace_button_->setObjectName(QStringLiteral("confirm_replace"));
    keep_button_ = new QPushButton(tr("Keep Own List"), replace_answers);
    keep_button_->setObjectName(QStringLiteral("keep_own_list"));
    auto* replace_row = new QHBoxLayout(replace_answers);
    form_layout::set_row(*replace_row);
    replace_row->addWidget(replace_button_);
    replace_row->addWidget(keep_button_);
    // In the order of Question, so that each question's page is its number.
    question_->addWidget(no_question);
    question_->addWidget(answers);
    question_->addWidget(add_answers);
    question_->addWidget(replace_answers);
    auto* message_row = new QHBoxLayout;
    form_layout::set_row(*message_row);
    message_row->addWidget(message_, 1);
    message_row->addWidget(question_, 0, Qt::AlignTop);

    // The frames above, the numbers below: the picture keeps the most room.
    numbers_split_ = new QSplitter(Qt::Vertical, this);
    numbers_split_->setObjectName(QStringLiteral("numbers_split"));
    numbers_split_->setChildrenCollapsible(false);
    numbers_split_->addWidget(split);
    numbers_split_->addWidget(numbers_part);
    numbers_split_->setStretchFactor(0, 3);
    numbers_split_->setStretchFactor(1, 1);

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(controls);
    layout->addWidget(numbers_split_, 1);
    layout->addLayout(marks_row);
    layout->addLayout(message_row);

    play_timer_ = new QTimer(this);
    connect(play_timer_, &QTimer::timeout, this, &FrameReviewWindow::play_tick);
    gather_timer_ = new QTimer(this);
    gather_timer_->setSingleShot(true);
    gather_timer_->setInterval(gather_milliseconds);
    connect(gather_timer_, &QTimer::timeout, this, &FrameReviewWindow::flush);
    save_timer_ = new QTimer(this);
    save_timer_->setSingleShot(true);
    save_timer_->setInterval(save_milliseconds);
    connect(save_timer_, &QTimer::timeout, this, [this] { save_numbers(); });

    // The choices as the user left them.
    const auto stored = [this](const QString& key, const QVariant& fallback) {
        return store_ != nullptr ? store_->value(key, fallback) : fallback;
    };
    rate_box_->setValue(stored(rate_key, 4.0).toDouble());
    stretch_ = stored(stretch_key, QStringLiteral("common")).toString() == QLatin1String("each")
                   ? Stretch::each
                   : Stretch::common;
    stretch_box_->setCurrentIndex(stretch_ == Stretch::each ? 1 : 0);
    linked_ = stored(linked_key, true).toBool();
    link_box_->setChecked(linked_);
    const bool colour =
        stored(mosaics_key, QStringLiteral("grey")).toString() == QLatin1String("colour");
    mosaic_box_->setCurrentIndex(colour ? 1 : 0);
    cache_->set_look(colour ? review::MosaicLook::colour : review::MosaicLook::grey);
    subfolder_field_->setText(stored(subfolder_key, QStringLiteral("rejected")).toString());
    {
        std::vector<review::Measure> plotted;
        for (const QString& key :
             stored(plots_key, QStringList{QStringLiteral("fwhm")}).toStringList()) {
            if (const auto measure = review::measure_of_key(key)) {
                plotted.push_back(*measure);
            }
        }
        set_plotted_measures(plotted);
        set_plot_by_time(stored(axis_key, QStringLiteral("order")).toString() ==
                         QLatin1String("time"));
        std::vector<review::Rule> rules;
        for (const QString& key : stored(rules_key, QStringList()).toStringList()) {
            if (const auto rule = review::rule_of_key(key)) {
                rules.push_back(*rule);
            }
        }
        per_filter_ = stored(per_filter_key, false).toBool();
        rules_panel_->set_per_filter(per_filter_);
        set_rules(std::move(rules));
    }

    connect(formula_field_, &QLineEdit::textChanged, this, [this, status](const QString& text) {
        try {
            std::optional<WeightFormula> formula;
            if (!text.trimmed().isEmpty()) {
                formula.emplace(text.toStdString());
            }
            model_->set_weight_formula(std::move(formula));
            status->clear();
            status->setToolTip({});
            if (!own_rules_) {
                store_choice(formula_key, text);
            }
            apply_rules();
        } catch (const ParameterError& error) {
            status->setText(tr("Invalid – previous weights"));
            status->setToolTip(QString::fromStdString(error.problem()));
        }
    });
    connect(formula_field_, &QLineEdit::textEdited, this, [this] {
        if (plotted_.empty() || plotted_.front() != review::Measure::weight) {
            set_plotted_measures({review::Measure::weight});
        }
    });
    formula_field_->setText(stored(formula_key, QString()).toString());
    connect(first_button_, &QPushButton::clicked, this, &FrameReviewWindow::first);
    connect(previous_button_, &QPushButton::clicked, this, &FrameReviewWindow::previous);
    connect(next_button_, &QPushButton::clicked, this, &FrameReviewWindow::next);
    connect(last_button_, &QPushButton::clicked, this, &FrameReviewWindow::last);
    connect(play_button_, &QPushButton::clicked, this, [this] { playing_ ? pause() : play(); });
    connect(rate_box_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        store_choice(rate_key, value);
        if (playing_) {
            play_timer_->start(static_cast<int>(std::lround(1000.0 / value)));
        }
    });
    connect(fit_button_, &QPushButton::clicked, view_, &FrameReviewView::zoom_to_fit);
    connect(actual_button_, &QPushButton::clicked, view_, &FrameReviewView::zoom_actual_pixels);
    connect(stretch_box_, &QComboBox::currentIndexChanged, this,
            [this](int index) { set_stretch(index == 1 ? Stretch::each : Stretch::common); });
    connect(link_box_, &QCheckBox::toggled, this, &FrameReviewWindow::set_linked);
    connect(mosaic_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        set_mosaic_look(index == 1 ? review::MosaicLook::colour : review::MosaicLook::grey);
    });
    connect(reference_button_, &QPushButton::clicked, this, [this] { set_reference(current_); });
    connect(list_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& index) {
                const int frame = model_->frame_at(index.row());
                if (frame >= 0 && frame != current_) {
                    direction_ = model_->row_of(frame) >= row_of_current() ? 1 : -1;
                    show_frame(frame);
                }
            });
    connect(list_->header(), &QHeaderView::sortIndicatorChanged, this,
            [this](int column, Qt::SortOrder order) { sort(column, order); });
    connect(model_, &review::FrameModel::mark_toggled, this, &FrameReviewWindow::set_rejected);
    connect(view_, &FrameReviewView::view_changed, this, [this] {
        cache_->set_full_wanted(view_->needs_full());
        refresh_picture();
    });
    for (QComboBox* box : plot_boxes_) {
        connect(box, &QComboBox::currentIndexChanged, this, [this] {
            std::vector<review::Measure> measures;
            for (QComboBox* each : plot_boxes_) {
                const int value = each->currentData().toInt();
                if (value >= 0) {
                    measures.push_back(static_cast<review::Measure>(value));
                }
            }
            set_plotted_measures(std::move(measures));
        });
    }
    connect(axis_box_, &QComboBox::currentIndexChanged, this,
            [this](int index) { set_plot_by_time(index == 1); });
    connect(plot_, &FrameReviewPlot::point_clicked, this, [this](int row) {
        const int frame = model_->frame_at(row);
        if (frame >= 0) {
            direction_ = row >= row_of_current() ? 1 : -1;
            show_frame(frame);
        }
    });
    connect(plot_, &FrameReviewPlot::reject_beyond, this,
            [this](review::Measure measure, double value, bool above) {
                reject_beyond(review::column_of(measure), value, above);
            });
    connect(plot_, &FrameReviewPlot::add_rule, this,
            [this](review::Measure measure, review::Side side, double value) {
                review::Rule rule;
                rule.measure = measure;
                rule.side = side;
                rule.kind = review::LimitKind::value;
                rule.amount = value;
                choose_rule(add_rule(rule));
            });
    connect(plot_, &FrameReviewPlot::limit_dragged, this, &FrameReviewWindow::drag_limit);
    connect(rules_panel_, &FrameReviewRulesPanel::rules_changed, this,
            [this](const std::vector<review::Rule>& rules) { set_rules(rules); });
    connect(rules_panel_, &FrameReviewRulesPanel::chosen_changed, this,
            &FrameReviewWindow::choose_rule);
    connect(rules_panel_, &FrameReviewRulesPanel::per_filter_changed, this,
            &FrameReviewWindow::set_per_filter);
    connect(rules_panel_, &FrameReviewRulesPanel::drop_hand_marks, this,
            &FrameReviewWindow::drop_hand_marks);
    connect(measure_button_, &QPushButton::clicked, this,
            [this] { measuring() ? stop_measuring() : measure(); });
    connect(measure_anew_button_, &QPushButton::clicked, this, &FrameReviewWindow::measure_anew);
    connect(leave_out_button_, &QPushButton::clicked, this, [this] { leave_out_in_list(); });
    connect(add_kept_button_, &QPushButton::clicked, this,
            [this] { add_kept_to(target_box_->currentData().toString()); });
    connect(subfolder_field_, &QLineEdit::textEdited, this,
            [this](const QString& text) { store_choice(subfolder_key, text); });
    connect(move_button_, &QPushButton::clicked, this, [this] { ask_move(); });
    connect(confirm_button_, &QPushButton::clicked, this, &FrameReviewWindow::confirm_move);
    connect(cancel_button_, &QPushButton::clicked, this, &FrameReviewWindow::cancel_move);
    connect(move_back_button_, &QPushButton::clicked, this, &FrameReviewWindow::move_back);
    connect(add_confirm_button_, &QPushButton::clicked, this, &FrameReviewWindow::confirm_add);
    connect(add_cancel_button_, &QPushButton::clicked, this, &FrameReviewWindow::cancel_add);
    connect(replace_button_, &QPushButton::clicked, this, &FrameReviewWindow::confirm_replace);
    connect(keep_button_, &QPushButton::clicked, this, &FrameReviewWindow::keep_own_list);
    connect(add_files_button_, &QPushButton::clicked, this, &FrameReviewWindow::choose_files);
    connect(add_folder_button_, &QPushButton::clicked, this, &FrameReviewWindow::choose_folder);
    connect(remove_button_, &QPushButton::clicked, this, [this] { remove_selected(); });
    connect(clear_button_, &QPushButton::clicked, this, &FrameReviewWindow::clear_frames);
    connect(list_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &FrameReviewWindow::update_buttons);
    connect(cache_, &review::FrameCache::reduced_ready, this, [this](int index) {
        model_->frame_changed(index);
        if (index == current_ || index == reference_ || index == shown_) {
            refresh_picture();
        } else if (index == waiting_for_) {
            update_caption();
        }
        if (index == waiting_for_ && cache_->state(index) == review::FrameCache::State::failed) {
            // Playing passes over it at the next beat.
            waiting_for_ = -1;
        }
    });
    connect(cache_, &review::FrameCache::full_ready, this, [this](int index) {
        if (index == current_ || index == reference_) {
            refresh_picture();
        }
    });
    connect(cache_, &review::FrameCache::changed, this, [this](int index) {
        frames_[static_cast<std::size_t>(index)].numbers.reset();
        frames_[static_cast<std::size_t>(index)].numbers_problem.clear();
        model_->frame_changed(index);
        gather();
        if (index == current_) {
            request_reads(direction_);
            refresh_picture();
        }
    });
    connect(&FileTargets::instance(), &FileTargets::targets_changed, this,
            &FrameReviewWindow::update_targets);
    // A measurement ended, also one of a window closed: a frame waiting for its room may start.
    connect(&review::MeasuringLoad::instance(), &review::MeasuringLoad::ended, this,
            &FrameReviewWindow::measure_next);
    // A move ended, also one of a window closed: the file actions may act again.
    connect(&review::MovesRunning::instance(), &review::MovesRunning::ended, this,
            &FrameReviewWindow::update_buttons);

    setAcceptDrops(true);
    update_targets();
    update_count();
    update_buttons();
    show_message(empty_text());
}

FrameReviewWindow::~FrameReviewWindow() {
    // Without a word in the log, which may have gone before the window.
    review::save_numbers();
    if (facts_stop_) {
        facts_stop_->store(true);
    }
    if (measure_stop_) {
        measure_stop_->store(true);
    }
    cache_->stop();
}

void FrameReviewWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!moving() && !dragged_paths(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void FrameReviewWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!moving() && !dragged_paths(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void FrameReviewWindow::dropEvent(QDropEvent* event) {
    const QStringList paths = dragged_paths(event->mimeData());
    if (moving() || paths.isEmpty()) {
        return;
    }
    event->acceptProposedAction();
    add_frames(paths);
}

void FrameReviewWindow::closeEvent(QCloseEvent* event) {
    if (!may_close(*this, *this)) {
        event->ignore();
        return;
    }
    pause();
    stop_measuring();
    save_numbers();
    if (facts_stop_) {
        facts_stop_->store(true);
    }
    cache_->stop();
    QWidget::closeEvent(event);
}

void FrameReviewWindow::store_choice(const QString& key, const QVariant& value) const {
    if (store_ != nullptr) {
        store_->setValue(key, value);
    }
}

void FrameReviewWindow::set_memory_budget(std::size_t bytes) {
    cache_->set_budget(std::max<std::size_t>(bytes, std::size_t{256} << 20U));
}

void FrameReviewWindow::set_frames(const QStringList& files, QPointer<FrameReviewButtons> list) {
    show_frames(files, list, nullptr);
}

void FrameReviewWindow::show_frames(const QStringList& files, QPointer<FrameReviewButtons> list,
                                    const FrameReviewRequest* request) {
    pause();
    if (measure_stop_) {
        measure_stop_->store(true);
        measure_stop_.reset();
        measure_button_->setText(tr("Measure"));
    }
    in_flight_.clear();
    if (facts_stop_) {
        facts_stop_->store(true);
        facts_stop_.reset();
    }
    close_question();
    frames_.clear();
    leave_stack();
    if (request) {
        stack_current_ = request->still_current;
        take_request_rules(*request);
        for (const auto& [path, mark] : request->marks) {
            review::set_hand_mark(path, mark);
        }
        if (request->accepted) {
            request->accepted();
        }
    }
    frames_.reserve(static_cast<std::size_t>(files.size()));
    for (const QString& file : files) {
        review::ReviewFrame frame;
        frame.path = file;
        frame.original = file;
        frame.hand = review::hand_mark(file);
        if (request && request->numbers.contains(file)) {
            frame.numbers = request->numbers.at(file);
        }
        frames_.push_back(std::move(frame));
    }
    cache_->set_files(files);
    model_->reset();
    list_->header()->setSortIndicator(review::number_column, Qt::AscendingOrder);
    list_source_ = list;
    from_list_ = list != nullptr;
    list_name_ = from_list_ ? list->name() : QString();
    if (from_list_) {
        leave_out_button_->setText(tr("Leave Out in %1").arg(list->name()));
        leave_out_button_->setToolTip(
            list->by_hand()
                ? tr("Leaves the frames rejected by hand out of the stack of %1 under review, and "
                     "takes those no longer rejected by hand back, as one action that its Undo "
                     "Review takes back. What the rules reject, the run leaves out by the "
                     "stack's own rules.")
                      .arg(list->name())
            : list->unticks()
                ? tr("Unticks the rejected frames in the list of %1, as one action that its "
                     "Undo Review takes back.")
                      .arg(list->name())
                : tr("Removes the rejected frames from the list of %1, as one action that its "
                     "Undo Review takes back.")
                      .arg(list->name()));
        send_pages_->setCurrentIndex(0);
    } else {
        send_pages_->setCurrentIndex(1);
    }
    current_ = -1;
    shown_ = -1;
    waiting_for_ = -1;
    reference_ = frames_.empty() ? -1 : 0;
    model_->set_reference(reference_);
    comparing_ = false;
    view_->clear();
    std::vector<int> all(frames_.size());
    std::iota(all.begin(), all.end(), 0);
    read_facts(all, true);
    apply_rules();
    if (!frames_.empty()) {
        direction_ = 1;
        show_frame(0);
    }
    update_count();
    update_buttons();
    update_caption();
    if (frames_.empty()) {
        show_message(empty_text());
    } else {
        show_message(from_list_ ? tr("%n frame(s) of %1.", nullptr, count()).arg(list->name())
                                : tr("%n frame(s).", nullptr, count()));
    }
}

QString FrameReviewWindow::empty_text() const {
    return tr("Add frames to review with Add Files..., Add Folder... or by dropping files or "
              "folders here, or with Review... of the File Browser or of a window of frames.");
}

void FrameReviewWindow::update_source() {
    if (!from_list_) {
        source_line_->setText(tr("The review's own list. Its marks act on the files with Move "
                                 "Rejected Files... and go to a window of frames with Add Kept; "
                                 "Review... of a window of frames shows that window's list."));
    } else if (list_source_ != nullptr && list_source_->by_hand()) {
        source_line_->setText(tr("The lights of a stack that %1 reviews before integrating, with "
                                 "the stack's rules: Leave Out in %1 leaves the frames rejected "
                                 "by hand out of the stack. Frames added here make the review's "
                                 "own list, which no longer acts on %1.")
                                  .arg(list_name_));
    } else if (list_source_ != nullptr) {
        source_line_->setText(tr("The list of %1: Leave Out in %1 gives it the rejected frames. "
                                 "Frames added here make the review's own list, which no longer "
                                 "acts on %1.")
                                  .arg(list_name_));
    } else {
        source_line_->setText(tr("The list of %1, whose window is closed: nothing goes back to "
                                 "it. Frames added here make the review's own list.")
                                  .arg(list_name_));
    }
}

// --- The frames in the review -------------------------------------------------------------------

void FrameReviewWindow::request(const FrameReviewRequest& request) {
    if (request.list == nullptr) {
        add_frames(request.files);
        return;
    }
    if (request.files.isEmpty()) {
        return;
    }
    if (request.unasked && count() > 0 && list_source_ != request.list) {
        ask(Question::replace,
            tr("A run of %1 waits for the review of a stack. Show its %n light(s) in place of the "
               "%2 frame(s) here? Their marks come back when the same files are shown again.",
               nullptr, static_cast<int>(request.files.size()))
                .arg(request.list->name())
                .arg(count()));
        keep_button_->setText(tr("Keep List"));
        to_replace_ = request;
        return;
    }
    if (!from_list_ && kept_count() < count()) {
        const int rejected = count() - kept_count();
        ask(Question::replace,
            tr("Show the %n frame(s) of %1 in place of the review's own list? Its %2 frame(s), "
               "%3 of them rejected, go from the review; their marks come back when the same "
               "files are added again. Keep Own List leaves the review as it is.",
               nullptr, static_cast<int>(request.files.size()))
                .arg(request.list->name())
                .arg(count())
                .arg(rejected));
        keep_button_->setText(tr("Keep Own List"));
        // ask() closed what was asked before; the request stays for the answer.
        to_replace_ = request;
        return;
    }
    const int replaced = from_list_ ? 0 : count();
    show_frames(request.files, request.list, &request);
    if (replaced > 0) {
        show_message(tr("%n frame(s) of %1, in place of the review's own list, which had no "
                        "rejected frame.",
                        nullptr, count())
                         .arg(list_name_));
    }
}

void FrameReviewWindow::confirm_replace() {
    if (question_kind_ != Question::replace || !to_replace_) {
        return;
    }
    const FrameReviewRequest request = *to_replace_;
    close_question();
    if (request.list == nullptr) {
        show_message(tr("The window of frames was closed meanwhile: the review stays as it is."),
                     true);
        return;
    }
    if (request.still_current && !request.still_current()) {
        show_message(tr("The stack has changed. Open the review again."), true);
        return;
    }
    show_frames(request.files, request.list, &request);
}

void FrameReviewWindow::take_request_rules(const FrameReviewRequest& request) {
    stack_filters_ = request.filters;
    if (!request.rules) {
        return;
    }
    own_rules_ = rules_;
    // A paused stack already carries its evaluated weights in the run record.
    model_->use_recorded_weights(true);
    formula_bar_->hide();
    own_per_filter_ = per_filter_;
    std::vector<review::Rule> rules =
        ::starbench::review::rules_of_text(request.rules->toStdString());
    if (rules.size() > review::most_rules) {
        rules.resize(review::most_rules);
    }
    rules_ = std::move(rules);
    chosen_rule_ = -1;
    per_filter_ = request.per_filter;
    rules_panel_->set_per_filter(per_filter_);
}

void FrameReviewWindow::leave_stack() {
    stack_current_ = {};
    stack_filters_.clear();
    if (!own_rules_) {
        return;
    }
    rules_ = std::move(*own_rules_);
    own_rules_.reset();
    model_->use_recorded_weights(false);
    formula_bar_->show();
    chosen_rule_ = -1;
    per_filter_ = own_per_filter_;
    rules_panel_->set_per_filter(per_filter_);
    for (auto& frame : frames_) {
        frame.numbers = review::kept_numbers(frame.path);
    }
}

void FrameReviewWindow::keep_own_list() {
    if (question_kind_ != Question::replace) {
        return;
    }
    const bool unasked = to_replace_ && to_replace_->unasked;
    close_question();
    if (unasked) {
        show_message(tr("The review keeps its list. Review... on the Run page of Preprocessing "
                        "shows the lights of the stack."));
        return;
    }
    show_message(tr("The review keeps its own list. Clear it, or use Review... again and "
                    "choose Replace, to see the list of the window."));
}

void FrameReviewWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Add Frames"), remembered_frame_folder(store_, objectName()),
        image_files_filter());
    if (!files.isEmpty()) {
        remember_frame_folder(store_, objectName(), files);
        add_frames(files);
    }
}

void FrameReviewWindow::choose_folder() {
    const QStringList folders = file_dialogs::choose_folders(
        this, tr("Add Folder"), remembered_frame_folder(store_, objectName()));
    if (!folders.isEmpty()) {
        remember_frame_folder(store_, objectName(), folders);
        add_frames(folders);
    }
}

void FrameReviewWindow::add_frames(const QStringList& paths) {
    if (paths.isEmpty()) {
        return;
    }
    const bool folders = std::any_of(paths.begin(), paths.end(),
                                     [](const QString& path) { return QFileInfo(path).isDir(); });
    if (!folders) {
        offer_frames(preprocessing::image_files(paths));
        return;
    }
    // A folder with its subfolders may take a while on a slow drive: never on the window's thread.
    ++listing_;
    update_buttons();
    show_message(tr("Looking for image files..."));
    run_in_background<QStringList>(
        list_pool(), this,
        [paths](const std::function<void(double)>&) { return preprocessing::image_files(paths); },
        [this](Outcome<QStringList> outcome) {
            --listing_;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                show_message(failure->message, true);
            } else {
                offer_frames(std::get<QStringList>(outcome));
            }
            update_buttons();
        });
}

void FrameReviewWindow::offer_frames(const QStringList& files) {
    QSet<QString> known;
    for (const review::ReviewFrame& frame : frames_) {
        known.insert(QDir::cleanPath(frame.path));
        known.insert(QDir::cleanPath(frame.original));
    }
    QStringList fresh;
    int already = 0;
    for (const QString& file : files) {
        const QString path = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
        if (known.contains(path)) {
            ++already;
            continue;
        }
        if (!QFileInfo(path).isFile()) {
            continue;
        }
        known.insert(path);
        fresh << path;
    }
    if (fresh.isEmpty()) {
        show_message(already > 0 ? tr("The %n file(s) are in the review already.", nullptr, already)
                                 : tr("No image file was found to add."));
        return;
    }
    if (!from_list_) {
        append_frames(fresh, already);
        return;
    }
    ask(Question::add,
        tr("Add %n frame(s) to the review? It then has a list of its own: the frames of %1 and "
           "their marks stay, but Leave Out no longer acts on the list of %1.",
           nullptr, static_cast<int>(fresh.size()))
            .arg(list_name_));
    to_add_ = fresh;
    to_add_known_ = already;
}

void FrameReviewWindow::confirm_add() {
    if (question_kind_ != Question::add) {
        return;
    }
    const QStringList files = to_add_;
    const int known = to_add_known_;
    close_question();
    // The review leaves the window's list: what Leave Out did there stays, with its Undo Review.
    leave_stack();
    from_list_ = false;
    list_source_ = nullptr;
    list_name_.clear();
    send_pages_->setCurrentIndex(1);
    append_frames(files, known);
}

void FrameReviewWindow::cancel_add() {
    if (question_kind_ != Question::add) {
        return;
    }
    close_question();
    show_message(tr("Nothing was added."));
}

void FrameReviewWindow::append_frames(const QStringList& files, int known) {
    // Frames dropped or sent from the File Browser while a question waits close it unanswered.
    close_question();
    const int first = count();
    std::vector<int> added;
    for (const QString& file : files) {
        review::ReviewFrame frame;
        frame.path = file;
        frame.original = file;
        frame.hand = review::hand_mark(file);
        added.push_back(static_cast<int>(frames_.size()));
        frames_.push_back(std::move(frame));
    }
    cache_->add_files(files);
    model_->append(first, static_cast<int>(files.size()));
    read_facts(added, false);
    // The new rows take their places in the order the list is sorted by.
    const QHeaderView* header = list_->header();
    if (header->sortIndicatorSection() != review::number_column ||
        header->sortIndicatorOrder() != Qt::AscendingOrder) {
        model_->sort(header->sortIndicatorSection(), header->sortIndicatorOrder());
    }
    apply_rules();
    if (current_ < 0) {
        reference_ = 0;
        model_->set_reference(reference_);
        direction_ = 1;
        show_frame(model_->frame_at(0));
    } else {
        show_frame(current_);
    }
    update_count();
    update_buttons();
    update_caption();
    QString text = tr("Added %n frame(s);", nullptr, static_cast<int>(files.size())) +
                   QLatin1Char(' ') + tr("%n in the review.", nullptr, count());
    if (known > 0) {
        text += QLatin1Char(' ') + tr("%n file(s) were in it already.", nullptr, known);
    }
    show_message(text);
}

int FrameReviewWindow::remove_selected() {
    std::vector<int> chosen;
    for (const QModelIndex& index : list_->selectionModel()->selectedRows()) {
        const int frame = model_->frame_at(index.row());
        if (frame >= 0) {
            chosen.push_back(frame);
        }
    }
    if (chosen.empty()) {
        show_message(tr("Select the frames to take out of the review."));
        return 0;
    }
    return remove_frames(std::move(chosen));
}

int FrameReviewWindow::remove_frames(std::vector<int> indices) {
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    std::erase_if(indices, [this](int index) { return index < 0 || index >= count(); });
    if (indices.empty()) {
        return 0;
    }
    pause();
    close_question();
    const bool was_measuring = measuring();
    if (measure_stop_) {
        measure_stop_->store(true);
        measure_stop_.reset();
    }
    std::vector<bool> leaving(frames_.size(), false);
    int rejected = 0;
    for (const int index : indices) {
        leaving[static_cast<std::size_t>(index)] = true;
        rejected += frames_[static_cast<std::size_t>(index)].rejected ? 1 : 0;
    }
    // The places of the frames that stay.
    std::vector<int> place(frames_.size(), -1);
    int next = 0;
    for (std::size_t index = 0; index < frames_.size(); ++index) {
        if (!leaving[index]) {
            place[index] = next++;
        }
    }
    // The frame shown afterwards: the one shown, or the next that stays in the list, or the one
    // before.
    int shown_after = -1;
    if (current_ >= 0) {
        const std::vector<int>& rows = model_->order();
        const int row = row_of_current();
        for (int k = row; k < static_cast<int>(rows.size()) && shown_after < 0; ++k) {
            shown_after = place[static_cast<std::size_t>(rows[static_cast<std::size_t>(k)])];
        }
        for (int k = row - 1; k >= 0 && shown_after < 0; --k) {
            shown_after = place[static_cast<std::size_t>(rows[static_cast<std::size_t>(k)])];
        }
    }
    std::vector<int> order;
    for (const int frame : model_->order()) {
        if (place[static_cast<std::size_t>(frame)] >= 0) {
            order.push_back(place[static_cast<std::size_t>(frame)]);
        }
    }
    const int reference = reference_ >= 0 ? place[static_cast<std::size_t>(reference_)] : -1;
    for (auto index = indices.rbegin(); index != indices.rend(); ++index) {
        frames_.erase(frames_.begin() + *index);
    }
    cache_->remove(indices);
    model_->set_order(std::move(order));
    reference_ = reference >= 0 ? reference : (frames_.empty() ? -1 : 0);
    model_->set_reference(reference_);
    current_ = -1;
    shown_ = -1;
    waiting_for_ = -1;
    comparing_ = false;
    // Headers read for the places before are dropped: those not read yet are read again.
    std::vector<int> unread;
    for (int index = 0; index < count(); ++index) {
        const review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
        if (!frame.facts && frame.facts_problem.isEmpty()) {
            unread.push_back(index);
        }
    }
    read_facts(unread, true);
    in_flight_.clear();
    apply_rules();
    if (shown_after >= 0) {
        show_frame(shown_after);
    } else {
        view_->clear();
    }
    if (was_measuring) {
        measure();
    }
    update_count();
    update_buttons();
    update_caption();
    const int n = static_cast<int>(indices.size());
    show_message(rejected > 0
                     ? tr("Took %n frame(s) out of the review; no file was touched. The marks of "
                          "the %1 rejected among them come back when the same files are added "
                          "again.",
                          nullptr, n)
                           .arg(rejected)
                     : tr("Took %n frame(s) out of the review; no file was touched.", nullptr, n));
    return n;
}

void FrameReviewWindow::clear_frames() {
    if (count() == 0) {
        return;
    }
    const int n = count();
    const int rejected = n - kept_count();
    set_frames({});
    show_message(
        rejected > 0
            ? tr("Took the %n frame(s) out of the review; no file was touched. The marks "
                 "of the %1 rejected come back when the same files are added again.",
                 nullptr, n)
                  .arg(rejected)
            : tr("Took the %n frame(s) out of the review; no file was touched.", nullptr, n));
}

// --- Questions ----------------------------------------------------------------------------------

void FrameReviewWindow::ask(Question question, const QString& text) {
    close_question();
    question_kind_ = question;
    question_->setCurrentIndex(static_cast<int>(question));
    show_message(text);
    switch (question) {
    case Question::move:
        confirm_button_->setFocus();
        break;
    case Question::add:
        add_confirm_button_->setFocus();
        break;
    case Question::replace:
        keep_button_->setFocus();
        break;
    case Question::none:
        break;
    }
    update_buttons();
}

void FrameReviewWindow::close_question() {
    question_kind_ = Question::none;
    question_->setCurrentIndex(0);
    to_move_.clear();
    to_move_into_.clear();
    to_add_.clear();
    to_add_known_ = 0;
    to_replace_.reset();
    update_buttons();
}

const review::ReviewFrame& FrameReviewWindow::frame(int index) const {
    return frames_.at(static_cast<std::size_t>(index));
}

std::vector<int> FrameReviewWindow::order() const { return model_->order(); }

int FrameReviewWindow::row_of_current() const { return model_->row_of(current_); }

void FrameReviewWindow::read_facts(const std::vector<int>& indices, bool fresh) {
    if (fresh || !facts_stop_) {
        if (facts_stop_) {
            facts_stop_->store(true);
        }
        facts_stop_ = std::make_shared<std::atomic<bool>>(false);
    }
    for (const int index : indices) {
        const QString path = frames_[static_cast<std::size_t>(index)].path;
        run_in_background<review::FrameFacts>(
            facts_pool(), this,
            [path, stop = facts_stop_](const std::function<void(double)>&) {
                if (stop->load()) {
                    throw ProcessCancelled();
                }
                return review::read_facts(path);
            },
            [this, index, path, stop = facts_stop_](Outcome<review::FrameFacts> outcome) {
                if (stop != facts_stop_ || index >= count() ||
                    frames_[static_cast<std::size_t>(index)].path != path) {
                    return;
                }
                review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
                if (auto* facts = std::get_if<review::FrameFacts>(&outcome)) {
                    if (!frame.numbers) {
                        frame.numbers = review::kept_numbers(path, facts->size, facts->modified);
                    }
                    frame.facts = std::move(*facts);
                } else {
                    const Failure& failure = std::get<Failure>(outcome);
                    if (failure.kind == Failure::Kind::cancelled) {
                        return;
                    }
                    frame.facts_problem = failure.message;
                }
                model_->frame_changed(index);
                if (index == current_) {
                    update_caption();
                }
                // Filters and the numbers of the header take part in the rules.
                gather();
            });
    }
}

// --- Going through the frames -------------------------------------------------------------------

void FrameReviewWindow::request_reads(int direction) {
    if (current_ < 0) {
        return;
    }
    std::vector<int> kept;
    if (reference_ >= 0 && reference_ != current_) {
        kept.push_back(reference_);
    }
    cache_->show(current_, model_->order(), direction, kept);
}

void FrameReviewWindow::show_frame(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    current_ = index;
    const int row = model_->row_of(index);
    const QModelIndex at = model_->index(row, review::name_column);
    if (list_->currentIndex().row() != row) {
        const QSignalBlocker blocker(list_->selectionModel());
        list_->selectionModel()->setCurrentIndex(at, QItemSelectionModel::ClearAndSelect |
                                                         QItemSelectionModel::Rows);
        list_->viewport()->update();
    }
    list_->scrollTo(at);
    request_reads(direction_);
    cache_->check(index);
    refresh_picture();
    update_plot_current();
    update_buttons();
}

void FrameReviewWindow::step(int rows) {
    if (count() == 0) {
        return;
    }
    const int row = row_of_current();
    const int target = std::clamp(row + rows, 0, count() - 1);
    direction_ = rows < 0 ? -1 : 1;
    show_frame(model_->frame_at(target));
}

void FrameReviewWindow::next() { step(1); }

void FrameReviewWindow::previous() { step(-1); }

void FrameReviewWindow::first() {
    if (count() > 0) {
        direction_ = 1;
        show_frame(model_->frame_at(0));
    }
}

void FrameReviewWindow::last() {
    if (count() > 0) {
        direction_ = -1;
        show_frame(model_->frame_at(count() - 1));
    }
}

void FrameReviewWindow::play() {
    if (count() < 2 || playing_) {
        return;
    }
    playing_ = true;
    direction_ = 1;
    play_button_->setText(tr("Pause"));
    play_timer_->start(static_cast<int>(std::lround(1000.0 / rate_box_->value())));
    request_reads(direction_);
}

void FrameReviewWindow::pause() {
    play_timer_->stop();
    const bool was = playing_ || waiting_for_ >= 0;
    playing_ = false;
    waiting_for_ = -1;
    play_button_->setText(tr("Play"));
    if (was) {
        update_caption();
    }
}

void FrameReviewWindow::set_rate(double frames_per_second) {
    rate_box_->setValue(frames_per_second);
}

double FrameReviewWindow::rate() const { return rate_box_->value(); }

bool FrameReviewWindow::frame_ready(int index) const {
    return cache_->state(index) == review::FrameCache::State::ready;
}

int FrameReviewWindow::next_showable(int from_row, int direction) const {
    const int size = count();
    for (int k = 1; k < size; ++k) {
        const int row = ((from_row + direction * k) % size + size) % size;
        const int frame = model_->frame_at(row);
        if (cache_->state(frame) != review::FrameCache::State::failed) {
            return frame;
        }
    }
    return -1;
}

void FrameReviewWindow::play_tick() {
    if (!playing_) {
        return;
    }
    const int next_frame = next_showable(row_of_current(), 1);
    if (next_frame < 0) {
        pause();
        show_message(tr("No other frame can be read: playing stopped."), true);
        return;
    }
    direction_ = 1;
    if (!frame_ready(next_frame)) {
        waiting_for_ = next_frame;
        request_reads(direction_);
        update_caption();
        return;
    }
    waiting_for_ = -1;
    show_frame(next_frame);
}

// --- What is shown ------------------------------------------------------------------------------

std::vector<DisplayTransfer> FrameReviewWindow::transfers_for(int index, QString& note) const {
    const review::Reduced* reduced = cache_->reduced(index);
    if (reduced == nullptr) {
        return {};
    }
    if (stretch_ == Stretch::each || reference_ < 0) {
        note = tr("stretched by itself");
        return review::review_transfers(reduced->statistics, linked_);
    }
    const review::Reduced* reference = cache_->reduced(reference_);
    if (reference == nullptr) {
        note = tr("stretched by itself until the reference is read");
        return review::review_transfers(reduced->statistics, linked_);
    }
    if (reference->statistics.size() != reduced->statistics.size()) {
        note = tr("stretched by itself: its channels differ from the reference's");
        return review::review_transfers(reduced->statistics, linked_);
    }
    note = index == reference_ ? tr("the reference's stretch") : tr("stretch of the reference");
    return review::review_transfers(reference->statistics, linked_);
}

void FrameReviewWindow::refresh_picture() {
    if (current_ < 0) {
        view_->clear();
        update_caption();
        return;
    }
    const int target =
        comparing_ && reference_ >= 0 && frame_ready(reference_) ? reference_ : current_;
    const auto state = cache_->state(target);
    if (state == review::FrameCache::State::ready) {
        const review::Reduced& reduced = *cache_->reduced(target);
        QString note;
        ReviewPicture picture;
        picture.reduced = reduced.image;
        picture.step = reduced.step;
        picture.full = cache_->full(target);
        picture.width = reduced.width;
        picture.height = reduced.height;
        picture.transfers = transfers_for(target, note);
        view_->set_picture(std::move(picture));
        shown_ = target;
    } else if (state == review::FrameCache::State::failed) {
        view_->clear();
        shown_ = -1;
    }
    cache_->set_full_wanted(view_->needs_full());
    update_caption();
}

void FrameReviewWindow::update_caption() {
    if (current_ < 0) {
        caption_->setText(QString());
        state_line_->setText(QString());
        return;
    }
    const review::ReviewFrame& frame = frames_[static_cast<std::size_t>(current_)];
    QStringList first;
    first << tr("%1 of %2").arg(row_of_current() + 1).arg(count());
    first << QFileInfo(frame.path).fileName();
    if (frame.facts) {
        const auto& header = frame.facts->header;
        if (!header.local_time.isEmpty()) {
            first << header.local_time;
        }
        if (header.frame.exposure) {
            first << preprocessing::exposure_text(*header.frame.exposure);
        }
        if (!header.frame.filter.isEmpty()) {
            first << header.frame.filter;
        }
    }
    if (frame.rejected) {
        first << tr("rejected");
    }
    if (current_ == reference_) {
        first << tr("reference");
    }
    caption_->setText(first.join(QStringLiteral(" · ")));

    QStringList second;
    const bool comparing = comparing_ && reference_ >= 0 && frame_ready(reference_);
    const int shown = comparing ? reference_ : current_;
    const auto state = cache_->state(shown);
    if (comparing) {
        second << tr("Reference shown while C is held: %1")
                      .arg(
                          QFileInfo(frames_[static_cast<std::size_t>(reference_)].path).fileName());
    }
    if (state == review::FrameCache::State::failed) {
        second << tr("Cannot be read: %1").arg(cache_->problem(shown));
    } else if (state != review::FrameCache::State::ready) {
        second
            << (shown_ >= 0
                    ? tr("Not read yet; the picture is still %1")
                          .arg(QFileInfo(frames_[static_cast<std::size_t>(shown_)].path).fileName())
                    : tr("Not read yet"));
    } else {
        const review::Reduced& reduced = *cache_->reduced(shown);
        if (view_->shows_full()) {
            second << tr("Full resolution");
        } else if (reduced.step > 1) {
            second << (view_->needs_full()
                           ? tr("Reduced, enlarged; full resolution follows")
                           : tr("Reduced: means of %1 × %1 pixels").arg(reduced.step));
        } else {
            second << tr("Full resolution");
        }
        if (reduced.mosaic) {
            second << (reduced.look == review::MosaicLook::colour ? tr("mosaic in quick colour")
                                                                  : tr("mosaic in grey"));
        }
        QString note;
        (void)transfers_for(shown, note);
        second << note;
    }
    if (waiting_for_ >= 0) {
        second
            << tr("playing waits for %1")
                   .arg(QFileInfo(frames_[static_cast<std::size_t>(waiting_for_)].path).fileName());
    }
    state_line_->setText(second.join(QStringLiteral(" · ")));
}

void FrameReviewWindow::update_count() {
    count_label_->setText(tr("%1 of %2 kept").arg(kept_count()).arg(count()));
}

void FrameReviewWindow::update_plot() {
    PlotData plotted;
    const std::vector<int>& order = model_->order();
    // The points: every row in the order of the list, or the frames with a time in their order.
    std::vector<int> rows;
    if (by_time_) {
        for (int row = 0; row < static_cast<int>(order.size()); ++row) {
            const review::ReviewFrame& frame =
                frames_[static_cast<std::size_t>(order[static_cast<std::size_t>(row)])];
            if (frame.facts && frame.facts->moment) {
                rows.push_back(row);
            } else {
                ++plotted.without_time;
            }
        }
        std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) {
            return *frames_[static_cast<std::size_t>(order[static_cast<std::size_t>(a)])]
                        .facts->moment <
                   *frames_[static_cast<std::size_t>(order[static_cast<std::size_t>(b)])]
                        .facts->moment;
        });
    } else {
        rows.resize(order.size());
        std::iota(rows.begin(), rows.end(), 0);
    }
    const auto frame_of_point = [&](std::size_t point) {
        return order[static_cast<std::size_t>(rows[point])];
    };
    const auto night_text = [this](int frame) {
        const review::ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
        if (each.facts && each.facts->header.frame.night) {
            return each.facts->header.frame.night->toString(Qt::ISODate);
        }
        return each.facts && each.facts->moment
                   ? QDateTime::fromMSecsSinceEpoch(*each.facts->moment)
                         .toLocalTime()
                         .date()
                         .toString(Qt::ISODate)
                   : QString();
    };
    const std::size_t n = rows.size();
    plotted.rows = rows;
    plotted.places.resize(n);
    if (by_time_ && n > 0) {
        // Hours since the first frame, pauses beyond pause_hours drawn as narrow gaps.
        std::vector<double> steps(n, 0.0);
        double running = 0.0;
        for (std::size_t point = 1; point < n; ++point) {
            steps[point] =
                static_cast<double>(
                    *frames_[static_cast<std::size_t>(frame_of_point(point))].facts->moment -
                    *frames_[static_cast<std::size_t>(frame_of_point(point - 1))].facts->moment) /
                3.6e6;
            if (steps[point] <= pause_hours) {
                running += steps[point];
            }
        }
        const double gap = running > 0.0 ? running / 40.0 : 1.0;
        plotted.places[0] = 0.0;
        for (std::size_t point = 1; point < n; ++point) {
            if (steps[point] > pause_hours) {
                plotted.gaps.push_back(plotted.places[point - 1] + gap / 2.0);
                plotted.gap_dates << night_text(frame_of_point(point));
                plotted.places[point] = plotted.places[point - 1] + gap;
            } else {
                plotted.places[point] = plotted.places[point - 1] + steps[point];
            }
        }
        const double pad =
            std::max(gap / 4.0, (plotted.places.back() - plotted.places.front()) / 100.0);
        plotted.low = plotted.places.front() - pad;
        plotted.high = plotted.places.back() + pad;
        plotted.by_time = true;
        plotted.first_date = night_text(frame_of_point(0));
    } else {
        for (std::size_t point = 0; point < n; ++point) {
            plotted.places[point] = static_cast<double>(rows[point]);
        }
        plotted.low = -0.5;
        plotted.high = static_cast<double>(std::max<std::size_t>(n, 1)) - 0.5;
    }
    plotted.groups.resize(n);
    plotted.marks.resize(n);
    for (std::size_t point = 0; point < n; ++point) {
        const int frame = frame_of_point(point);
        const review::ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
        plotted.groups[point] = frame < static_cast<int>(grouping_.group_of.size())
                                    ? grouping_.group_of[static_cast<std::size_t>(frame)]
                                    : 0;
        if (each.hand == review::HandMark::rejected) {
            plotted.marks[point] = PlotMark::hand;
        } else if (each.rules != 0) {
            plotted.marks[point] =
                each.hand == review::HandMark::kept ? PlotMark::kept_by_hand : PlotMark::rule;
        } else {
            plotted.marks[point] = PlotMark::kept;
        }
        plotted.names << QFileInfo(each.path).fileName();
        plotted.reasons << (each.rejected || each.rules != 0 ? reason_of(frame, false) : QString());
    }
    if (grouping_.count() > 1) {
        plotted.group_names = grouping_.names;
    }
    const review::MeasureTable table = measure_table();
    for (const review::Measure measure : plotted_) {
        PlotStrip strip;
        strip.measure = measure;
        strip.title = review::measure_title(measure);
        const std::vector<double>& values = table[static_cast<std::size_t>(measure)];
        strip.values.resize(n);
        for (std::size_t point = 0; point < n; ++point) {
            strip.values[point] = values[static_cast<std::size_t>(frame_of_point(point))];
        }
        strip.statistics = review::group_statistics(values, grouping_);
        for (std::size_t k = 0; k < rules_.size() && k < outcome_.limits.size(); ++k) {
            const review::Rule& rule = rules_[k];
            if (rule.measure != measure || !rule.on) {
                continue;
            }
            if (rule.kind == review::LimitKind::sigmas && strip.band == 2.0) {
                strip.band = std::max(0.1, std::abs(rule.amount));
            }
            strip.limits.push_back(
                {static_cast<int>(k), outcome_.limits[k], static_cast<int>(k) == chosen_rule_});
        }
        plotted.strips.push_back(std::move(strip));
    }
    point_of_row_.assign(order.size(), -1);
    for (std::size_t point = 0; point < n; ++point) {
        point_of_row_[static_cast<std::size_t>(rows[point])] = static_cast<int>(point);
    }
    const int row = row_of_current();
    plotted.current = row >= 0 && row < static_cast<int>(point_of_row_.size())
                          ? point_of_row_[static_cast<std::size_t>(row)]
                          : -1;
    plot_->set_data(std::move(plotted));
}

void FrameReviewWindow::update_plot_current() {
    const int row = row_of_current();
    plot_->set_current(row >= 0 && row < static_cast<int>(point_of_row_.size())
                           ? point_of_row_[static_cast<std::size_t>(row)]
                           : -1);
}

void FrameReviewWindow::update_buttons() {
    const bool any = count() > 0;
    for (QPushButton* button : {first_button_, previous_button_, next_button_, last_button_,
                                fit_button_, actual_button_, reference_button_}) {
        button->setEnabled(any);
    }
    play_button_->setEnabled(count() > 1);
    measure_button_->setEnabled(any);
    measure_anew_button_->setEnabled(any);
    const bool rejected_any = kept_count() < count();
    // The file actions wait while files move: a frame's path is the one before the move until
    // the results are applied (and in a window opened anew, the old path until the move ends).
    const bool moves = moving();
    leave_out_button_->setEnabled(rejected_any && list_source_ != nullptr && !moves);
    if (from_list_ && list_source_ == nullptr) {
        leave_out_button_->setToolTip(tr("The window the review was opened from is closed."));
    }
    add_kept_button_->setEnabled(kept_count() > 0 && target_box_->count() > 0 && !moves);
    move_button_->setEnabled(rejected_any && !moves);
    move_back_button_->setEnabled(!moved_.empty() && !moves);
    subfolder_field_->setEnabled(!moves);
    // Frames come and go while nothing is moved, and not while a question waits for its answer.
    const bool free = !moves && question_kind_ == Question::none;
    add_files_button_->setEnabled(free);
    add_folder_button_->setEnabled(free);
    remove_button_->setEnabled(free && list_->selectionModel()->hasSelection());
    clear_button_->setEnabled(free && any);
    update_source();
}

void FrameReviewWindow::update_targets() {
    const QString chosen = target_box_->currentData().toString();
    const QSignalBlocker blocker(target_box_);
    target_box_->clear();
    for (const FileTarget& target : FileTargets::instance().targets()) {
        target_box_->addItem(target.name, target.identifier);
    }
    const int index = target_box_->findData(chosen);
    if (index >= 0) {
        target_box_->setCurrentIndex(index);
    }
    target_box_->setToolTip(target_box_->count() == 0
                                ? tr("Open a window of frames (Calibration, Integration ...) to "
                                     "add the kept frames to it.")
                                : QString());
    update_buttons();
}

void FrameReviewWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_->setPalette(palette);
    message_->setText(text);
}

// --- Choices ------------------------------------------------------------------------------------

void FrameReviewWindow::set_stretch(Stretch stretch) {
    stretch_ = stretch;
    {
        const QSignalBlocker blocker(stretch_box_);
        stretch_box_->setCurrentIndex(stretch == Stretch::each ? 1 : 0);
    }
    store_choice(stretch_key,
                 stretch == Stretch::each ? QStringLiteral("each") : QStringLiteral("common"));
    refresh_picture();
}

void FrameReviewWindow::set_linked(bool linked) {
    linked_ = linked;
    {
        const QSignalBlocker blocker(link_box_);
        link_box_->setChecked(linked);
    }
    store_choice(linked_key, linked);
    refresh_picture();
}

void FrameReviewWindow::set_mosaic_look(review::MosaicLook look) {
    {
        const QSignalBlocker blocker(mosaic_box_);
        mosaic_box_->setCurrentIndex(look == review::MosaicLook::colour ? 1 : 0);
    }
    store_choice(mosaics_key, look == review::MosaicLook::colour ? QStringLiteral("colour")
                                                                 : QStringLiteral("grey"));
    if (look == cache_->look()) {
        return;
    }
    shown_ = -1;
    cache_->set_look(look);
    request_reads(direction_);
    refresh_picture();
}

void FrameReviewWindow::set_reference(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    const int before = reference_;
    reference_ = index;
    model_->set_reference(index);
    if (before >= 0) {
        model_->frame_changed(before);
    }
    model_->frame_changed(index);
    request_reads(direction_);
    refresh_picture();
    show_message(tr("%1 is the reference.")
                     .arg(QFileInfo(frames_[static_cast<std::size_t>(index)].path).fileName()));
}

void FrameReviewWindow::set_comparing(bool comparing) {
    if (comparing == comparing_) {
        return;
    }
    comparing_ = comparing;
    refresh_picture();
}

void FrameReviewWindow::sort(int column, Qt::SortOrder order) {
    if (column < 0 || column >= review::column_count) {
        return;
    }
    model_->sort(column, order);
    {
        const QSignalBlocker blocker(list_->header());
        list_->header()->setSortIndicator(column, order);
    }
    update_plot();
    if (current_ >= 0) {
        show_frame(current_);
    }
}

void FrameReviewWindow::set_plotted(int column) {
    if (const auto measure = review::measure_of(column)) {
        // The first strip's measure; the others stay.
        std::vector<review::Measure> measures(std::max<std::size_t>(1, plotted_.size()), *measure);
        std::copy(plotted_.begin() + (plotted_.empty() ? 0 : 1), plotted_.end(),
                  measures.begin() + 1);
        set_plotted_measures(std::move(measures));
    }
}

void FrameReviewWindow::set_plotted_measures(std::vector<review::Measure> measures) {
    if (measures.empty()) {
        measures.push_back(review::Measure::fwhm);
    }
    if (measures.size() > plot_boxes_.size()) {
        measures.resize(plot_boxes_.size());
    }
    plotted_ = std::move(measures);
    QStringList keys;
    for (std::size_t strip = 0; strip < plot_boxes_.size(); ++strip) {
        QComboBox* box = plot_boxes_[strip];
        const QSignalBlocker blocker(box);
        const int value = strip < plotted_.size() ? static_cast<int>(plotted_[strip]) : -1;
        box->setCurrentIndex(std::max(0, box->findData(value)));
        if (strip < plotted_.size()) {
            keys << review::measure_key(plotted_[strip]);
        }
    }
    store_choice(plots_key, keys);
    update_plot();
}

void FrameReviewWindow::set_plot_by_time(bool by_time) {
    by_time_ = by_time;
    {
        const QSignalBlocker blocker(axis_box_);
        axis_box_->setCurrentIndex(by_time ? 1 : 0);
    }
    store_choice(axis_key, by_time ? QStringLiteral("time") : QStringLiteral("order"));
    update_plot();
}

// --- Rules --------------------------------------------------------------------------------------

review::MeasureTable FrameReviewWindow::measure_table() const {
    review::MeasureTable table;
    for (const review::Measure measure : review::all_measures()) {
        std::vector<double>& values = table[static_cast<std::size_t>(measure)];
        values.resize(frames_.size());
        for (int frame = 0; frame < count(); ++frame) {
            const auto i = static_cast<std::size_t>(frame);
            values[i] = model_->value(frame, measure);
            // The engine derives these two measures solely from the registered header.
            if (!stack_filters_.isEmpty() && frames_[i].facts &&
                (measure == review::Measure::psf_weight || measure == review::Measure::psf_snr)) {
                const auto [weight, snr] = review::psf_figures(*frames_[i].facts, nullptr);
                values[i] = measure == review::Measure::psf_weight ? weight : snr;
            }
        }
    }
    return table;
}

void FrameReviewWindow::apply_rules() {
    QStringList filters;
    for (const review::ReviewFrame& frame : frames_) {
        filters << (frame.facts ? frame.facts->header.frame.filter : QString());
    }
    grouping_ = review::group_frames(
        stack_filters_.size() == filters.size() ? stack_filters_ : filters, per_filter_);
    // The weights relative to the best of every frame measured now, as the list shows them.
    model_->find_best_weight();
    outcome_ = review::apply_rules(rules_, measure_table(), grouping_);
    for (std::size_t frame = 0; frame < frames_.size(); ++frame) {
        review::ReviewFrame& each = frames_[frame];
        each.rules = outcome_.rejecting[frame];
        each.rejected = review::combined_rejection(each.hand, each.rules);
    }
    model_->refresh_all();
    update_count();
    update_plot();
    update_rules_panel();
    update_caption();
    update_buttons();
}

void FrameReviewWindow::update_rules_panel() {
    rules_panel_->set_rules(rules_, outcome_, count(), unmeasured_count());
}

void FrameReviewWindow::store_rules() const {
    // While the review shows a stack, its edits belong to that stack alone.
    if (own_rules_) {
        return;
    }
    QStringList keys;
    for (const review::Rule& rule : rules_) {
        keys << review::rule_key(rule);
    }
    store_choice(rules_key, keys);
}

void FrameReviewWindow::set_rules(std::vector<review::Rule> rules) {
    if (rules.size() > review::most_rules) {
        rules.resize(review::most_rules);
    }
    rules_ = std::move(rules);
    if (chosen_rule_ >= static_cast<int>(rules_.size())) {
        chosen_rule_ = static_cast<int>(rules_.size()) - 1;
    }
    store_rules();
    apply_rules();
}

int FrameReviewWindow::add_rule(const review::Rule& rule) {
    if (rules_.size() >= review::most_rules) {
        show_message(tr("A review holds at most %1 rules.").arg(review::most_rules), true);
        return -1;
    }
    std::vector<review::Rule> rules = rules_;
    rules.push_back(rule);
    set_rules(std::move(rules));
    return static_cast<int>(rules_.size()) - 1;
}

void FrameReviewWindow::choose_rule(int rule) {
    chosen_rule_ = rule >= 0 && rule < static_cast<int>(rules_.size()) ? rule : -1;
    if (rules_panel_->chosen() != chosen_rule_) {
        rules_panel_->choose(chosen_rule_);
    }
    update_plot();
}

void FrameReviewWindow::set_per_filter(bool per_filter) {
    per_filter_ = per_filter;
    rules_panel_->set_per_filter(per_filter);
    if (!own_rules_) {
        store_choice(per_filter_key, per_filter);
    }
    apply_rules();
}

void FrameReviewWindow::drag_limit(int rule, int group, double value) {
    if (rule < 0 || rule >= static_cast<int>(rules_.size()) || group < 0 ||
        group >= grouping_.count()) {
        return;
    }
    review::Rule& changed = rules_[static_cast<std::size_t>(rule)];
    const review::MeasureTable table = measure_table();
    const std::vector<double>& values = table[static_cast<std::size_t>(changed.measure)];
    std::vector<double> sorted;
    for (std::size_t frame = 0; frame < values.size(); ++frame) {
        if (grouping_.group_of[frame] == group && std::isfinite(values[frame])) {
            sorted.push_back(values[frame]);
        }
    }
    std::sort(sorted.begin(), sorted.end());
    changed.amount = review::amount_at(changed, value, review::statistics_of(sorted), sorted);
    chosen_rule_ = rule;
    store_rules();
    apply_rules();
    rules_panel_->choose(rule);
}

int FrameReviewWindow::unmeasured_count() const {
    return static_cast<int>(std::count_if(frames_.begin(), frames_.end(), [](const auto& frame) {
        return !frame.numbers && frame.numbers_problem.isEmpty();
    }));
}

QString FrameReviewWindow::reason_of(int frame, bool whole) const {
    const review::ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
    QStringList rules;
    int first = -1;
    for (std::size_t k = 0; k < rules_.size() && k < 32; ++k) {
        if ((each.rules & (1U << k)) == 0) {
            continue;
        }
        const review::Rule& rule = rules_[k];
        const double value = model_->value(frame, rule.measure);
        const int group = frame < static_cast<int>(grouping_.group_of.size())
                              ? grouping_.group_of[static_cast<std::size_t>(frame)]
                              : 0;
        const double limit =
            k < outcome_.limits.size() && group < static_cast<int>(outcome_.limits[k].size())
                ? outcome_.limits[k][static_cast<std::size_t>(group)]
                : std::nan("");
        if (first < 0) {
            first = static_cast<int>(k);
        }
        if (whole) {
            rules << tr("%1: %2, the limit %3")
                         .arg(review::rule_text(rule),
                              review::measure_value_text(rule.measure, value),
                              QString::number(limit, 'g', 4));
        } else if (rules.isEmpty()) {
            rules << QStringLiteral("%1 %2 %3 %4")
                         .arg(review::measure_name(rule.measure),
                              review::measure_value_text(rule.measure, value),
                              rule.side == review::Side::above ? QStringLiteral(">")
                                                               : QStringLiteral("<"),
                              QString::number(limit, 'g', 3));
        }
    }
    const int more = std::popcount(each.rules) - 1;
    if (!whole) {
        if (each.hand == review::HandMark::rejected) {
            return tr("by hand");
        }
        if (rules.isEmpty()) {
            return {};
        }
        if (each.hand == review::HandMark::kept) {
            return tr("kept by hand");
        }
        return more > 0 ? tr("%1 (+%2)").arg(rules.front()).arg(more) : rules.front();
    }
    QStringList lines;
    if (each.hand == review::HandMark::rejected) {
        lines << tr("Rejected by hand.");
    } else if (each.hand == review::HandMark::kept && !rules.isEmpty()) {
        lines << tr("Kept by hand, although rules reject it:");
    } else if (!rules.isEmpty()) {
        lines << tr("Rejected by the rules:");
    }
    if (each.hand == review::HandMark::rejected && !rules.isEmpty()) {
        lines << tr("The rules reject it too:");
    }
    lines << rules;
    return lines.join(QLatin1Char('\n'));
}

// --- Marks --------------------------------------------------------------------------------------

void FrameReviewWindow::toggle_mark() {
    if (current_ >= 0) {
        set_rejected(current_, !frames_[static_cast<std::size_t>(current_)].rejected);
    }
}

void FrameReviewWindow::mark_by_hand(int index, review::HandMark mark) {
    review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
    frame.hand = mark;
    frame.rejected = review::combined_rejection(frame.hand, frame.rules);
    review::set_hand_mark(frame.original, mark);
    if (frame.path != frame.original) {
        review::set_hand_mark(frame.path, mark);
    }
}

void FrameReviewWindow::set_rejected(int index, bool rejected) {
    if (index < 0 || index >= count()) {
        return;
    }
    const review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
    // Kept by hand only against a rule; rejected by hand whatever the rules say.
    const review::HandMark mark =
        rejected ? review::HandMark::rejected
                 : (frame.rules != 0 ? review::HandMark::kept : review::HandMark::none);
    mark_by_hand(index, mark);
    model_->frame_changed(index);
    update_count();
    update_plot();
    update_caption();
    update_buttons();
}

void FrameReviewWindow::drop_hand_marks() {
    int dropped = 0;
    for (int index = 0; index < count(); ++index) {
        if (frames_[static_cast<std::size_t>(index)].hand != review::HandMark::none) {
            mark_by_hand(index, review::HandMark::none);
            ++dropped;
        }
    }
    model_->refresh_all();
    update_count();
    update_plot();
    update_caption();
    update_buttons();
    show_message(
        tr("Dropped the marks by hand of %n frame(s): the rules alone decide.", nullptr, dropped));
}

int FrameReviewWindow::kept_count() const {
    return static_cast<int>(std::count_if(frames_.begin(), frames_.end(),
                                          [](const auto& frame) { return !frame.rejected; }));
}

QStringList FrameReviewWindow::rejected_files() const {
    QStringList files;
    for (const int index : model_->order()) {
        if (frames_[static_cast<std::size_t>(index)].rejected) {
            files << frames_[static_cast<std::size_t>(index)].original;
        }
    }
    return files;
}

QStringList FrameReviewWindow::kept_files() const {
    QStringList files;
    for (const int index : model_->order()) {
        if (!frames_[static_cast<std::size_t>(index)].rejected) {
            files << frames_[static_cast<std::size_t>(index)].path;
        }
    }
    return files;
}

int FrameReviewWindow::reject_beyond(int column, double value, bool above) {
    // Every frame beyond by hand, also one a rule rejects already: it stays rejected when the
    // rule changes or goes.
    int marked = 0;
    for (int index = 0; index < count(); ++index) {
        const double number = model_->number(index, column);
        if (!std::isfinite(number) ||
            frames_[static_cast<std::size_t>(index)].hand == review::HandMark::rejected) {
            continue;
        }
        if (above ? number > value : number < value) {
            mark_by_hand(index, review::HandMark::rejected);
            ++marked;
        }
    }
    model_->refresh_all();
    update_count();
    update_plot();
    update_caption();
    update_buttons();
    show_message(above ? tr("Rejected %n frame(s) above %1 by hand.", nullptr, marked)
                             .arg(QString::number(value, 'g', 4))
                       : tr("Rejected %n frame(s) below %1 by hand.", nullptr, marked)
                             .arg(QString::number(value, 'g', 4)));
    return marked;
}

int FrameReviewWindow::leave_out_in_list() {
    if (moving()) {
        return 0;
    }
    if (list_source_ == nullptr) {
        show_message(tr("The window the review was opened from is closed."), true);
        return 0;
    }
    if (stack_current_ && !stack_current_()) {
        show_message(tr("The stack has changed. Open the review again."), true);
        return 0;
    }
    // The marks of this moment, with what arrived and is not shown yet.
    flush();
    const QStringList rejected = rejected_files();
    if (rejected.isEmpty() && !list_source_->by_hand()) {
        show_message(tr("No frame is rejected."));
        return 0;
    }
    const int changed = list_source_->take_marks(rejected);
    if (list_source_->by_hand()) {
        show_message(changed > 0
                         ? tr("%1 took the marks by hand: %n light(s) of the stack changed; its "
                              "Undo Review takes them back.",
                              nullptr, changed)
                               .arg(list_source_->name())
                         : tr("%1 has the lights rejected by hand left out already.")
                               .arg(list_source_->name()));
        return changed;
    }
    show_message(changed > 0 ? (list_source_->unticks()
                                    ? tr("%1 unticked %n frame(s); its Undo Review ticks them "
                                         "again.",
                                         nullptr, changed)
                                    : tr("%1 removed %n frame(s) from its list; its Undo Review "
                                         "puts them back.",
                                         nullptr, changed))
                                   .arg(list_source_->name())
                             : tr("%1 has none of the rejected frames left to leave out.")
                                   .arg(list_source_->name()));
    return changed;
}

int FrameReviewWindow::add_kept_to(const QString& identifier) {
    if (moving()) {
        return 0;
    }
    const FileTarget* target = FileTargets::instance().target(identifier);
    if (target == nullptr) {
        show_message(tr("Choose an open window of frames under To."), true);
        return 0;
    }
    flush();
    const QStringList kept = kept_files();
    if (kept.isEmpty()) {
        show_message(tr("No frame is kept."));
        return 0;
    }
    target->add(kept);
    show_message(tr("Added %n kept frame(s) to %1.", nullptr, static_cast<int>(kept.size()))
                     .arg(target->name));
    return static_cast<int>(kept.size());
}

// --- Moving -------------------------------------------------------------------------------------

bool FrameReviewWindow::asking() const { return question_kind_ == Question::move; }

QStringList FrameReviewWindow::files_to_move() const {
    QStringList files;
    for (const int index : model_->order()) {
        const review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
        if (frame.rejected && frame.path == frame.original) {
            files << frame.path;
        }
    }
    return files;
}

bool FrameReviewWindow::ask_move() {
    if (moving()) {
        return false;
    }
    flush();
    const QStringList files = files_to_move();
    if (files.isEmpty()) {
        show_message(kept_count() < count() ? tr("The rejected files have been moved already.")
                                            : tr("No frame is rejected."));
        return false;
    }
    const QString name = subfolder_field_->text();
    if (const QString problem = review::subfolder_problem(name); !problem.isEmpty()) {
        show_message(problem, true);
        return false;
    }
    const QStringList folders = review::folders_of(files);
    const int n = static_cast<int>(files.size());
    ask(Question::move,
        folders.size() == 1
            ? tr("Move %n rejected file(s) into the subfolder “%1” of %2? Nothing is deleted or "
                 "written over, and Move Back moves them back while this window is open.",
                 nullptr, n)
                  .arg(name, browser::shown_path(folders.front()))
            : tr("Move %n rejected file(s) into a subfolder “%1” beside each, in %2 folders? "
                 "Nothing is deleted or written over, and Move Back moves them back while this "
                 "window is open.",
                 nullptr, n)
                  .arg(name)
                  .arg(folders.size()));
    to_move_ = files;
    to_move_into_ = name;
    return true;
}

void FrameReviewWindow::cancel_move() {
    if (question_kind_ == Question::move) {
        close_question();
        show_message(tr("Nothing was moved."));
    }
}

void FrameReviewWindow::confirm_move() {
    if (to_move_.isEmpty() || moving()) {
        return;
    }
    // The files rejected now and the subfolder named now; asked again where either changed
    // since the question (marks changed, numbers arrived, the subfolder edited).
    flush();
    const QStringList files = files_to_move();
    if (files != to_move_ || subfolder_field_->text() != to_move_into_) {
        close_question();
        if (ask_move()) {
            show_message(tr("What is rejected or the subfolder changed since the question.") +
                         QLatin1Char(' ') + message_->text());
        }
        return;
    }
    close_question();
    moving_ = true;
    update_buttons();
    show_message(tr("Moving %n file(s)...", nullptr, static_cast<int>(files.size())));
    run_in_background<review::MoveOutcome>(
        move_pool(), this,
        [files, name = subfolder_field_->text(),
         ended = review::MovesRunning::instance().start()](const std::function<void(double)>&) {
            const AtEnd ending(ended);
            return review::move_into_subfolder(files, name);
        },
        [this](Outcome<review::MoveOutcome> outcome) {
            if (auto* done = std::get_if<review::MoveOutcome>(&outcome)) {
                move_done(*done, false);
            } else {
                moving_ = false;
                update_buttons();
                show_message(std::get<Failure>(outcome).message, true);
            }
        });
}

void FrameReviewWindow::move_back() {
    if (moved_.empty() || moving()) {
        return;
    }
    moving_ = true;
    update_buttons();
    run_in_background<review::MoveOutcome>(
        move_pool(), this,
        [moved = moved_, folders = folders_made_,
         ended = review::MovesRunning::instance().start()](const std::function<void(double)>&) {
            const AtEnd ending(ended);
            return review::move_back(moved, folders);
        },
        [this](Outcome<review::MoveOutcome> outcome) {
            if (auto* done = std::get_if<review::MoveOutcome>(&outcome)) {
                move_done(*done, true);
            } else {
                moving_ = false;
                update_buttons();
                show_message(std::get<Failure>(outcome).message, true);
            }
        });
}

void FrameReviewWindow::move_done(const review::MoveOutcome& outcome, bool back) {
    moving_ = false;
    if (!outcome.problem.isEmpty()) {
        update_buttons();
        show_message(outcome.problem, true);
        return;
    }
    std::vector<int> unread;
    for (const review::MovedFile& file : outcome.moved) {
        for (int index = 0; index < count(); ++index) {
            review::ReviewFrame& frame = frames_[static_cast<std::size_t>(index)];
            if (frame.path != file.from) {
                continue;
            }
            frame.path = file.to;
            cache_->rename(index, file.to);
            review::set_hand_mark(file.to, frame.hand);
            // What failed for the old path (a measurement or a header read during the move) is
            // tried again at the new place, as is a header read dropped for the path changed.
            frame.numbers_problem.clear();
            if (!frame.facts) {
                frame.facts_problem.clear();
                unread.push_back(index);
            }
            model_->frame_changed(index);
            break;
        }
        if (back) {
            // The file is where it came from again.
            moved_.erase(std::remove_if(moved_.begin(), moved_.end(),
                                        [&file](const review::MovedFile& each) {
                                            return each.to == file.from;
                                        }),
                         moved_.end());
        } else {
            moved_.push_back(file);
        }
    }
    if (back) {
        if (moved_.empty()) {
            folders_made_.clear();
        }
    } else {
        folders_made_ << outcome.folders_made;
    }
    if (!unread.empty()) {
        read_facts(unread, false);
    }
    measure_next();
    const int n = static_cast<int>(outcome.moved.size());
    QString text =
        back ? tr("Moved %n file(s) back.", nullptr, n)
             : tr("Moved %n file(s) into “%1”.", nullptr, n).arg(subfolder_field_->text());
    if (!outcome.refused.isEmpty()) {
        text +=
            QLatin1Char(' ') + tr("Not moved: %1.").arg(outcome.refused.join(QStringLiteral("; ")));
    }
    show_message(text, !outcome.refused.isEmpty());
    update_caption();
    update_buttons();
}

// --- Measuring ----------------------------------------------------------------------------------

void FrameReviewWindow::set_measurement(Measurement measurement) {
    measurement_ = std::move(measurement);
}

void FrameReviewWindow::set_parallel_measurements(int frames) {
    parallel_ = std::clamp(frames, 1, most_parallel);
}

void FrameReviewWindow::save_numbers(bool anew) {
    QString problem;
    if (!review::save_numbers(&problem) && !problem.isEmpty() && log_ != nullptr) {
        log_->warning(anew ? problem + QLatin1Char(' ') +
                                 tr("Until then the numbers Measure Anew forgot may come back "
                                    "in another run of Starbench or at its next start.")
                           : problem);
    }
}

int FrameReviewWindow::running_measurements() const noexcept {
    return review::MeasuringLoad::instance().running();
}

void FrameReviewWindow::measure() {
    if (measuring() || count() == 0) {
        return;
    }
    measure_stop_ = std::make_shared<std::atomic<bool>>(false);
    in_flight_.clear();
    measure_button_->setText(tr("Stop Measuring"));
    measure_next();
}

void FrameReviewWindow::measure_anew() {
    if (count() == 0) {
        return;
    }
    if (measure_stop_) {
        measure_stop_->store(true);
        measure_stop_.reset();
    }
    QStringList paths;
    for (review::ReviewFrame& frame : frames_) {
        paths << frame.path;
        frame.numbers.reset();
        frame.numbers_problem.clear();
    }
    review::forget_numbers(paths);
    save_numbers(true);
    refresh_numbers();
    measure();
}

void FrameReviewWindow::stop_measuring() {
    if (!measure_stop_) {
        return;
    }
    measure_stop_->store(true);
    measure_stop_.reset();
    in_flight_.clear();
    measure_button_->setText(tr("Measure"));
    flush();
    save_numbers();
    // A question asked stays shown until it is answered.
    if (question_kind_ == Question::none) {
        show_message(tr("Measuring stopped; Measure goes on with the frames not measured."));
    }
}

int FrameReviewWindow::next_to_measure() const {
    const auto wanted = [this](int frame) {
        const review::ReviewFrame& each = frames_[static_cast<std::size_t>(frame)];
        return frame >= 0 && !each.numbers && each.numbers_problem.isEmpty() &&
               in_flight_.count(frame) == 0;
    };
    // The rows in view first.
    const QRect shown = list_->viewport()->rect();
    const QModelIndex top = list_->indexAt(shown.topLeft());
    if (top.isValid()) {
        const QModelIndex bottom = list_->indexAt(QPoint(0, shown.bottom()));
        const int last = bottom.isValid() ? bottom.row() : count() - 1;
        for (int row = top.row(); row <= last; ++row) {
            const int frame = model_->frame_at(row);
            if (frame >= 0 && wanted(frame)) {
                return frame;
            }
        }
    }
    const int start = std::max(0, row_of_current());
    for (int k = 0; k < count(); ++k) {
        const int frame = model_->frame_at((start + k) % count());
        if (frame >= 0 && wanted(frame)) {
            return frame;
        }
    }
    return -1;
}

void FrameReviewWindow::measure_next() {
    if (!measure_stop_) {
        return;
    }
    const std::size_t budget = cache_->budget();
    review::MeasuringLoad& load = review::MeasuringLoad::instance();
    // Whether a frame waits for measurements to end (of this run, of one stopped or of a window
    // closed).
    bool waiting = false;
    while (true) {
        if (load.running() >= parallel_) {
            waiting = true;
            break;
        }
        const int chosen = next_to_measure();
        if (chosen < 0) {
            break;
        }
        review::ReviewFrame& candidate = frames_[static_cast<std::size_t>(chosen)];
        // Numbers kept from an earlier run, for a frame whose header is not read yet.
        if (!candidate.facts) {
            if (auto kept = review::kept_numbers(candidate.path)) {
                candidate.numbers = std::move(kept);
                model_->frame_changed(chosen);
                gather();
                continue;
            }
        }
        // Within the memory budget, but one frame always; a frame whose size the header has not
        // told (not read yet, or unreadable) only alone, holding the whole budget, and nothing
        // beside it whatever the budget becomes.
        const review::ReviewFrame& frame = candidate;
        const std::size_t memory =
            frame.facts ? review::measuring_memory(frame.facts->header.frame.width,
                                                   frame.facts->header.frame.height,
                                                   frame.facts->header.frame.channels)
                        : std::max<std::size_t>(budget, 1);
        if (load.running() > 0 &&
            (!frame.facts || load.alone() > 0 || load.memory() + memory > budget)) {
            waiting = true;
            break;
        }
        in_flight_.insert(chosen);
        const QString path = frame.path;
        run_in_background<review::FrameNumbers>(
            measure_pool(), this,
            [measurement = measurement_, path, stop = measure_stop_,
             ended = load.start(memory, !frame.facts)](const std::function<void(double)>&) {
                // Its memory is free only when it has ended, whether the window is there still
                // or not, and however it ends.
                const AtEnd ending(ended);
                if (stop->load()) {
                    throw ProcessCancelled();
                }
                return measurement(path, *stop);
            },
            [this, chosen, path, stop = measure_stop_](Outcome<review::FrameNumbers> outcome) {
                if (stop != measure_stop_) {
                    measure_next();
                    return;
                }
                in_flight_.erase(chosen);
                if (chosen >= count() || frames_[static_cast<std::size_t>(chosen)].path != path) {
                    measure_next();
                    return;
                }
                review::ReviewFrame& done = frames_[static_cast<std::size_t>(chosen)];
                if (auto* numbers = std::get_if<review::FrameNumbers>(&outcome)) {
                    done.numbers = *numbers;
                    review::keep_numbers(path, *numbers);
                    if (!save_timer_->isActive()) {
                        save_timer_->start();
                    }
                } else {
                    const Failure& failure = std::get<Failure>(outcome);
                    if (failure.kind == Failure::Kind::cancelled) {
                        return;
                    }
                    done.numbers_problem = failure.message;
                }
                gather();
                measure_next();
            });
    }
    // What measuring says waits while a question is asked, whose count and destination stay
    // until it is answered.
    const bool quiet = question_kind_ != Question::none;
    if (in_flight_.empty() && !waiting) {
        measure_stop_.reset();
        measure_button_->setText(tr("Measure"));
        flush();
        save_numbers();
        if (!quiet) {
            show_message(tr("Every frame is measured."));
        }
        return;
    }
    const int measured =
        static_cast<int>(std::count_if(frames_.begin(), frames_.end(), [](const auto& frame) {
            return frame.numbers.has_value() || !frame.numbers_problem.isEmpty();
        }));
    if (!quiet) {
        show_message(tr("Measuring: %1 of %2 done...").arg(measured).arg(count()));
    }
}

void FrameReviewWindow::gather() {
    gathered_ = true;
    if (!gather_timer_->isActive()) {
        gather_timer_->start();
    }
}

void FrameReviewWindow::flush() {
    gather_timer_->stop();
    if (gathered_) {
        refresh_numbers();
    }
}

void FrameReviewWindow::refresh_numbers() {
    gathered_ = false;
    apply_rules();
}

// --- Keys and the wheel -------------------------------------------------------------------------

bool FrameReviewWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_->viewport() && event->type() == QEvent::Wheel) {
        // The wheel over the list goes through the frames, one per notch.
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const int turned = wheel->angleDelta().y();
        if ((turned > 0 && wheel_rest_ < 0) || (turned < 0 && wheel_rest_ > 0)) {
            wheel_rest_ = 0;
        }
        wheel_rest_ += turned;
        const int notches = wheel_rest_ / 120;
        if (notches != 0) {
            wheel_rest_ -= notches * 120;
            step(-notches);
        }
        return true;
    }
    if ((watched == list_ || watched == view_) &&
        (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (event->type() == QEvent::KeyPress) {
            keyPressEvent(key);
        } else {
            keyReleaseEvent(key);
        }
        return key->isAccepted();
    }
    return QWidget::eventFilter(watched, event);
}

void FrameReviewWindow::keyPressEvent(QKeyEvent* event) {
    if (takes_typing(focusWidget()) ||
        event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
        event->ignore();
        return;
    }
    event->accept();
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Up:
        previous();
        return;
    case Qt::Key_Right:
    case Qt::Key_Down:
        next();
        return;
    case Qt::Key_Home:
        first();
        return;
    case Qt::Key_End:
        last();
        return;
    case Qt::Key_Space:
        if (!event->isAutoRepeat()) {
            playing_ ? pause() : play();
        }
        return;
    case Qt::Key_X:
        if (!event->isAutoRepeat()) {
            toggle_mark();
        }
        return;
    case Qt::Key_C:
        if (!event->isAutoRepeat()) {
            set_comparing(true);
        }
        return;
    case Qt::Key_F:
        view_->zoom_to_fit();
        return;
    case Qt::Key_1:
        view_->zoom_actual_pixels();
        return;
    default:
        event->ignore();
        QWidget::keyPressEvent(event);
    }
}

void FrameReviewWindow::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_C && !event->isAutoRepeat()) {
        set_comparing(false);
        event->accept();
        return;
    }
    event->ignore();
    QWidget::keyReleaseEvent(event);
}

} // namespace starbench::app
