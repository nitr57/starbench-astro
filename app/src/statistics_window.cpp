// SPDX-License-Identifier: GPL-3.0-or-later

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/flux_scale.h>

#include "statistics_window.h"

#include "background.h"
#include "file_dialogs.h"
#include "form_layout.h"
#include "image_session.h"
#include "numbers.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/process.h>

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// How long the window waits after a change for more that come with it, in ms.
constexpr int coalesce_interval = 30;

/// The widest text a cell can show: a negative number in scientific notation with a three-digit
/// exponent. Wider than a position ("99999, 99999"), a count of samples or of the pixels at an
/// extreme, and a number on the 16-bit scale.
const char* const widest_cell = "-0.000000e-000";

/// Values from this magnitude on are written in scientific notation in every format, so that no
/// value is wider than a cell.
constexpr double largest_fixed = 1e7;

/// What is written for a value that is not there.
const QString& dash() {
    static const QString text = QStringLiteral("–");
    return text;
}

/// The keys of the rows in the settings.
constexpr std::array<const char*, statistics_row_count> row_keys{"samples",
                                                                 "non_finite",
                                                                 "out_of_range",
                                                                 "mean",
                                                                 "median",
                                                                 "surface_brightness",
                                                                 "minimum",
                                                                 "minimum_position",
                                                                 "minimum_count",
                                                                 "maximum",
                                                                 "maximum_position",
                                                                 "maximum_count",
                                                                 "standard_deviation",
                                                                 "average_deviation",
                                                                 "mad",
                                                                 "biweight_midvariance",
                                                                 "variance",
                                                                 "noise"};

constexpr std::array<const char*, 7> format_keys{"real",   "8_bit",  "10_bit",    "12_bit",
                                                 "14_bit", "16_bit", "scientific"};

std::size_t index_of(StatisticsRow row) { return static_cast<std::size_t>(row); }

StatisticsRow row_at(std::size_t index) { return static_cast<StatisticsRow>(index); }

/// The bits of an integer format, 0 for the others.
int bits_of(StatisticsNumberFormat format) {
    switch (format) {
    case StatisticsNumberFormat::bits8:
        return 8;
    case StatisticsNumberFormat::bits10:
        return 10;
    case StatisticsNumberFormat::bits12:
        return 12;
    case StatisticsNumberFormat::bits14:
        return 14;
    case StatisticsNumberFormat::bits16:
        return 16;
    case StatisticsNumberFormat::real:
    case StatisticsNumberFormat::scientific:
        break;
    }
    return 0;
}

QString count_text(std::size_t count) {
    return number_locale().toString(static_cast<qulonglong>(count));
}

QString position_text(const std::optional<PixelIndex>& position) {
    if (!position) {
        return dash();
    }
    return QStringLiteral("%1, %2").arg(count_text(position->x), count_text(position->y));
}

/// The surface brightness of a channel's median in mag/arcsec^2 with two decimals, from the zero
/// points Flux Calibration recorded; a dash for the luminance column, an image without them and
/// a median not above 0.
QString surface_brightness_text(const FluxScale* scale, std::size_t column, double median) {
    if (scale == nullptr || column >= scale->channels.size()) {
        return dash();
    }
    const double magnitude =
        surface_brightness(median, scale->channels[column].zero_point, scale->pixel_scale);
    return std::isfinite(magnitude) ? QString::number(magnitude, 'f', 2) : dash();
}

/// A field of a CSV file: in quotes, its quotes doubled, if it holds a comma, a quote or a line
/// break.
QString csv_field(const QString& text) {
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"')) &&
        !text.contains(QLatin1Char('\n'))) {
        return text;
    }
    QString quoted = text;
    quoted.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

} // namespace

QString statistics_value_text(double value, StatisticsNumberFormat format, int power) {
    if (!std::isfinite(value)) {
        return dash();
    }
    const QLocale locale = number_locale();
    const int bits = bits_of(format);
    if (bits > 0) {
        value *= std::pow(std::ldexp(1.0, bits) - 1.0, power);
    }
    if (format == StatisticsNumberFormat::scientific || std::abs(value) >= largest_fixed) {
        return locale.toString(value, 'e', 6);
    }
    return locale.toString(value, 'f', bits > 0 ? 3 : 6);
}

const char* const StatisticsWindow::settings_group = "statistics_window";

