// SPDX-License-Identifier: GPL-3.0-or-later

#include "observation_tools.h"

#include "background.h"
#include "form_layout.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "numbers.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/illumination.h>
#include <starbench/star_measurement.h>

#include <QCheckBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

namespace starbench::app {

ExposurePlan plan_exposure(double current, double extra, double target_factor) {
    if (!(current > 0 && extra >= 0 && target_factor >= 1) ||
        !std::isfinite(current + extra + target_factor)) {
        throw std::invalid_argument("Invalid exposure plan");
    }
    return {std::sqrt(1 + extra / current), current * (target_factor * target_factor - 1)};
}

std::optional<double> exposure_seconds(const ImageMetadata& metadata) {
    // A total takes priority over a single-frame duration. Within a field, conflicting
    // values or an unreadable entry make the duration ambiguous, regardless of record order.
    struct Field {
        std::optional<double> value;
        bool invalid = false;
    };
    const auto read = [&metadata](std::string_view key) {
        Field field;
        for (const auto& entry : metadata.keywords) {
            if (entry.name != key) {
                continue;
            }
            double number = 0;
            if (const auto* real = std::get_if<double>(&entry.value)) {
                number = *real;
            } else if (const auto* integer = std::get_if<std::int64_t>(&entry.value)) {
                number = static_cast<double>(*integer);
            } else if (const auto* text = std::get_if<std::string>(&entry.value)) {
                number = number_locale().toDouble(QString::fromStdString(*text).trimmed());
            }
            if (!std::isfinite(number) || number <= 0 || (field.value && *field.value != number)) {
                field.invalid = true;
                break;
            }
            field.value = number;
        }
        return field;
    };
    const auto total = read("TEXPTIME");
    if (total.invalid || total.value) {
        return total.invalid ? std::nullopt : total.value;
    }
    // With only NCOMBINE and EXPTIME it is ambiguous whether the time is per frame.
    if (read_illumination_header(metadata).stack) {
        return {};
    }
    // Some writers store counts as strings instead of FITS numbers.
    for (const auto* key : {"NCOMBINE", "STACKCNT", "NSTACK", "SNAPSHOT"}) {
        const auto frames = read(key);
        if (frames.invalid || frames.value.value_or(1) != 1) {
            return {};
        }
    }
    const auto single = read("EXPTIME");
    const auto alternative = read("EXPOSURE");
    if (single.invalid || alternative.invalid ||
        (single.value && alternative.value && single.value != alternative.value)) {
        return {};
    }
    return single.value ? single.value : alternative.value;
}

ExposureAnalysis::ExposureAnalysis(MainWindow& owner) {
    setWindowTitle(tr("Exposure Analysis"));
    auto* layout = new QVBoxLayout(this);
    auto* note =
        new QLabel(tr("Estimate the gain from more frames of the same exposure under "
                      "unchanged conditions. Assumes independent noise and equal weights."),
                   this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* read = new QPushButton(tr("Read time from active image"), this);
    layout->addWidget(read);
    auto* source = new SteadyText(this);
    source->setObjectName(QStringLiteral("exposure_source"));
    source->setTextFormat(Qt::PlainText);
    source->set_least_lines(2);
    layout->addWidget(source);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    const auto field = [this, form](const QString& name, const QString& label, double low,
                                    double high, double initial) {
        auto* box = new DecimalSpinBox(this);
        box->setObjectName(name);
        box->setDecimals(3);
        box->setRange(low, high);
        box->setValue(initial);
        form->addRow(label, box);
        return box;
    };
    auto* current = field(QStringLiteral("current_seconds"), tr("Current total (s)"), 0, 1e9, 0);
    auto* extra = field(QStringLiteral("extra_seconds"), tr("Additional time (s)"), 0, 1e9, 3600);
    auto* gain = new SteadyText(this);
    form->addRow(tr("Expected SNR gain"), gain);
    auto* target = field(QStringLiteral("target_factor"), tr("Target SNR factor"), 1, 100, 1.5);
    target->setSingleStep(0.1);
    auto* required = new SteadyText(this);
    required->set_least_lines(2);
    form->addRow(tr("Extra time for target"), required);
    layout->addStretch();
    const auto refresh = [=] {
        if (current->value() == 0) {
            gain->clear();
            required->clear();
            return;
        }
        const auto plan = plan_exposure(current->value(), extra->value(), target->value());
        gain->setText(tr("%1 %").arg(100 * (plan.snr_factor - 1), 0, 'f', 2));
        required->setText(tr("%1 s (%2 h)")
                              .arg(plan.extra_seconds, 0, 'f', 2)
                              .arg(plan.extra_seconds / 3600, 0, 'f', 3));
    };
    for (auto* box : {current, extra, target}) {
        connect(box, &DecimalSpinBox::valueChanged, this, refresh);
    }
    const auto show_source = [source, current](const QString& description) {
        const bool missing = current->value() == 0;
        auto colours = source->palette();
        colours.setColor(QPalette::WindowText, missing ? problem_colour() : text_colour());
        source->setPalette(colours);
        source->setText(missing ? tr("No unambiguous time available. Enter the total in seconds.")
                                : description);
    };
    connect(current, &DecimalSpinBox::valueChanged, this,
            [show_source] { show_source(tr("Manual total exposure")); });
    connect(read, &QPushButton::clicked, this, [&owner, current, show_source] {
        auto* active = owner.active_image_window();
        const auto time =
            active ? exposure_seconds(active->session().document().metadata()) : std::nullopt;
        if (!time || *time > current->maximum() || *time < 0.001) {
            current->setValue(0);
            show_source({});
            return;
        }
        current->setValue(*time);
        show_source(tr("Time from %1").arg(active->session().name()));
    });
    read->click();
}

QualityFigures measure_quality(const Image& image, const std::atomic<bool>& cancel) {
    ExecutionContext context;
    context.cancel = &cancel;
    context.thread_limit = 2;
    StarDetectionOptions options;
    options.sample_stars = 300;
    const auto stars = measure_stars(image, options, context);
    QualityFigures result{stars.noise, stars.median_fwhm, 0, 0, 0};
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        if (i % 65536 == 0 && cancel.load()) {
            throw ProcessCancelled();
        }
        bool valid = false;
        bool low = false;
        bool high = false;
        for (std::size_t c = 0; c < image.channels(); ++c) {
            const float sample = image.samples()[c * image.plane_size() + i];
            if (std::isfinite(sample)) {
                valid = true;
                low |= sample <= 0;
                high |= sample >= 1;
            }
        }
        result.low += low;
        result.high += high;
        result.valid += valid;
    }
    return result;
}

QualityMonitor::QualityMonitor(MainWindow& owner, QThreadPool& pool) : pool_(pool) {
    setWindowTitle(tr("Image Quality Monitor"));
    auto* layout = new QVBoxLayout(this);
    auto* grid = new QGridLayout;
    layout->addLayout(grid);
    grid->addWidget(new QLabel(tr("Reference"), this), 0, 1);
    grid->addWidget(new QLabel(tr("Current"), this), 0, 2);
    grid->addWidget(new QLabel(tr("Difference"), this), 0, 3);
    grid->addWidget(new QLabel(tr("Current − reference"), this), 1, 3);
    grid->addWidget(new QLabel(tr("Image"), this), 1, 0);
    reference_name_ = new SteadyText(this);
    current_name_ = new SteadyText(this);
    reference_name_->setObjectName(QStringLiteral("reference_image"));
    current_name_->setObjectName(QStringLiteral("current_image"));
    for (auto* name : {reference_name_, current_name_}) {
        name->setTextFormat(Qt::PlainText);
        name->set_least_lines(2);
    }
    grid->addWidget(reference_name_, 1, 1);
    grid->addWidget(current_name_, 1, 2);
    int row = 2;
    for (const auto& label :
         {tr("Noise"), tr("Star FWHM (px)"), tr("Pixels ≥ 1"), tr("Pixels ≤ 0")}) {
        grid->addWidget(new QLabel(label, this), row++, 0);
    }
    for (int col = 0; col < 2; ++col) {
        grid->setColumnStretch(col + 1, 1);
        row = 2;
        for (auto*& cell : cells_[static_cast<std::size_t>(col)]) {
            cell = new SteadyText(this);
            grid->addWidget(cell, row++, col + 1);
        }
    }
    cells_[0][2]->setObjectName(QStringLiteral("reference_high"));
    cells_[1][2]->setObjectName(QStringLiteral("current_high"));
    grid->setColumnStretch(3, 1);
    row = 2;
    for (auto*& cell : differences_) {
        cell = new SteadyText(this);
        grid->addWidget(cell, row++, 3);
    }
    differences_[0]->setObjectName(QStringLiteral("difference_noise"));
    differences_[1]->setObjectName(QStringLiteral("difference_fwhm"));
    differences_[2]->setObjectName(QStringLiteral("difference_high"));
    differences_[3]->setObjectName(QStringLiteral("difference_low"));
    auto* key = new QLabel(tr("Green means a lower value, red a higher one. Clipping differences "
                              "are in percentage points (pp)."),
                           this);
    key->setWordWrap(true);
    layout->addWidget(key);
    lock_ = new QCheckBox(tr("Lock reference when switching images"), this);
    layout->addWidget(lock_);
    keep_ = new QPushButton(tr("Use current measurements as reference"), this);
    layout->addWidget(keep_);
    connect(lock_, &QCheckBox::toggled, this, [this](bool locked) {
        if (!locked && (!session_ || session_ != reference_session_)) {
            // A full preview needs a fresh baseline from the active document.
            if (session_ && current_ && !session_->shown().preview_result) {
                set_reference(current_);
            } else {
                set_reference(std::nullopt);
                schedule();
            }
        }
        keep_->setEnabled(!locked && current_.has_value());
    });
    connect(keep_, &QPushButton::clicked, this, [this] {
        if (current_) {
            set_reference(current_);
            if (session_->shown().preview_result) {
                reference_name_->setText(tr("%1 · Full preview").arg(session_->name()));
            }
        }
    });
    auto* note = new QLabel(tr("Clipping counts each pixel once per limit if any finite channel "
                               "reaches it. Measurements use the image before display stretch."),
                            this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* status_row = new QHBoxLayout;
    form_layout::set_row(*status_row);
    busy_ = new BusyIndicator(this);
    status_row->addWidget(busy_, 0, Qt::AlignTop);
    status_ = new SteadyText(this);
    status_->setTextFormat(Qt::PlainText);
    status_->set_least_lines(2);
    status_row->addWidget(status_, 1);
    layout->addLayout(status_row);
    layout->addStretch();
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &QualityMonitor::measure);
    const auto track = [this](ImageWindow* window) {
        follow(window ? &window->session() : nullptr);
    };
    connect(&owner, &MainWindow::active_image_changed, this, track);
    track(owner.active_image_window());
}

QualityMonitor::~QualityMonitor() {
    if (running_) {
        running_->store(true);
    }
}

void QualityMonitor::display(std::size_t column, const std::optional<QualityFigures>& figures) {
    display_difference();
    auto& cells = cells_[column];
    for (auto* cell : cells) {
        cell->setText(QStringLiteral("—"));
    }
    if (!figures || !figures->valid) {
        return;
    }
    const auto& values = *figures;
    if (std::isfinite(values.noise)) {
        cells[0]->setText(QString::number(values.noise, 'g', 5));
    }
    if (std::isfinite(values.fwhm)) {
        cells[1]->setText(QString::number(values.fwhm, 'f', 2));
    }
    const auto count = [&values](std::size_t n) {
        return tr("%1 (%2 %)")
            .arg(n)
            .arg(100.0 * static_cast<double>(n) / static_cast<double>(values.valid), 0, 'f', 3);
    };
    cells[2]->setText(count(values.high));
    cells[3]->setText(count(values.low));
}

void QualityMonitor::display_difference() {
    for (auto* cell : differences_) {
        cell->setText(QStringLiteral("—"));
        cell->setPalette(QPalette());
    }
    if (!reference_ || !current_ || !reference_->valid || !current_->valid) {
        return;
    }
    const auto show = [this](std::size_t row, double delta, bool clipping = false) {
        if (!std::isfinite(delta)) {
            return;
        }
        auto* cell = differences_[row];
        QString text = QString::number(delta, 'g', 4);
        if (delta > 0) {
            text.prepend(QLatin1Char('+'));
        }
        cell->setText(clipping ? tr("%1 pp").arg(text) : text);
        if (delta != 0) {
            auto colours = cell->palette();
            colours.setColor(QPalette::WindowText, channel_colour(delta < 0 ? 1 : 0));
            cell->setPalette(colours);
        }
    };
    const auto& a = *reference_;
    const auto& b = *current_;
    show(0, b.noise - a.noise);
    show(1, b.fwhm - a.fwhm);
    // Compare fractions before rounding, even for images with different valid pixel counts.
    const auto fraction = [](std::size_t count, std::size_t valid) {
        return static_cast<double>(count) / static_cast<double>(valid);
    };
    show(2, 100 * (fraction(b.high, b.valid) - fraction(a.high, a.valid)), true);
    show(3, 100 * (fraction(b.low, b.valid) - fraction(a.low, a.valid)), true);
}

void QualityMonitor::update_source() {
    current_name_->setText(session_->name());
    if (current_) {
        const auto label =
            session_->shown().preview_result ? tr("%1 · Full preview") : tr("%1 · Image");
        status_->setText(label.arg(session_->name()));
    }
}

void QualityMonitor::set_reference(std::optional<QualityFigures> figures) {
    reference_ = figures;
    reference_session_ = figures ? session_.data() : nullptr;
    reference_name_->setText(figures ? session_->name() : QStringLiteral("—"));
    display(0, reference_);
    lock_->setEnabled(figures && figures->valid);
}

void QualityMonitor::follow(ImageSession* session) {
    if (session_) {
        disconnect(session_, nullptr, this, nullptr);
    }
    session_ = session;
    current_name_->setText(session ? session->name() : QStringLiteral("—"));
    if (session) {
        connect(session, &ImageSession::name_changed, this, &QualityMonitor::update_source);
        connect(session, &ImageSession::shown_changed, this, &QualityMonitor::schedule);
        connect(session, &ImageSession::quick_preview_changed, this, &QualityMonitor::schedule);
        connect(session, &ImageSession::preview_busy_changed, this, &QualityMonitor::schedule);
        connect(session, &ImageSession::full_preview_waits_changed, this,
                &QualityMonitor::schedule);
        connect(session, &QObject::destroyed, this, [this] { follow(nullptr); });
    }
    if (!lock_->isChecked()) {
        set_reference(std::nullopt);
    }
    schedule();
}

void QualityMonitor::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    schedule();
}

