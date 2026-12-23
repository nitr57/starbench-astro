// SPDX-License-Identifier: GPL-3.0-or-later

#include "gradient_grid.h"

#include "background.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_input.h"
#include "parameter_form.h"
#include "process_window.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <any>
#include <array>
#include <optional>
#include <utility>
#include <variant>

namespace starbench::app {

class GradientOverlay : public QWidget {
  public:
    GradientOverlay(ImageView& view, ParameterForm& form)
        : QWidget(&view), view_(view), form_(form) {
        setObjectName(QStringLiteral("gradientOverlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(view.rect());
        view.installEventFilter(this);
        connect(&view, &ImageView::view_changed, this, qOverload<>(&QWidget::update));
    }

    void display(std::shared_ptr<const GradientRemovalFindings> fit, std::size_t channel,
                 bool editing) {
        if (fit_ != fit || !editing) {
            stroke_.clear();
        }
        setAttribute(Qt::WA_TransparentForMouseEvents, !editing);
        if (editing) {
            setCursor(Qt::CrossCursor);
        } else {
            unsetCursor();
        }
        fit_ = std::move(fit);
        channel_ = channel;
        setVisible(fit_ != nullptr);
        update();
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view_ && event->type() == QEvent::Resize) {
            setGeometry(view_.rect());
        }
        return false;
    }

    void mousePressEvent(QMouseEvent* event) override {
        const auto cell = cell_at(event->position());
        if (!cell || event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        stroke_ = fit_->excluded;
        previous_ = *cell;
        exclude_ = !stroke_[index(*cell)];
        mark(*cell);
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (stroke_.empty()) {
            event->ignore();
            return;
        }
        if (const auto cell = cell_at(event->position())) {
            mark(*cell);
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (stroke_.empty() || event->button() != Qt::LeftButton) {
            event->ignore();
            return;
        }
        if (const auto cell = cell_at(event->position())) {
            mark(*cell);
        }
        auto parameters = form_.parameters();
        parameters.set("excluded_cells", gradient_exclusions(fit_->x_edges.size() - 1,
                                                             fit_->y_edges.size() - 1, stroke_));
        stroke_.clear();
        event->accept();
        // One new fit for the entire stroke.
        form_.set_parameters(parameters);
    }

    void paintEvent(QPaintEvent*) override {
        if (!fit_) {
            return;
        }
        QPainter painter(this);
        const auto& xs = fit_->x_edges;
        const auto& ys = fit_->y_edges;
        const auto& cells = fit_->samples[channel_].cells;
        const std::array colours{channel_colour(1), channel_colour(0), hue_swatch_colour(32.0, 0.9),
                                 level_swatch_colour(0.9)};
        for (std::size_t y = 0; y + 1 < ys.size(); ++y) {
            for (std::size_t x = 0; x + 1 < xs.size(); ++x) {
                const auto point = [&](std::size_t i, std::size_t j) {
                    return view_.widget_point_of(
                        {static_cast<double>(xs[i]), static_cast<double>(ys[j])});
                };
                const QRectF cell(point(x, y), point(x + 1, y + 1));
                if (!cell.intersects(rect())) {
                    continue;
                }
                const auto i = y * (xs.size() - 1) + x;
                auto status = cells[i];
                if (!stroke_.empty() && stroke_[i] != fit_->excluded[i]) {
                    status = stroke_[i] ? GradientCell::excluded : GradientCell::missing;
                }
                QColor colour = colours[static_cast<std::size_t>(status)];
                painter.setPen(colour);
                colour.setAlpha(status == GradientCell::sky ? 14 : 60);
                painter.fillRect(cell, colour);
                painter.drawRect(cell.adjusted(0.5, 0.5, -0.5, -0.5));
                if (std::min(cell.width(), cell.height()) >= 7) {
                    const QPointF d(2, 2);
                    const QPointF r(2, -2);
                    const auto p = cell.center();
                    if (status == GradientCell::sky) {
                        painter.drawEllipse(p, 1.5, 1.5);
                    } else if (status == GradientCell::excluded) {
                        painter.drawLine(p - QPointF(2, 0), p + QPointF(2, 0));
                    } else if (status == GradientCell::rejected) {
                        painter.drawLine(p - d, p + d);
                        painter.drawLine(p - r, p + r);
                    }
                }
            }
        }
    }

  private:
    std::optional<QPoint> cell_at(QPointF position) const {
        const auto pixel = view_.image_pixel_at(position);
        if (!fit_ || !pixel || static_cast<std::size_t>(pixel->x()) >= fit_->x_edges.back() ||
            static_cast<std::size_t>(pixel->y()) >= fit_->y_edges.back()) {
            return std::nullopt;
        }
        const auto locate = [](const auto& edges, int coordinate) {
            const auto upper =
                std::upper_bound(edges.begin(), edges.end(), static_cast<std::size_t>(coordinate));
            return static_cast<int>(upper - edges.begin()) - 1;
        };
        return QPoint(locate(fit_->x_edges, pixel->x()), locate(fit_->y_edges, pixel->y()));
    }

    std::size_t index(QPoint cell) const {
        return static_cast<std::size_t>(cell.y()) * (fit_->x_edges.size() - 1) +
               static_cast<std::size_t>(cell.x());
    }

    void mark(QPoint cell) {
        const QPoint delta = cell - previous_;
        const int steps = std::max({1, std::abs(delta.x()), std::abs(delta.y())});
        for (int i = 1; i <= steps; ++i) {
            stroke_[index(previous_ + (delta * i) / steps)] = exclude_;
        }
        previous_ = cell;
        update();
    }

    ImageView& view_;
    ParameterForm& form_;
    std::vector<char> stroke_;
    QPoint previous_;
    bool exclude_ = false;
    std::shared_ptr<const GradientRemovalFindings> fit_;
    std::size_t channel_ = 0;
};

GradientGrid::GradientGrid(ProcessWindow& window) : QWidget(&window), window_(window) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    show_ = new QCheckBox(tr("Sampling grid"), this);
    show_->setObjectName(QStringLiteral("samplingGrid"));
    show_->setToolTip(tr("Show the grid of the full preview or of the adjustment layer. Green "
                         "circles mark sky, red crosses "
                         "automatic rejection or reduced weight, orange dashes exclusions "
                         "and grey cells insufficient data."));
    row->addWidget(show_);
    channel_ = new QComboBox(this);
    channel_->addItems({tr("Red"), tr("Green"), tr("Blue")});
    channel_->setToolTip(tr("Channel of the sampling grid"));
    row->addWidget(channel_);
    row->addStretch();
    edit_ = new QCheckBox(tr("Edit cells"), this);
    edit_->setObjectName(QStringLiteral("editSamplingCells"));
    edit_->setToolTip(tr("Click or drag on the image to exclude cells in every channel. Start "
                         "on a manually excluded cell to restore automatic sampling."));
    row->addWidget(edit_);
    clear_ = new QPushButton(tr("Clear exclusions"), this);
    clear_->setObjectName(QStringLiteral("clearSamplingCells"));
    clear_->setToolTip(tr("Remove manual exclusions and keep the selection."));
    row->addWidget(clear_);
    connect(edit_, &QCheckBox::toggled, this, &GradientGrid::refresh);
    connect(clear_, &QPushButton::clicked, this, [this] {
        auto parameters = window_.form().parameters();
        parameters.set("excluded_cells", std::string());
        window_.form().set_parameters(parameters);
    });
    report_ = new SteadyText(this);
    report_->setObjectName(QStringLiteral("samplingReport"));
    report_->set_least_lines(2);
    layout->addWidget(report_);
    connect(show_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !window_.adjustment_layer() && !window_.preview_on()) {
            window_.set_preview(true);
        }
        refresh();
    });
    connect(channel_, &QComboBox::currentIndexChanged, this, &GradientGrid::refresh);
}

GradientGrid::~GradientGrid() {
    drop_layer_fit();
    delete overlay_.data();
}

void GradientGrid::update_state() {
    auto* session = window_.target();
    if (session != watched_) {
        edit_->setChecked(false);
        if (watched_) {
            disconnect(watched_, nullptr, this, nullptr);
        }
        watched_ = session;
        if (session) {
            connect(session, &ImageSession::shown_changed, this, &GradientGrid::refresh);
            connect(session, &ImageSession::preview_owner_changed, this, &GradientGrid::refresh);
            connect(session, &ImageSession::full_preview_waits_changed, this,
                    &GradientGrid::refresh);
        }
    }
    show_->setEnabled(session != nullptr);
    clear_->setEnabled(!window_.form().parameters().text("excluded_cells").empty());
    if (!window_.adjustment_layer() && !window_.preview_on()) {
        show_->setChecked(false);
    }
    refresh();
}

void GradientGrid::drop_layer_fit() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
    layer_fit_.reset();
    layer_problem_.clear();
    fitted_input_.reset();
    fitted_parameters_.reset();
}