StatisticsWindow::StatisticsWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                                   QSettings& store, QWidget* parent)
    : QWidget(parent), open_sessions_(std::move(open_sessions)), store_(store) {
    setObjectName(QStringLiteral("statistics_window"));
    setWindowTitle(tr("Statistics"));
    computation_ = [this](Request request, std::shared_ptr<std::atomic<bool>> cancel,
                          std::function<void(std::optional<Result>, QString)> done) {
        run_in_background<Result>(
            *QThreadPool::globalInstance(), this,
            [request = std::move(request),
             cancel = std::move(cancel)](const std::function<void(double)>& /*progress*/) {
                StatisticsOptions options;
                options.compute = request.compute;
                options.range = request.range;
                if (request.mask) {
                    options.mask = request.mask->plane(0);
                    options.mask_inverted = request.mask_inverted;
                }
                ExecutionContext context;
                context.cancel = cancel.get();
                Result result;
                result.channels = image_statistics(*request.image, options, context);
                if (request.luminance) {
                    result.luminance = luminance_statistics(*request.image, options, context);
                }
                return result;
            },
            [done = std::move(done)](Outcome<Result> outcome) {
                if (auto* result = std::get_if<Result>(&outcome)) {
                    done(std::move(*result), QString());
                    return;
                }
                const Failure& failure = std::get<Failure>(outcome);
                done(std::nullopt,
                     failure.kind == Failure::Kind::cancelled ? QString() : failure.message);
            });
    };
    update_timer_.setSingleShot(true);
    update_timer_.setInterval(coalesce_interval);
    connect(&update_timer_, &QTimer::timeout, this, &StatisticsWindow::update_now);

    // The options, as the user left them.
    store_.beginGroup(QString::fromLatin1(settings_group));
    const QStringList hidden = store_.value(QStringLiteral("hidden_rows")).toStringList();
    const QString format_key =
        store_.value(QStringLiteral("format"), QString::fromLatin1(format_keys[0])).toString();
    normalised_ = store_.value(QStringLiteral("normalised"), true).toBool();
    const bool range_on = store_.value(QStringLiteral("range"), false).toBool();
    const double low = store_.value(QStringLiteral("low"), 0.0).toDouble();
    const double high = store_.value(QStringLiteral("high"), 1.0).toDouble();
    const bool selection =
        store_.value(QStringLiteral("region")).toString() == QLatin1String("selection");
    store_.endGroup();
    for (std::size_t i = 0; i < format_keys.size(); ++i) {
        if (format_key == QLatin1String(format_keys[i])) {
            format_ = static_cast<StatisticsNumberFormat>(i);
        }
    }

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);
    outer->setSizeConstraint(QLayout::SetMinimumSize);

    // What is measured.
    auto* choices = new QGridLayout;
    form_layout::set_grid(*choices);
    auto* image_label = new QLabel(tr("Image"), this);
    image_box_ = new QComboBox(this);
    image_box_->setObjectName(QStringLiteral("statistics_image"));
    // Names of any length do not change the window's width.
    image_box_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    image_box_->setMinimumContentsLength(24);
    image_box_->setStatusTip(tr("The image measured: the active image, or another open image "
                                "pinned here."));
    image_label->setBuddy(image_box_);
    options_ = new QToolButton(this);
    options_->setObjectName(QStringLiteral("statistics_options"));
    options_->setText(tr("Options"));
    options_->setPopupMode(QToolButton::InstantPopup);
    options_->setStatusTip(tr("Which statistics are shown, and how their numbers are written."));
    choices->addWidget(image_label, 0, 0);
    choices->addWidget(image_box_, 0, 1);
    choices->addWidget(options_, 0, 2);

    auto* region_label = new QLabel(tr("Region"), this);
    region_box_ = new QComboBox(this);
    region_box_->setObjectName(QStringLiteral("statistics_region"));
    region_box_->addItem(tr("Whole image"));
    region_box_->addItem(tr("Selection"));
    region_box_->setCurrentIndex(selection ? 1 : 0);
    region_box_->setStatusTip(tr("The pixels measured: all of them, or those the image's "
                                 "selection chooses (weight above 0; below 1 when it is "
                                 "inverted). The weights choose pixels; they do not weigh "
                                 "them."));
    region_label->setBuddy(region_box_);
    choices->addWidget(region_label, 1, 0);
    auto* region_row = new QHBoxLayout;
    form_layout::set_row(*region_row);
    region_row->addWidget(region_box_);
    region_row->addStretch(1);
    choices->addLayout(region_row, 1, 1, 1, 2);

    auto* range_label = new QLabel(tr("Range"), this);
    range_box_ = new QCheckBox(tr("Leave out samples at or below"), this);
    range_box_->setObjectName(QStringLiteral("statistics_range"));
    range_box_->setChecked(range_on);
    range_box_->setStatusTip(tr("Leaves out the samples at or below the low limit and at or "
                                "above the high one, such as the black edges of a registered "
                                "stack (0) and saturated stars (1); they are counted as out of "
                                "range. Off: every finite sample counts."));
    const auto make_limit = [this](const char* name, double value) {
        auto* field = new DecimalSpinBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setDecimals(6);
        field->setRange(-1e6, 1e6);
        field->setSingleStep(0.001);
        field->setValue(value);
        field->setStatusTip(range_box_->statusTip());
        return field;
    };
    low_ = make_limit("statistics_low", low);
    high_ = make_limit("statistics_high", high);
    auto* and_label = new QLabel(tr("and at or above"), this);
    choices->addWidget(range_label, 2, 0);
    auto* range_row = new QHBoxLayout;
    form_layout::set_row(*range_row);
    range_row->addWidget(range_box_);
    range_row->addWidget(low_);
    range_row->addWidget(and_label);
    range_row->addWidget(high_);
    range_row->addStretch(1);
    choices->addLayout(range_row, 2, 1, 1, 2);
    form_layout::set_one_width({low_, high_});
    outer->addLayout(choices);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The table: the labels in the window's font, the values in one of digits of one width.
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    cell_width_ = QFontMetrics(fixed).horizontalAdvance(QString::fromLatin1(widest_cell)) + 4;
    grid_ = new QGridLayout;
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(spacing::form_rows);
    grid_->setVerticalSpacing(spacing::tight);
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        auto* label = new QLabel(this);
        label->setObjectName(QStringLiteral("statistics_label_") +
                             QString::fromLatin1(row_keys[i]));
        labels_[i] = label;
        grid_->addWidget(label, static_cast<int>(i) + 1, 0);
    }
    // The columns of figures stand beside the labels; room the window has beyond them is at the
    // right (rebuild_columns).
    outer->addLayout(grid_);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // How it went, and the commands.
    auto* bottom = new QHBoxLayout;
    form_layout::set_row(*bottom);
    busy_ = new BusyIndicator(this);
    busy_->setObjectName(QStringLiteral("statistics_busy"));
    // One line, cut where a problem needs more: the window has the size of its figures, so the
    // whole text opens with a click (steady_text.h).
    status_ = new SteadyText(this);
    status_->setObjectName(QStringLiteral("statistics_status"));
    status_->setMinimumWidth(0);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    copy_ = new QPushButton(tr("Copy"), this);
    copy_->setObjectName(QStringLiteral("statistics_copy"));
    copy_->setStatusTip(tr("Copies the table as shown, as text separated by tabs."));
    save_ = new QPushButton(tr("Save as CSV..."), this);
    save_->setObjectName(QStringLiteral("statistics_save"));
    save_->setStatusTip(tr("Saves the table as shown as a CSV file, after lines that name the "
                           "image, the region and the options."));
    bottom->addWidget(busy_);
    bottom->addWidget(status_, 1);
    bottom->addWidget(copy_);
    bottom->addWidget(save_);
    outer->addLayout(bottom);

    // The options menu.
    options_menu_ = new QMenu(this);
    options_menu_->setObjectName(QStringLiteral("statistics_options_menu"));
    options_menu_->setToolTipsVisible(true);
    options_menu_->addSection(tr("Rows"));
    const std::array<QString, statistics_row_count> row_names{
        tr("Samples"),
        tr("Non-finite samples"),
        tr("Samples out of range"),
        tr("Mean"),
        tr("Median"),
        tr("Surface brightness of the median"),
        tr("Minimum"),
        tr("Position of the minimum"),
        tr("Pixels at the minimum"),
        tr("Maximum"),
        tr("Position of the maximum"),
        tr("Pixels at the maximum"),
        tr("Standard deviation"),
        tr("Average deviation"),
        tr("MAD"),
        tr("Biweight midvariance"),
        tr("Variance"),
        tr("Noise"),
    };
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        QAction* action = options_menu_->addAction(row_names[i]);
        action->setObjectName(QStringLiteral("statistics_show_") +
                              QString::fromLatin1(row_keys[i]));
        action->setCheckable(true);
        action->setChecked(!hidden.contains(QString::fromLatin1(row_keys[i])));
        connect(action, &QAction::toggled, this, [this] {
            update_rows();
            store_options();
            schedule();
        });
        row_actions_[i] = action;
    }
    options_menu_->addSeparator();
    normalised_action_ = options_menu_->addAction(tr("Normalise Scale Estimators"));
    normalised_action_->setObjectName(QStringLiteral("statistics_normalised"));
    normalised_action_->setCheckable(true);
    normalised_action_->setChecked(normalised_);
    normalised_action_->setToolTip(
        tr("Shows the MAD × 1.4826, the average deviation × 1.2533 and the square root of the "
           "biweight midvariance ÷ 1.009179: each an estimate of the standard deviation of "
           "normally distributed noise."));
    connect(normalised_action_, &QAction::toggled, this, &StatisticsWindow::set_normalised);
    options_menu_->addSection(tr("Numbers"));
    format_group_ = new QActionGroup(this);
    const std::array<QString, format_keys.size()> format_names{
        tr("Real, 0 to 1"),       tr("8-bit, 0 to 255"),    tr("10-bit, 0 to 1023"),
        tr("12-bit, 0 to 4095"),  tr("14-bit, 0 to 16383"), tr("16-bit, 0 to 65535"),
        tr("Scientific Notation")};
    for (std::size_t i = 0; i < format_keys.size(); ++i) {
        QAction* action = options_menu_->addAction(format_names[i]);
        action->setObjectName(QStringLiteral("statistics_format_") +
                              QString::fromLatin1(format_keys[i]));
        action->setCheckable(true);
        action->setChecked(static_cast<std::size_t>(format_) == i);
        action->setData(static_cast<int>(i));
        format_group_->addAction(action);
    }
    connect(format_group_, &QActionGroup::triggered, this, [this](QAction* action) {
        set_number_format(static_cast<StatisticsNumberFormat>(action->data().toInt()));
    });
    options_->setMenu(options_menu_);

    connect(image_box_, &QComboBox::activated, this, [this](int index) {
        const auto listed = static_cast<std::size_t>(index - 1);
        pin(index > 0 && listed < listed_.size() ? listed_[listed].data() : nullptr);
    });
    connect(region_box_, &QComboBox::currentIndexChanged, this, [this] {
        store_options();
        schedule();
    });
    connect(range_box_, &QCheckBox::toggled, this, [this] {
        store_options();
        schedule();
    });
    for (DecimalSpinBox* field : {low_, high_}) {
        connect(field, &QDoubleSpinBox::valueChanged, this, [this] {
            store_options();
            schedule();
        });
    }
    connect(copy_, &QPushButton::clicked, this, &StatisticsWindow::copy_table);
    connect(save_, &QPushButton::clicked, this, &StatisticsWindow::choose_csv_file);

    rebuild_columns(0, {});
    update_labels();
    update_rows();
    refresh_images();
    forget();
}