void QualityMonitor::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    schedule();
}

void QualityMonitor::schedule() {
    timer_.stop();
    if (running_) {
        running_->store(true);
    }
    keep_->setEnabled(false);
    current_.reset();
    display(1, current_);
    if (!session_ || !isVisible()) {
        busy_->set_busy(false);
        status_->setText(tr("Open an image to measure it."));
        return;
    }
    const auto shown = session_->shown();
    if (shown.preview_failed) {
        busy_->set_busy(false);
        status_->setText(shown.preview_problem);
        return;
    }
    if (!shown.image || shown.quick || session_->preview_busy() ||
        session_->full_preview_on_request() || (shown.preview && !shown.preview_result)) {
        busy_->set_busy(session_->preview_busy() && !session_->full_preview_on_request());
        status_->setText(tr("Waiting for a full preview."));
        return;
    }
    busy_->set_busy(true);
    status_->setText(tr("Measuring %1…").arg(session_->name()));
    if (!running_) {
        timer_.start(250);
    }
}

void QualityMonitor::measure() {
    if (!session_ || !isVisible()) {
        return;
    }
    const auto shown = session_->shown();
    if (!shown.image || shown.quick || session_->preview_busy() ||
        session_->full_preview_on_request() || (shown.preview && !shown.preview_result)) {
        schedule();
        return;
    }
    running_ = std::make_shared<std::atomic<bool>>(false);
    // If the monitor is opened during a preview, first measure the underlying document.
    const bool baseline = shown.preview_result && !reference_;
    run_in_background<QualityFigures>(
        pool_, this,
        [image = baseline ? session_->image() : shown.image, cancel = running_](const auto&) {
            return measure_quality(*image, *cancel);
        },
        [this, baseline](Outcome<QualityFigures> result) {
            if (running_->exchange(true) || !session_) {
                running_.reset();
                schedule();
                return;
            }
            running_.reset();
            if (const auto* failure = std::get_if<Failure>(&result)) {
                busy_->set_busy(false);
                status_->setText(failure_message(*failure));
                return;
            }
            current_ = std::get<QualityFigures>(result);
            if (!reference_) {
                set_reference(current_);
            }
            if (baseline) {
                schedule();
                return;
            }
            busy_->set_busy(false);
            keep_->setEnabled(!lock_->isChecked());
            display(1, current_);
            update_source();
        });
}

} // namespace starbench::app