void GradientGrid::follow_layer() {
    const LayerInput* input = window_.layer_input();
    const auto image = input != nullptr && !input->fetching() ? input->image() : nullptr;
    if (!image) {
        drop_layer_fit();
        layer_problem_ = input != nullptr ? input->missing() : QString();
        return;
    }
    const ParameterSet parameters = window_.form().parameters();
    if (fitted_parameters_ && *fitted_parameters_ == parameters && fitted_input_.lock() == image) {
        return;
    }
    drop_layer_fit();
    fitted_input_ = image;
    fitted_parameters_ = parameters;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    run_in_background<Fit>(
        *QThreadPool::globalInstance(), this,
        [&process = window_.process(), parameters, image,
         cancel = cancel_](const std::function<void(double)>& /*progress*/) {
            // As the render runs the process of the layer.
            Fit fit;
            ExecutionContext context;
            context.cancel = cancel.get();
            context.composite = true;
            context.findings = [&fit](const std::any& found) {
                if (const auto* given = std::any_cast<Fit>(&found)) {
                    fit = *given;
                }
            };
            Image work = *image;
            process.apply(work, parameters, context);
            return fit;
        },
        [this, cancel = cancel_](Outcome<Fit> outcome) {
            if (cancel != cancel_) {
                // Another fit has taken its place, or none is needed.
                return;
            }
            cancel_.reset();
            if (const auto* fit = std::get_if<Fit>(&outcome)) {
                layer_fit_ = *fit;
            } else {
                layer_problem_ = failure_message(std::get<Failure>(outcome));
            }
            refresh();
        });
}