StatisticsWindow::~StatisticsWindow() {
    cancel_running();
    // The parts of the window are destroyed after its members; what they signal on the way must
    // not reach the window any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

// --- The image followed ------------------------------------------------------------------------

ImageSession* StatisticsWindow::session() const {
    return pinning_ ? pinned_.data() : active_.data();
}

void StatisticsWindow::set_active_session(ImageSession* session) {
    if (session == active_.data() && (pinning_ || session == watched_.data())) {
        return;
    }
    active_ = session;
    if (!pinning_) {
        note_.clear();
    }
    connect_session();
    refresh_images();
}

void StatisticsWindow::pin(ImageSession* session) {
    pinned_ = session;
    pinning_ = session != nullptr;
    note_.clear();
    connect_session();
    refresh_images();
}

void StatisticsWindow::refresh_images() {
    const QSignalBlocker blocker(image_box_);
    image_box_->clear();
    listed_.clear();
    const ImageSession* active = active_.data();
    image_box_->addItem(active != nullptr ? tr("Active image: %1").arg(active->name())
                                          : tr("Active image"));
    int current = 0;
    for (ImageSession* open : open_sessions_ ? open_sessions_() : std::vector<ImageSession*>{}) {
        listed_.emplace_back(open);
        image_box_->addItem(open->name());
        // The box lists the images anew when one is renamed or closed, whichever is measured.
        connect(open, &ImageSession::name_changed, this, &StatisticsWindow::refresh_images,
                Qt::UniqueConnection);
        connect(open, &QObject::destroyed, this, &StatisticsWindow::refresh_images,
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
        if (pinning_ && open == pinned_.data()) {
            current = static_cast<int>(listed_.size());
        }
    }
    image_box_->setCurrentIndex(current);
}

void StatisticsWindow::connect_session() {
    ImageSession* target = session();
    if (target == watched_.data() && (target == nullptr || !connections_.empty())) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    watched_ = target;
    if (target != nullptr) {
        // A step, undo or redo (also of the selection), a layer shown or hidden.
        connections_.push_back(
            connect(target, &ImageSession::shown_changed, this, &StatisticsWindow::schedule));
        connections_.push_back(
            connect(target, &ImageSession::history_changed, this, &StatisticsWindow::schedule));
        connections_.push_back(
            connect(target, &ImageSession::name_changed, this, &StatisticsWindow::refresh_images));
        connections_.push_back(connect(target, &QObject::destroyed, this, [this] {
            connections_.clear();
            // After the main window has dropped the image from its list.
            QTimer::singleShot(0, this, [this] {
                if (pinning_ && pinned_.isNull()) {
                    pinning_ = false;
                    note_ = tr("The pinned image was closed; the window follows the active "
                               "image again.");
                }
                connect_session();
                refresh_images();
                update_now();
            });
        }));
    }
    forget();
    schedule();
}

// --- Options ------------------------------------------------------------------------------------

void StatisticsWindow::set_row_shown(StatisticsRow row, bool shown) {
    row_actions_[index_of(row)]->setChecked(shown);
}

bool StatisticsWindow::row_shown(StatisticsRow row) const {
    return row_actions_[index_of(row)]->isChecked();
}

void StatisticsWindow::set_number_format(StatisticsNumberFormat format) {
    format_ = format;
    for (QAction* action : format_group_->actions()) {
        action->setChecked(action->data().toInt() == static_cast<int>(format));
    }
    store_options();
    update_values();
}

void StatisticsWindow::set_normalised(bool normalised) {
    normalised_ = normalised;
    if (normalised_action_->isChecked() != normalised) {
        normalised_action_->setChecked(normalised); // comes back here through toggled
        return;
    }
    store_options();
    update_labels();
    update_values();
}

void StatisticsWindow::set_range(std::optional<StatisticsRange> range) {
    const QSignalBlocker low_blocker(low_);
    const QSignalBlocker high_blocker(high_);
    if (range) {
        low_->setValue(range->low);
        high_->setValue(range->high);
    }
    range_box_->setChecked(range.has_value()); // stores and schedules if it changes
    store_options();
    schedule();
}

std::optional<StatisticsRange> StatisticsWindow::range() const {
    if (!range_box_->isChecked()) {
        return std::nullopt;
    }
    return StatisticsRange{low_->value(), high_->value()};
}

void StatisticsWindow::set_selection_region(bool selection) {
    region_box_->setCurrentIndex(selection ? 1 : 0);
}

bool StatisticsWindow::selection_region() const { return region_box_->currentIndex() == 1; }

void StatisticsWindow::store_options() const {
    QStringList hidden;
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        if (!row_actions_[i]->isChecked()) {
            hidden << QString::fromLatin1(row_keys[i]);
        }
    }
    store_.beginGroup(QString::fromLatin1(settings_group));
    store_.setValue(QStringLiteral("hidden_rows"), hidden);
    store_.setValue(QStringLiteral("format"),
                    QString::fromLatin1(format_keys[static_cast<std::size_t>(format_)]));
    store_.setValue(QStringLiteral("normalised"), normalised_);
    store_.setValue(QStringLiteral("range"), range_box_->isChecked());
    store_.setValue(QStringLiteral("low"), low_->value());
    store_.setValue(QStringLiteral("high"), high_->value());
    store_.setValue(QStringLiteral("region"),
                    selection_region() ? QStringLiteral("selection") : QStringLiteral("whole"));
    store_.endGroup();
}

void StatisticsWindow::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

// --- Computing ----------------------------------------------------------------------------------

void StatisticsWindow::schedule() { update_timer_.start(); }

void StatisticsWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    schedule();
}

