// SPDX-License-Identifier: GPL-3.0-or-later

#include "sky_simulator.h"

#include "background.h"
#include "frame_review_view.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "quick_preview.h"
#include "steady_text.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace starbench::app {

SkySimulation fit_sky_preview(const Image& image, const std::atomic<bool>& cancel) {
    // Limit memory and the work of each slider movement, keeping the whole field.
    constexpr std::size_t longest = 800;
    const auto stride = (std::max(image.width(), image.height()) + longest - 1) / longest;
    const auto axis = [stride](std::size_t length) {
        std::vector<std::size_t> starts;
        for (std::size_t i = 0; i < length; i += stride) {
            starts.push_back(i);
        }
        return starts;
    };
    ExecutionContext context;
    context.cancel = &cancel;
    context.thread_limit = 2;
    SkySimulation fit;
    fit.original = block_means(image, axis(image.width()), axis(image.height()), stride, context);
    fit.sky = fit.original;
    const auto* process = find_process("gradient_removal");
    auto parameters = process->default_parameters();
    parameters.set_from_text("degree", "2");
    parameters.set_from_text("result", "background");
    process->apply(fit.sky, parameters, context);
    for (std::size_t c = 0; c < fit.sky.channels(); ++c) {
        if (!std::ranges::all_of(fit.sky.plane(c),
                                 [](float value) { return std::isfinite(value); }))
            throw ProcessError("The fitted sky contains non-finite samples.");
    }
    return fit;
}

Image SkySimulation::simulate(const std::array<double, 4>& factors, bool sky_only) const {
    Image result = sky_only ? sky : original;
    if (factors == std::array<double, 4>{1, 1, 1, 1}) {
        return result;
    }
    const auto width = sky.width();
    const auto height = sky.height();
    for (std::size_t c = 0; c < sky.channels(); ++c) {
        const auto model = sky.plane(c);
        auto output = result.plane(c);
        // Orthogonal projection on the centred x and y axes. Everything else in the
        // quadratic fit is curvature (including the xy term), with zero mean.
        const double mid_x = static_cast<double>(width - 1) / 2;
        const double mid_y = static_cast<double>(height - 1) / 2;
        double mean = 0, slope_x = 0, slope_y = 0, xx = 0, yy = 0;
        for (std::size_t i = 0; i < model.size(); ++i) {
            const double x = static_cast<double>(i % width) - mid_x;
            const double y = static_cast<double>(i / width) - mid_y;
            mean += model[i];
            slope_x += x * model[i];
            slope_y += y * model[i];
            xx += x * x;
            yy += y * y;
        }
        mean /= static_cast<double>(model.size());
        slope_x = xx > 0 ? slope_x / xx : 0;
        slope_y = yy > 0 ? slope_y / yy : 0;
        for (std::size_t i = 0; i < output.size(); ++i) {
            const double x = (static_cast<double>(i % width) - mid_x) * slope_x;
            const double y = (static_cast<double>(i / width) - mid_y) * slope_y;
            const double curve = model[i] - mean - x - y;
            const double value = output[i] + (factors[0] - 1) * x + (factors[1] - 1) * y +
                                 (factors[2] - 1) * curve + (factors[3] - 1) * mean;
            constexpr auto limit = std::numeric_limits<float>::max();
            constexpr auto infinity = std::numeric_limits<float>::infinity();
            output[i] = value > limit    ? infinity
                        : value < -limit ? -infinity
                                         : static_cast<float>(value);
        }
    }
    return result;
}

SkySimulator::SkySimulator(MainWindow& owner, QThreadPool& pool)
    : cancel_(std::make_shared<std::atomic<bool>>(false)) {
    setWindowTitle(tr("Light Pollution Simulator"));
    auto* layout = new QVBoxLayout(this);
    auto* note = new QLabel(tr("Explore a fitted background. It can include real nebulosity or "
                               "vignetting. The simulation changes brightness only, without "
                               "simulating noise."),
                            this);
    note->setWordWrap(true);
    layout->addWidget(note);
    view_ = new FrameReviewView(this);
    layout->addWidget(view_, 1);
    auto* controls = new QGridLayout;
    layout->addLayout(controls);
    const std::array labels{tr("Horizontal slope"), tr("Vertical slope"), tr("Curvature"),
                            tr("Mean sky")};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto row = static_cast<int>(i);
        controls->addWidget(new QLabel(labels[i], this), row, 0);
        auto* slider = new QSlider(Qt::Horizontal, this);
        sliders_[i] = slider;
        slider->setRange(0, 200);
        slider->setValue(100);
        controls->addWidget(slider, row, 1);
        auto* value = new SteadyText(tr("100 %"), this);
        value->setMinimumWidth(fontMetrics().horizontalAdvance(tr("200 %")));
        controls->addWidget(value, row, 2);
        connect(slider, &QSlider::valueChanged, this, [this, value](int n) {
            value->setText(tr("%1 %").arg(n));
            refresh();
        });
    }
    sky_only_ = new QCheckBox(tr("Show fitted sky only"), this);
    connect(sky_only_, &QCheckBox::toggled, this, &SkySimulator::refresh);
    auto* reset = new QPushButton(tr("Reset"), this);
    connect(reset, &QPushButton::clicked, this, [this] {
        for (auto* slider : sliders_) {
            slider->setValue(100);
        }
        sky_only_->setChecked(false);
    });
    auto* read = new QPushButton(tr("Measure active image"), this);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    row->addWidget(sky_only_);
    row->addStretch();
    row->addWidget(reset);
    row->addWidget(read);
    status_ = new SteadyText(this);
    status_->set_least_lines(2);
    layout->addWidget(status_);
    connect(read, &QPushButton::clicked, this, [this, &owner, &pool, read] {
        auto* window = owner.active_image_window();
        fit_.reset();
        view_->clear();
        if (!window || !window->session().image()) {
            status_->setText(tr("Open a linear image and measure its background."));
            return;
        }
        read->setEnabled(false);
        transfers_ = window->view().document_display_stretch().transfers;
        const auto name = window->session().name();
        status_->setText(tr("Measuring %1…").arg(name));
        run_in_background<std::shared_ptr<SkySimulation>>(
            pool, this,
            [image = window->session().image(), cancel = cancel_](const auto&) {
                return std::make_shared<SkySimulation>(fit_sky_preview(*image, *cancel));
            },
            [this, read, name](Outcome<std::shared_ptr<SkySimulation>> result) {
                read->setEnabled(true);
                if (const auto* failure = std::get_if<Failure>(&result)) {
                    status_->setText(failure_message(*failure));
                    return;
                }
                fit_ = std::get<std::shared_ptr<SkySimulation>>(result);
                status_->setText(
                    tr("Preview of %1 at measurement time. Measure again after edits.").arg(name));
                refresh();
                view_->zoom_to_fit();
            });
    });
    read->click();
}

SkySimulator::~SkySimulator() { cancel_->store(true); }

void SkySimulator::refresh() {
    if (!fit_) {
        return;
    }
    std::array<double, 4> factors{};
    for (std::size_t i = 0; i < sliders_.size(); ++i) {
        factors[i] = sliders_[i]->value() / 100.0;
    }
    ReviewPicture picture;
    picture.full = std::make_shared<Image>(fit_->simulate(factors, sky_only_->isChecked()));
    picture.width = picture.full->width();
    picture.height = picture.full->height();
    picture.transfers = transfers_;
    view_->set_picture(std::move(picture));
}

} // namespace starbench::app
