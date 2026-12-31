// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_field_window.h"

#include "background.h"
#include "form_layout.h"
#include "image_session.h"
#include "numbers.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QThreadPool>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// How long the window waits after a change for more that come with it, in ms.
constexpr int coalesce_interval = 30;

constexpr std::array<const char*, 3> profile_keys{"moffat", "moffat_beta_4", "gaussian"};

} // namespace

QString star_number_text(double value, int decimals) {
    if (!std::isfinite(value)) {
        return QStringLiteral("–");
    }
    return number_locale().toString(value, 'f', decimals);
}

QString star_csv_field(const QString& text) {
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"')) &&
        !text.contains(QLatin1Char('\n'))) {
        return text;
    }
    QString quoted = text;
    quoted.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

StarFieldWindow::StarFieldWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                                 QSettings& store, const QString& name, QWidget* parent)
    : QWidget(parent), open_sessions_(std::move(open_sessions)), store_(store), name_(name) {
    computation_ = [this](Request request, std::shared_ptr<std::atomic<bool>> cancel,
                          std::function<void(std::optional<Result>, QString)> done) {
        // The result is held by a pointer, so that the outcome stays small.
        run_in_background<std::shared_ptr<Result>>(
            *QThreadPool::globalInstance(), this,
            [request = std::move(request),
             cancel = std::move(cancel)](const std::function<void(double)>& /*progress*/) {
                ExecutionContext context;
                context.cancel = cancel.get();
                auto result = std::make_shared<Result>();
                result->report = inspect_star_field(*request.image, request.options, context);
                result->scale = request.scale;
                return result;
            },
            [done = std::move(done)](Outcome<std::shared_ptr<Result>> outcome) {
                if (auto* result = std::get_if<std::shared_ptr<Result>>(&outcome)) {
                    done(std::move(**result), QString());
                    return;
                }
                const Failure& failure = std::get<Failure>(outcome);
                done(std::nullopt,
                     failure.kind == Failure::Kind::cancelled ? QString() : failure.message);
            });
    };
    update_timer_.setSingleShot(true);
    update_timer_.setInterval(coalesce_interval);
    connect(&update_timer_, &QTimer::timeout, this, &StarFieldWindow::update_now);

    store_.beginGroup(name_);
    const QString profile_key =
        store_.value(QStringLiteral("profile"), QString::fromLatin1(profile_keys[0])).toString();
    store_.endGroup();

    outer_ = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer_);
    outer_->setSizeConstraint(QLayout::SetMinimumSize);

    choices_ = new QGridLayout;
    form_layout::set_grid(*choices_);
    auto* image_label = new QLabel(tr("Image"), this);
    image_box_ = new QComboBox(this);
    image_box_->setObjectName(name_ + QStringLiteral("_image"));
    image_box_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    image_box_->setMinimumContentsLength(24);
    image_box_->setStatusTip(tr("The image measured: the active image, or another open image "
                                "pinned here."));
    image_label->setBuddy(image_box_);
    choices_->addWidget(image_label, 0, 0);
    choices_->addWidget(image_box_, 0, 1);

    auto* profile_label = new QLabel(tr("Profile"), this);
    profile_box_ = new QComboBox(this);
    profile_box_->setObjectName(name_ + QStringLiteral("_profile"));
    profile_box_->addItem(tr("Moffat, β fitted"));
    profile_box_->addItem(tr("Moffat, β = 4"));
    profile_box_->addItem(tr("Gaussian"));
    for (std::size_t i = 0; i < profile_keys.size(); ++i) {
        if (profile_key == QLatin1String(profile_keys[i])) {
            profile_box_->setCurrentIndex(static_cast<int>(i));
        }
    }
    profile_box_->setStatusTip(
        tr("The profile fitted to each star. A Moffat profile has the wings of real stars; its "
           "FWHM is a little smaller than that of a Gaussian fitted to the same star. Compare "
           "figures only between measurements with the same profile."));
    profile_label->setBuddy(profile_box_);
    choices_->addWidget(profile_label, 1, 0);
    auto* profile_row = new QHBoxLayout;
    form_layout::set_row(*profile_row);
    profile_row->addWidget(profile_box_);
    profile_row->addStretch(1);
    choices_->addLayout(profile_row, 1, 1);
    outer_->addLayout(choices_);

    bottom_ = new QHBoxLayout;
    form_layout::set_row(*bottom_);
    busy_ = new BusyIndicator(this);
    busy_->setObjectName(name_ + QStringLiteral("_busy"));
    // One line; a click opens a longer problem whole (steady_text.h).
    status_ = new SteadyText(this);
    status_->setObjectName(name_ + QStringLiteral("_status"));
    status_->setMinimumWidth(0);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    bottom_->addWidget(busy_);
    bottom_->addWidget(status_, 1);

    connect(image_box_, &QComboBox::activated, this, [this](int index) {
        const auto listed = static_cast<std::size_t>(index - 1);
        pin(index > 0 && listed < listed_.size() ? listed_[listed].data() : nullptr);
    });
    connect(profile_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        store_.beginGroup(name_);
        store_.setValue(QStringLiteral("profile"),
                        QString::fromLatin1(profile_keys[static_cast<std::size_t>(index)]));
        store_.endGroup();
        schedule();
    });
}