std::optional<StatisticsWindow::Request> StatisticsWindow::current_request(QString& region) const {
    const ImageSession* target = session();
    if (target == nullptr || target->image() == nullptr) {
        return std::nullopt;
    }
    Request request;
    request.image = target->image();
    region = tr("the whole image");
    if (selection_region()) {
        const SelectionView selection = selection_view(target->document());
        if (selection.weights && selection.enabled &&
            selection.weights->width() == request.image->width() &&
            selection.weights->height() == request.image->height()) {
            request.mask = selection.weights;
            request.mask_inverted = selection.inverted;
            region = selection.inverted ? tr("the inverted selection") : tr("the selection");
        } else {
            region = tr("the whole image (it has no selection switched on)");
        }
    }
    request.compute.median =
        row_shown(StatisticsRow::median) || row_shown(StatisticsRow::surface_brightness);
    request.compute.mad = row_shown(StatisticsRow::mad);
    request.compute.average_deviation = row_shown(StatisticsRow::average_deviation);
    request.compute.biweight_midvariance = row_shown(StatisticsRow::biweight_midvariance);
    request.compute.extreme_positions =
        row_shown(StatisticsRow::minimum_position) || row_shown(StatisticsRow::maximum_position);
    request.compute.noise = row_shown(StatisticsRow::noise);
    request.range = range();
    request.luminance = request.image->channels() == 3;
    return request;
}

