// SPDX-License-Identifier: GPL-3.0-or-later

#include "faint_star_panel.h"

#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/faint_stars.h>

#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <any>
#include <array>
#include <memory>
#include <optional>
#include <utility>

namespace starbench::app {
namespace {

using State = FaintStar::State;
using Findings = std::shared_ptr<const FaintStarFindings>;

void exclude(FaintStarEdits& edits, const FaintStar& star) {
    auto& edit = edits[star.index];
    edit = edit == FaintStarEdit::add || edit == FaintStarEdit::exclude_added
               ? FaintStarEdit::exclude_added
               : FaintStarEdit::exclude;
}

} // namespace

class FaintStarOverlay : public QWidget {
  public:
    FaintStarOverlay(ImageView& view, ParameterForm& form, SteadyText& report,
                     ImageSession& session)
        : QWidget(&view), view_(view), form_(form), report_(report) {
        setObjectName(QStringLiteral("faintStarOverlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view.rect());
        setMouseTracking(true);
        view.installEventFilter(this);
        const auto invalidate = [this] {
            if (pending_) {
                pending_.reset();
                display({}, freehand_);
            }
        };
        connect(&session, &ImageSession::active_layer_changed, this, invalidate);
        connect(&session, &ImageSession::history_changed, this, invalidate);
        connect(&session, &ImageSession::preview_failed, this, invalidate);
        connect(&view, &ImageView::view_changed, this, [this] {
            stroke_.clear();
            update();
        });
    }

    [[nodiscard]] bool has_marks() const { return findings_ != nullptr; }

    void display(Findings findings, bool freehand) {
        // The form changes before the previous findings are invalidated. Keep
        // locally edited marks while a matching set of edits is being rendered.
        const bool same_edits = pending_ && *pending_ == form_.parameters();
        if (same_edits && (!findings || findings->edits != findings_->edits)) {
            findings = findings_;
        } else {
            pending_.reset();
        }
        if ((!same_edits && findings != findings_) || freehand != freehand_) {
            stroke_.clear();
        }
        freehand_ = freehand;
        findings_ = std::move(findings);
        // Keep clicks off the image's drawing tools until the new preview arrives.
        setCursor(findings_ ? Qt::CrossCursor : Qt::BusyCursor);
        show();
        update();
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view_ && event->type() == QEvent::Resize) {
            setGeometry(view_.rect());
        }
        return false;
    }

    void contextMenuEvent(QContextMenuEvent* event) override { event->accept(); }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton && event->button() != Qt::RightButton) {
            event->ignore();
            return;
        }
        event->accept();
        if (!findings_) {
            return;
        }
        stroke_.clear();
        if (event->button() == Qt::RightButton) {
            if (pending_) {
                report_.setText(FaintStarPanel::tr("Star marks need a full preview."));
            } else if (const auto* star = nearest(event->position(), false)) {
                report_.setText(FaintStarPanel::tr("Peak above sky %1 · model gain %2×\n"
                                                   "FWHM ≈ %3 px · eccentricity ≈ %4")
                                    .arg(QString::number(star->height, 'g', 5),
                                         QString::number(star->gain, 'f', 3),
                                         QString::number(star->fwhm, 'f', 2),
                                         QString::number(star->eccentricity, 'f', 2)));
            }
        } else {
            add_ = event->modifiers().testFlag(Qt::ShiftModifier);
            stroke_ << event->position();
        }
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (stroke_.empty()) {
            event->ignore();
            return;
        }
        append(event->position());
        update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            event->setAccepted(event->button() == Qt::RightButton);
            return;
        }
        event->accept();
        if (!findings_ || stroke_.empty()) {
            return;
        }
        append(event->position());
        const auto shape = std::exchange(stroke_, {});
        update();
        auto edits = findings_->edits;
        const auto box = shape.boundingRect();
        if (add_ || std::max(box.width(), box.height()) < 4) {
            const auto* star = nearest(shape.front(), add_);
            if (!star) {
                if (add_) {
                    report_.setText(FaintStarPanel::tr(
                        "No additional compact star below the limit near this point."));
                }
                return;
            }
            if (add_) {
                edits[star->index] = FaintStarEdit::add;
            } else if (star->state == State::excluded) {
                if (edits.at(star->index) == FaintStarEdit::exclude_added) {
                    edits[star->index] = FaintStarEdit::add;
                } else {
                    edits.erase(star->index);
                }
            } else {
                exclude(edits, *star);
            }
        } else {
            for (const auto& star : findings_->stars) {
                if (star.state != State::candidate && box.contains(point(star)) &&
                    (!freehand_ || shape.containsPoint(point(star), Qt::OddEvenFill))) {
                    exclude(edits, star);
                }
            }
        }
        if (edits == findings_->edits) {
            return;
        }
        const auto text = faint_star_edits(findings_->width, findings_->height, edits);
        if (text.size() > faint_star_edit_bytes) {
            report_.setText(FaintStarPanel::tr("Too many star edits. Choose a smaller area."));
            return;
        }
        auto parameters = form_.parameters();
        parameters.set("star_edits", text);
        // Hiding or adding a source does not move any centre. Let a second click
        // work immediately, even when a large image takes seconds to recompute.
        auto next = std::make_shared<FaintStarFindings>(*findings_);
        next->edits = std::move(edits);
        const double limit = parameters.real("limit");
        for (auto& star : next->stars) {
            const auto it = next->edits.find(star.index);
            if (it != next->edits.end() && it->second != FaintStarEdit::add) {
                star.state = State::excluded;
            } else if (star.height >= limit) {
                star.state = State::above_limit;
            } else if (it != next->edits.end()) {
                star.state = State::added;
            } else if (star.state == State::excluded) {
                star.state = State::lifted;
            }
        }
        findings_ = std::move(next);
        pending_ = parameters;
        form_.set_parameters(parameters);
    }

    void paintEvent(QPaintEvent*) override {
        if (!findings_) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const std::array colours{channel_colour(1), hue_swatch_colour(55.0, 0.9), channel_colour(0),
                                 channel_colour(2)};
        const auto dark = level_swatch_colour(0);
        const double r = mark_radius();
        const QRectF room = QRectF(rect()).adjusted(-r, -r, r, r);
        for (const auto& star : findings_->stars) {
            if (star.state == State::candidate) {
                continue;
            }
            const auto p = point(star);
            if (!room.contains(p)) {
                continue;
            }
            const auto draw = [&](const QPen& pen) {
                painter.setPen(pen);
                painter.drawEllipse(p, r, r);
                if (star.state == State::added || star.state == State::excluded) {
                    painter.drawLine(p - QPointF(3, 0), p + QPointF(3, 0));
                }
                if (star.state == State::added) {
                    painter.drawLine(p - QPointF(0, 3), p + QPointF(0, 3));
                }
            };
            const auto style = star.state == State::above_limit ? Qt::DashLine : Qt::SolidLine;
            draw(QPen(dark, 3.0, style));
            draw(QPen(colours.at(static_cast<std::size_t>(star.state)), 1.5, style));
        }
        if (stroke_.size() > 1 && !add_) {
            painter.setPen(QPen(channel_colour(0), 1.5, Qt::DashLine));
            if (freehand_) {
                painter.drawPolygon(stroke_);
            } else {
                painter.drawRect(stroke_.boundingRect());
            }
        }
    }

  private:
    void append(QPointF p) {
        if (!freehand_ && stroke_.size() > 1) {
            stroke_.removeLast();
        }
        stroke_ << p;
    }

    QPointF point(const FaintStar& star) const {
        return view_.widget_point_of({static_cast<double>(star.index % findings_->width) + 0.5,
                                      static_cast<double>(star.index / findings_->width) + 0.5});
    }

    double mark_radius() const {
        return std::max(4.0,
                        QLineF(view_.widget_point_of({}), view_.widget_point_of({5, 0})).length());
    }

    const FaintStar* nearest(QPointF p, bool candidate) const {
        if (!view_.image_pixel_at(p)) {
            return nullptr;
        }
        const FaintStar* picked = nullptr;
        double best = mark_radius() + 2;
        for (const auto& star : findings_->stars) {
            if ((star.state == State::candidate) != candidate) {
                continue;
            }
            const double distance = QLineF(point(star), p).length();
            if (distance < best) {
                picked = &star;
                best = distance;
            }
        }
        return picked;
    }

    ImageView& view_;
    ParameterForm& form_;
    SteadyText& report_;
    Findings findings_;
    std::optional<ParameterSet> pending_;
    QPolygonF stroke_;
    bool add_ = false;
    bool freehand_ = false;
};