StarFieldWindow::~StarFieldWindow() {
    cancel_running();
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

// --- The image followed ------------------------------------------------------------------------

ImageSession* StarFieldWindow::session() const {
    return pinning_ ? pinned_.data() : active_.data();
}

void StarFieldWindow::set_active_session(ImageSession* session) {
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

void StarFieldWindow::pin(ImageSession* session) {
    pinned_ = session;
    pinning_ = session != nullptr;
    note_.clear();
    connect_session();
    refresh_images();
}

void StarFieldWindow::refresh_images() {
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
        connect(open, &ImageSession::name_changed, this, &StarFieldWindow::refresh_images,
                Qt::UniqueConnection);
        connect(open, &QObject::destroyed, this, &StarFieldWindow::refresh_images,
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
        if (pinning_ && open == pinned_.data()) {
            current = static_cast<int>(listed_.size());
        }
    }
    image_box_->setCurrentIndex(current);
}

void StarFieldWindow::connect_session() {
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
        connections_.push_back(
            connect(target, &ImageSession::shown_changed, this, &StarFieldWindow::schedule));
        connections_.push_back(
            connect(target, &ImageSession::history_changed, this, &StarFieldWindow::schedule));
        connections_.push_back(
            connect(target, &ImageSession::name_changed, this, &StarFieldWindow::refresh_images));
        connections_.push_back(connect(target, &QObject::destroyed, this, [this] {
            connections_.clear();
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

void StarFieldWindow::set_profile(StarFieldProfile profile) {
    profile_box_->setCurrentIndex(static_cast<int>(profile));
}

StarFieldProfile StarFieldWindow::profile() const {
    return static_cast<StarFieldProfile>(profile_box_->currentIndex());
}

void StarFieldWindow::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

void StarFieldWindow::begin() {
    refresh_images();
    forget();
}

void StarFieldWindow::complete_request(Request& /*request*/) const {}

bool StarFieldWindow::same_options(const Request& a, const Request& b) const {
    return a.options.grid == b.options.grid;
}

// --- Measuring ----------------------------------------------------------------------------------

void StarFieldWindow::schedule() { update_timer_.start(); }

void StarFieldWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    schedule();
}

std::optional<StarFieldWindow::Request> StarFieldWindow::current_request() const {
    const ImageSession* target = session();
    if (target == nullptr || target->image() == nullptr) {
        return std::nullopt;
    }
    Request request;
    request.image = target->image();
    request.scale = find_pixel_scale(target->document().metadata());
    switch (profile()) {
    case StarFieldProfile::moffat:
        request.options.detection.profile = StarProfile::moffat;
        break;
    case StarFieldProfile::moffat_beta_4:
        request.options.detection.profile = StarProfile::moffat;
        request.options.detection.moffat_beta = 4.0;
        break;
    case StarFieldProfile::gaussian:
        break;
    }
    complete_request(request);
    return request;
}

void StarFieldWindow::update_now() {
    update_timer_.stop();
    if (!isVisible()) {
        return;
    }
    const std::optional<Request> request = current_request();
    if (!request) {
        forget();
        return;
    }
    if (requested_ && requested_->image == request->image &&
        requested_->options.detection.profile == request->options.detection.profile &&
        requested_->options.detection.moffat_beta == request->options.detection.moffat_beta &&
        same_options(*requested_, *request)) {
        return;
    }
    start(*request);
}

void StarFieldWindow::start(Request request) {
    cancel_running();
    requested_ = std::move(request);
    const std::uint64_t sequence = ++sequence_;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    running_ = true;
    ++started_;
    update_busy();
    shown_changed();
    computation_(*requested_, cancel_,
                 [this, sequence](std::optional<Result> result, const QString& problem) {
                     finished(sequence, std::move(result), problem);
                 });
}

void StarFieldWindow::finished(std::uint64_t sequence, std::optional<Result> result,
                               const QString& problem) {
    if (sequence != sequence_ || !running_) {
        // Of a request that a newer one replaced: never shown.
        return;
    }
    running_ = false;
    cancel_.reset();
    if (!result) {
        shown_.reset();
        update_busy();
        shown_changed();
        if (!problem.isEmpty()) {
            set_status(tr("The stars could not be measured: %1").arg(problem), true);
        }
        return;
    }
    shown_ = Shown{*requested_, std::move(*result)};
    ++shown_number_;
    update_busy();
    shown_changed();
}

void StarFieldWindow::cancel_running() {
    if (cancel_) {
        cancel_->store(true);
    }
    cancel_.reset();
    running_ = false;
    ++sequence_;
}

void StarFieldWindow::forget() {
    cancel_running();
    requested_.reset();
    shown_.reset();
    update_busy();
    shown_changed();
}

std::shared_ptr<const Image> StarFieldWindow::result_image() const {
    return shown_ ? shown_->request.image : nullptr;
}

// --- The status ---------------------------------------------------------------------------------

QString StarFieldWindow::result_status() const {
    const StarFieldSummary& summary = shown_->result.report.summary;
    return tr("%1 stars found, %2 used.")
        .arg(number_locale().toString(static_cast<qulonglong>(summary.found)),
             number_locale().toString(static_cast<qulonglong>(summary.used)));
}

void StarFieldWindow::update_busy() {
    busy_->set_busy(running_);
    QString text;
    if (!note_.isEmpty()) {
        text = note_;
    } else if (session() == nullptr) {
        text = tr("No image");
    } else if (running_) {
        text = tr("Measuring the stars...");
    } else if (shown_) {
        text = result_status();
    }
    set_status(text);
}

void StarFieldWindow::set_status(const QString& text, bool problem) {
    status_->setText(text);
    status_->setToolTip(text);
    QPalette colours = status_->palette();
    colours.setColor(QPalette::WindowText, problem ? problem_colour() : secondary_text_colour());
    status_->setPalette(colours);
}

} // namespace starbench::app