void StatisticsWindow::update_now() {
    update_timer_.stop();
    if (!isVisible()) {
        return;
    }
    if (const auto limits = range(); limits && !(limits->low < limits->high)) {
        cancel_running();
        requested_.reset();
        shown_.reset();
        update_values();
        update_busy();
        set_status(tr("The low limit of the range must be below the high one."), true);
        return;
    }
    QString region;
    const std::optional<Request> request = current_request(region);
    if (!request) {
        forget();
        return;
    }
    if (requested_ && *requested_ == *request) {
        // The same pixels, named otherwise: the whole image, also for the selection while
        // there is none.
        if (region != requested_region_) {
            requested_region_ = region;
            if (shown_) {
                shown_->region = region;
            }
            update_busy();
        }
        return;
    }
    start(*request, region);
}

void StatisticsWindow::start(Request request, QString region) {
    cancel_running();
    std::size_t columns = request.image->channels() + (request.luminance ? 1 : 0);
    QStringList titles;
    if (request.image->channels() == 3) {
        titles << tr("Red") << tr("Green") << tr("Blue");
    } else if (request.image->channels() == 1) {
        titles << tr("Grey");
    } else {
        for (std::size_t c = 0; c < request.image->channels(); ++c) {
            titles << tr("Channel %1").arg(c + 1);
        }
    }
    if (request.luminance) {
        titles << tr("Luminance");
    }
    rebuild_columns(columns, titles);
    // The zero points of Flux Calibration, for the surface brightness of the median.
    requested_flux_.reset();
    if (const ImageSession* target = session(); target != nullptr) {
        if (std::optional<FluxScale> scale =
                read_flux_scale(target->document().metadata(), request.image->channels())) {
            requested_flux_ = std::make_shared<const FluxScale>(std::move(*scale));
        }
    }
    requested_ = std::move(request);
    requested_region_ = std::move(region);
    const std::uint64_t sequence = ++sequence_;
    main_cancel_ = std::make_shared<std::atomic<bool>>(false);
    main_running_ = true;
    ++started_;
    Request main = *requested_;
    main.compute.noise = false;
    update_busy();
    update_values();
    computation_(std::move(main), main_cancel_,
                 [this, sequence](std::optional<Result> result, const QString& problem) {
                     main_finished(sequence, std::move(result), problem);
                 });
}

void StatisticsWindow::main_finished(std::uint64_t sequence, std::optional<Result> result,
                                     const QString& problem) {
    if (sequence != sequence_ || !main_running_) {
        // Of a request that a newer one replaced: never shown.
        return;
    }
    main_running_ = false;
    main_cancel_.reset();
    if (!result) {
        shown_.reset();
        update_values();
        update_busy();
        if (!problem.isEmpty()) {
            set_status(tr("The statistics could not be computed: %1").arg(problem), true);
        }
        return;
    }
    shown_ = Measured{*requested_, std::move(*result), false, requested_region_, requested_flux_};
    if (requested_->compute.noise) {
        start_noise();
    }
    update_values();
    update_busy();
}

void StatisticsWindow::start_noise() {
    const std::uint64_t sequence = sequence_;
    noise_cancel_ = std::make_shared<std::atomic<bool>>(false);
    noise_running_ = true;
    ++started_;
    Request noise = *requested_;
    noise.compute = StatisticsSet{.median = false,
                                  .mad = false,
                                  .average_deviation = false,
                                  .biweight_midvariance = false,
                                  .extreme_positions = false,
                                  .noise = true};
    computation_(std::move(noise), noise_cancel_,
                 [this, sequence](std::optional<Result> result, const QString& problem) {
                     noise_finished(sequence, std::move(result), problem);
                 });
}