FaintStarPanel::FaintStarPanel(ProcessWindow& window) : QWidget(&window), window_(window) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    show_ = new QCheckBox(tr("Mark stars"), this);
    show_->setObjectName(QStringLiteral("markFaintStars"));
    show_->setToolTip(tr("Show stars on the preview of one layer. Green circles mark lifted "
                         "stars, dashed yellow circles stars at or above the limit, red minus "
                         "signs protected stars and blue plus signs manual additions."));
    row->addWidget(show_);
    mode_ = new QComboBox(this);
    mode_->setObjectName(QStringLiteral("starProtectionShape"));
    mode_->addItems({tr("Rectangle"), tr("Freehand")});
    mode_->setToolTip(tr("Drag around stars to protect them together."));
    row->addWidget(mode_);
    row->addStretch();
    clear_ = new QPushButton(tr("Clear edits"), this);
    clear_->setObjectName(QStringLiteral("clearStarEdits"));
    clear_->setToolTip(tr("Restore automatic detection and remove all manual star edits."));
    row->addWidget(clear_);
    report_ = new SteadyText(this);
    report_->setObjectName(QStringLiteral("faintStarReport"));
    report_->set_least_lines(2);
    layout->addWidget(report_);
    connect(clear_, &QPushButton::clicked, this, [this] {
        auto parameters = window_.form().parameters();
        parameters.set("star_edits", std::string());
        window_.form().set_parameters(parameters);
    });
    connect(show_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !window_.preview_on()) {
            window_.set_preview(true);
        }
        refresh();
    });
    connect(mode_, &QComboBox::currentIndexChanged, this, &FaintStarPanel::refresh);
}