void GradientGrid::refresh() {
    auto* session = watched_.data();
    const bool bound = window_.adjustment_layer().has_value();
    const bool rgb = session && (bound || !session->document().mask_selected()) &&
                     session->document().channels() == 3;
    channel_->setVisible(rgb);
    channel_->setEnabled(show_->isChecked());
    const auto channel = rgb ? static_cast<std::size_t>(channel_->currentIndex()) : 0;
    Fit fit;
    ImageView* view = nullptr;
    const bool wanted = session && isVisible() && show_->isChecked();
    // The preview of another window may show another picture, of another size.
    if (wanted &&
        (session->preview_owner() == &window_ || (bound && session->preview_owner() == nullptr))) {
        if (auto* image = qobject_cast<ImageWindow*>(session->parent())) {
            view = &image->view();
        }
        if (bound) {
            follow_layer();
            fit = layer_fit_;
        } else if (const auto* result = std::any_cast<Fit>(&session->preview_findings())) {
            fit = *result;
        }
        if (fit && channel >= fit->samples.size()) {
            fit.reset();
        }
    }
    if (!wanted || !bound) {
        drop_layer_fit();
    }
    if (overlay_ && overlay_->parentWidget() != view) {
        delete overlay_.data();
    }
    if (view && !overlay_) {
        overlay_ = new GradientOverlay(*view, window_.form());
    }
    if (!show_->isChecked() || !view) {
        edit_->setChecked(false);
    }
    edit_->setEnabled(show_->isChecked() && view);
    if (overlay_) {
        overlay_->display(fit, channel, edit_->isChecked());
    }
    QString text;
    if (fit) {
        const auto& sample = fit->samples[channel];
        text = tr("%1 of %2 sampling cells used").arg(sample.used).arg(sample.cells.size());
        if (sample.used) {
            text += tr(" · median absolute residual %1")
                        .arg(QString::number(sample.median_absolute_residual, 'g', 3));
        }
        const QString warning = advice(sample, fit->flexible);
        if (!warning.isEmpty()) {
            text += QLatin1Char('\n') + warning;
        }
    } else if (bound && wanted) {
        text = !view ? tr("The sampling grid waits while another window shows its "
                          "preview.")
               : !layer_problem_.isEmpty() ? layer_problem_
                                           : tr("Computing the sampling grid...");
    } else if (show_->isChecked()) {
        text = tr("The sampling grid needs a full preview.");
    }
    report_->setText(text);
}

QString GradientGrid::advice(const GradientSamples& sample, bool flexible) {
    if (sample.poor_coverage) {
        return tr("Large gaps in the grid. Include more sky around the object.");
    }
    if (sample.large_residual) {
        return flexible ? tr("Large residuals. Check the sky cells before reducing stiffness.")
                        : tr("Large residuals. Check the sky cells, then try Flexible surface.");
    }
    return {};
}

void GradientGrid::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    update_state();
}

void GradientGrid::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    refresh();
}

} // namespace starbench::app