void StatisticsWindow::noise_finished(std::uint64_t sequence, std::optional<Result> result,
                                      const QString& problem) {
    if (sequence != sequence_ || !noise_running_) {
        return;
    }
    noise_running_ = false;
    noise_cancel_.reset();
    if (result && shown_ && result->channels.size() == shown_->result.channels.size()) {
        for (std::size_t c = 0; c < result->channels.size(); ++c) {
            shown_->result.channels[c].noise = result->channels[c].noise;
        }
        if (result->luminance && shown_->result.luminance) {
            shown_->result.luminance->noise = result->luminance->noise;
        }
        shown_->noise = true;
    }
    update_values();
    update_busy();
    if (!result && !problem.isEmpty()) {
        set_status(tr("The noise could not be estimated: %1").arg(problem), true);
    }
}

void StatisticsWindow::cancel_running() {
    for (const auto& cancel : {main_cancel_, noise_cancel_}) {
        if (cancel) {
            cancel->store(true);
        }
    }
    main_cancel_.reset();
    noise_cancel_.reset();
    main_running_ = false;
    noise_running_ = false;
    // A result of what was running is of an older sequence and never shown.
    ++sequence_;
}

void StatisticsWindow::forget() {
    cancel_running();
    requested_.reset();
    shown_.reset();
    update_values();
    update_busy();
}

// --- What is shown ------------------------------------------------------------------------------

void StatisticsWindow::rebuild_columns(std::size_t columns, const QStringList& titles) {
    QStringList current;
    for (const QLabel* title : titles_) {
        current << title->text();
    }
    if (current == titles && cells_[0].size() == columns) {
        return;
    }
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    for (QLabel* title : titles_) {
        delete title;
    }
    titles_.clear();
    for (auto& row : cells_) {
        for (QLabel* cell : row) {
            delete cell;
        }
        row.clear();
    }
    for (std::size_t column = 0; column < columns; ++column) {
        auto* title = new QLabel(column < static_cast<std::size_t>(titles.size())
                                     ? titles[static_cast<qsizetype>(column)]
                                     : QString(),
                                 this);
        title->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        title->setMinimumWidth(cell_width_);
        QPalette colours = title->palette();
        colours.setColor(QPalette::WindowText, secondary_text_colour());
        title->setPalette(colours);
        titles_.push_back(title);
        grid_->addWidget(title, 0, static_cast<int>(column) + 1);
        for (std::size_t i = 0; i < statistics_row_count; ++i) {
            auto* cell = new QLabel(this);
            cell->setObjectName(QStringLiteral("statistics_cell_%1_%2")
                                    .arg(QString::fromLatin1(row_keys[i]))
                                    .arg(column));
            cell->setFont(fixed);
            cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            cell->setFixedWidth(std::max(cell_width_, title->sizeHint().width()));
            cell->setTextInteractionFlags(Qt::TextSelectableByMouse);
            cells_[i].push_back(cell);
            grid_->addWidget(cell, static_cast<int>(i) + 1, static_cast<int>(column) + 1);
        }
    }
    // The room beyond the last column of figures. The count is taken once: giving a column
    // beyond the last one a stretch makes the grid one column wider.
    const int stretched = static_cast<int>(columns) + 1;
    const int known = std::max(grid_->columnCount(), stretched + 1);
    for (int column = 0; column < known; ++column) {
        grid_->setColumnStretch(column, column == stretched ? 1 : 0);
    }
    update_rows();
}

void StatisticsWindow::update_labels() {
    const std::array<QString, statistics_row_count> plain{
        tr("Samples"),
        tr("Non-finite"),
        tr("Out of range"),
        tr("Mean"),
        tr("Median"),
        tr("Median, mag/arcsec²"),
        tr("Minimum"),
        tr("Minimum at x, y"),
        tr("Pixels at the minimum"),
        tr("Maximum"),
        tr("Maximum at x, y"),
        tr("Pixels at the maximum"),
        tr("Standard deviation"),
        normalised_ ? tr("Average deviation × 1.2533") : tr("Average deviation"),
        normalised_ ? tr("MAD × 1.4826") : tr("MAD"),
        normalised_ ? tr("√ Biweight midvariance ÷ 1.009179") : tr("Biweight midvariance"),
        tr("Variance"),
        tr("Noise (multiscale, 1 layer)"),
    };
    const std::array<QString, statistics_row_count> tips{
        tr("The samples measured: the finite ones of the region, less those out of range."),
        tr("Samples without a value (NaN) or infinite: never measured."),
        tr("Finite samples left out by the range."),
        tr("The arithmetic mean."),
        tr("The middle value: exact, from every sample."),
        tr("The surface brightness of the median in AB magnitudes per square arcsecond, from "
           "the zero points Flux Calibration recorded with the image: the brightness of the sky "
           "while the background has not been taken off. A dash where the image has no flux "
           "calibration or the median is not above 0."),
        tr("The lowest value."),
        tr("The first pixel, row by row from the top left, with the lowest value."),
        tr("How many of the samples measured have the lowest value: one is a dark pixel, "
           "thousands an image clipped at the black point."),
        tr("The highest value."),
        tr("The first pixel, row by row from the top left, with the highest value."),
        tr("How many of the samples measured have the highest value: one is a hot pixel or a "
           "star's core, thousands a clipped image."),
        tr("The population standard deviation: the square root of the variance."),
        tr("The mean absolute deviation from the median; normalised, times √(π/2), an estimate "
           "of the standard deviation of normally distributed data."),
        tr("The median absolute deviation from the median; normalised, times 1.4826, an "
           "estimate of the standard deviation of normally distributed data that outliers such "
           "as stars barely change."),
        tr("The biweight midvariance (tuning constant 9), a robust variance; normalised, its "
           "square root ÷ 1.009179, an estimate of the standard deviation of normally "
           "distributed data."),
        tr("The population variance: the mean squared deviation from the mean."),
        tr("The noise: the standard deviation of the first layer of the starlet transform, "
           "over its value for white noise, where no layer holds significant structure, so that "
           "stars and nebulae are left out. It assumes noise independent from pixel to pixel; "
           "computed after the others."),
    };
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        labels_[i]->setText(plain[i]);
        labels_[i]->setToolTip(tips[i]);
        labels_[i]->setStatusTip(tips[i]);
    }
}