FaintStarPanel::~FaintStarPanel() { delete overlay_.data(); }

void FaintStarPanel::update_state() {
    auto* session = window_.target();
    if (session != watched_) {
        if (watched_) {
            disconnect(watched_, nullptr, this, nullptr);
        }
        watched_ = session;
        if (session) {
            connect(session, &ImageSession::shown_changed, this, &FaintStarPanel::refresh);
            connect(session, &ImageSession::preview_owner_changed, this, &FaintStarPanel::refresh);
            connect(session, &ImageSession::preview_busy_changed, this, &FaintStarPanel::refresh);
        }
    }
    show_->setEnabled(session && !window_.adjustment_layer() && !window_.all_layers());
    clear_->setEnabled(!window_.form().parameters().text("star_edits").empty());
    if (!window_.preview_on() || !show_->isEnabled()) {
        show_->setChecked(false);
    }
    refresh();
}

void FaintStarPanel::refresh() {
    auto* session = watched_.data();
    Findings findings;
    ImageView* view = nullptr;
    if (session && isVisible() && show_->isChecked() && session->preview_owner() == &window_) {
        if (auto* image = qobject_cast<ImageWindow*>(session->parent())) {
            view = &image->view();
        }
        if (const auto* result = std::any_cast<Findings>(&session->preview_findings())) {
            findings = *result;
        }
    }
    if (overlay_ && overlay_->parentWidget() != view) {
        delete overlay_.data();
    }
    if (view && !overlay_) {
        overlay_ = new FaintStarOverlay(*view, window_.form(), *report_, *session);
    }
    mode_->setEnabled(view != nullptr);
    if (overlay_) {
        overlay_->display(findings, mode_->currentIndex() == 1);
    }
    if (overlay_ && overlay_->has_marks()) {
        report_->setText(tr("Click to protect or restore. Drag to protect a group. "
                            "Shift-click to add a faint star. Right-click for measurements."));
    } else if (show_->isChecked()) {
        report_->setText(tr("Star marks need a full preview."));
    } else {
        report_->setText(clear_->isEnabled() ? tr("Manual star edits are active.") : QString());
    }
}

void FaintStarPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    update_state();
}

void FaintStarPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    refresh();
}

} // namespace starbench::app