void StatisticsWindow::update_rows() {
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        const bool shown = row_actions_[i] == nullptr || row_actions_[i]->isChecked();
        labels_[i]->setVisible(shown);
        for (QLabel* cell : cells_[i]) {
            cell->setVisible(shown);
        }
    }
    emit size_hint_changed();
}

QStringList StatisticsWindow::row_values(StatisticsRow row) const {
    QStringList values;
    const std::size_t columns = cells_[0].size();
    for (std::size_t column = 0; column < columns; ++column) {
        if (!shown_) {
            values << dash();
            continue;
        }
        const Result& result = shown_->result;
        const ChannelStatistics* channel = nullptr;
        if (column < result.channels.size()) {
            channel = &result.channels[column];
        } else if (result.luminance) {
            channel = &*result.luminance;
        }
        if (channel == nullptr) {
            values << dash();
            continue;
        }
        const auto value = [&](double number, int power = 1) {
            return statistics_value_text(number, format_, power);
        };
        switch (row) {
        case StatisticsRow::samples:
            values << count_text(channel->count);
            break;
        case StatisticsRow::non_finite:
            values << count_text(channel->non_finite_count);
            break;
        case StatisticsRow::out_of_range:
            values << count_text(channel->out_of_range_count);
            break;
        case StatisticsRow::mean:
            values << value(channel->mean);
            break;
        case StatisticsRow::median:
            values << value(channel->median);
            break;
        case StatisticsRow::surface_brightness:
            values << surface_brightness_text(shown_->flux.get(), column, channel->median);
            break;
        case StatisticsRow::minimum:
            values << value(channel->minimum);
            break;
        case StatisticsRow::minimum_position:
            values << position_text(channel->minimum_position);
            break;
        case StatisticsRow::minimum_count:
            values << (channel->count > 0 ? count_text(channel->minimum_count) : dash());
            break;
        case StatisticsRow::maximum:
            values << value(channel->maximum);
            break;
        case StatisticsRow::maximum_position:
            values << position_text(channel->maximum_position);
            break;
        case StatisticsRow::maximum_count:
            values << (channel->count > 0 ? count_text(channel->maximum_count) : dash());
            break;
        case StatisticsRow::standard_deviation:
            values << value(channel->standard_deviation);
            break;
        case StatisticsRow::average_deviation:
            values << (normalised_ ? value(channel->average_deviation *
                                           average_deviation_to_standard_deviation)
                                   : value(channel->average_deviation));
            break;
        case StatisticsRow::mad:
            values << (normalised_ ? value(channel->mad * mad_to_standard_deviation)
                                   : value(channel->mad));
            break;
        case StatisticsRow::biweight_midvariance:
            values << (normalised_ ? value(std::sqrt(channel->biweight_midvariance) /
                                           biweight_to_standard_deviation)
                                   : value(channel->biweight_midvariance, 2));
            break;
        case StatisticsRow::variance:
            values << value(channel->variance, 2);
            break;
        case StatisticsRow::noise:
            values << (shown_->noise ? value(channel->noise) : dash());
            break;
        }
    }
    return values;
}

void StatisticsWindow::update_values() {
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        const StatisticsRow row = row_at(i);
        const QStringList values = row_values(row);
        // Dimmed while a newer result is computing: shown, but no longer of the image as it is.
        const bool stale = main_running_ || (row == StatisticsRow::noise && noise_running_);
        for (std::size_t column = 0; column < cells_[i].size(); ++column) {
            QLabel* cell = cells_[i][column];
            cell->setText(values[static_cast<qsizetype>(column)]);
            QPalette colours = palette();
            colours.setColor(QPalette::WindowText,
                             stale ? muted_text_colour() : colours.color(QPalette::WindowText));
            cell->setPalette(colours);
        }
    }
    const bool any = shown_.has_value();
    copy_->setEnabled(any);
    save_->setEnabled(any);
}

void StatisticsWindow::update_busy() {
    busy_->set_busy(computing());
    QString text;
    if (!note_.isEmpty()) {
        text = note_;
    } else if (session() == nullptr) {
        text = tr("No image");
    } else if (main_running_) {
        text = tr("Measuring...");
    } else if (shown_) {
        const ChannelStatistics& first = shown_->result.channels.front();
        const auto pixels = static_cast<qulonglong>(first.finite_count + first.non_finite_count);
        text = tr("Exact, from the %1 pixels of %2.")
                   .arg(number_locale().toString(pixels), shown_->region);
        if (noise_running_) {
            text += QLatin1Char(' ') + tr("Estimating the noise...");
        }
    }
    set_status(text);
}

void StatisticsWindow::set_status(const QString& text, bool problem) {
    status_->setText(text);
    status_->setToolTip(text);
    QPalette colours = status_->palette();
    colours.setColor(QPalette::WindowText, problem ? problem_colour() : secondary_text_colour());
    status_->setPalette(colours);
}

QLabel* StatisticsWindow::cell(StatisticsRow row, std::size_t column) const {
    const auto& cells = cells_[index_of(row)];
    return column < cells.size() ? cells[column] : nullptr;
}

QString StatisticsWindow::row_label(StatisticsRow row) const {
    return labels_[index_of(row)]->text();
}

QString StatisticsWindow::value_text(StatisticsRow row, std::size_t column) const {
    const QLabel* shown = cell(row, column);
    return shown != nullptr ? shown->text() : QString();
}

QStringList StatisticsWindow::column_titles() const {
    QStringList titles;
    for (const QLabel* title : titles_) {
        titles << title->text();
    }
    return titles;
}

// --- Copy and CSV -------------------------------------------------------------------------------

QString StatisticsWindow::tab_separated_text() const {
    QStringList lines{(QStringList{tr("Statistic")} + column_titles()).join(QLatin1Char('\t'))};
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        if (!row_shown(row_at(i))) {
            continue;
        }
        QStringList fields{labels_[i]->text()};
        for (const QString& value : row_values(row_at(i))) {
            fields << (value == dash() ? QString() : value);
        }
        lines << fields.join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString StatisticsWindow::header_text() const {
    QStringList lines{tr("Starbench statistics")};
    const ImageSession* target = session();
    if (target != nullptr) {
        const QString file = QFileInfo(target->file_path()).fileName();
        lines << (file.isEmpty() ? tr("Image: %1").arg(target->name())
                                 : tr("Image: %1, file %2").arg(target->name(), file));
    }
    if (shown_) {
        const ChannelStatistics& first = shown_->result.channels.front();
        lines << tr("Region: %1, %2 pixels")
                     .arg(shown_->region, number_locale().toString(static_cast<qulonglong>(
                                              first.finite_count + first.non_finite_count)));
        const std::optional<StatisticsRange>& limits = shown_->request.range;
        lines << (limits ? tr("Range: samples at or below %1 and at or above %2 left out")
                               .arg(number_locale().toString(limits->low, 'g', 10),
                                    number_locale().toString(limits->high, 'g', 10))
                         : tr("Range: every finite sample"));
    }
    const QList<QAction*> formats = format_group_->actions();
    lines << tr("Numbers: %1").arg(formats[static_cast<qsizetype>(format_)]->text());
    lines << (normalised_ ? tr("Scale estimators: normalised to the standard deviation of "
                               "normally distributed data")
                          : tr("Scale estimators: unscaled"));
    return lines.join(QLatin1Char('\n'));
}

QString StatisticsWindow::csv_text() const {
    QStringList lines;
    for (const QString& line : header_text().split(QLatin1Char('\n'))) {
        lines << QStringLiteral("# ") + line;
    }
    QStringList titles{csv_field(tr("Statistic"))};
    for (const QString& title : column_titles()) {
        titles << csv_field(title);
    }
    lines << titles.join(QLatin1Char(','));
    for (std::size_t i = 0; i < statistics_row_count; ++i) {
        if (!row_shown(row_at(i))) {
            continue;
        }
        QStringList fields{csv_field(labels_[i]->text())};
        for (const QString& value : row_values(row_at(i))) {
            fields << (value == dash() ? QString() : csv_field(value));
        }
        lines << fields.join(QLatin1Char(','));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool StatisticsWindow::save_csv(const QString& file_path) {
    QSaveFile file(file_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(csv_text().toUtf8()) < 0 || !file.commit()) {
        set_status(tr("%1 could not be written: %2")
                       .arg(QFileInfo(file_path).fileName(), file.errorString()),
                   true);
        return false;
    }
    set_status(tr("Saved as %1.").arg(QFileInfo(file_path).fileName()));
    return true;
}

void StatisticsWindow::choose_csv_file() {
    const ImageSession* target = session();
    store_.beginGroup(QString::fromLatin1(settings_group));
    QString folder = store_.value(QStringLiteral("folder")).toString();
    store_.endGroup();
    if (folder.isEmpty() && target != nullptr && !target->file_path().isEmpty()) {
        folder = QFileInfo(target->file_path()).absolutePath();
    }
    const QString name =
        target != nullptr ? tr("%1 statistics.csv").arg(target->name()) : tr("statistics.csv");
    const QString chosen = file_dialogs::save_file(
        this, tr("Save Statistics as CSV"),
        folder.isEmpty() ? name : folder + QLatin1Char('/') + name, tr("CSV files (*.csv)"));
    if (chosen.isEmpty()) {
        return;
    }
    store_.beginGroup(QString::fromLatin1(settings_group));
    store_.setValue(QStringLiteral("folder"), QFileInfo(chosen).absolutePath());
    store_.endGroup();
    save_csv(chosen);
}

void StatisticsWindow::copy_table() const {
    QGuiApplication::clipboard()->setText(tab_separated_text());
}

} // namespace starbench::app
