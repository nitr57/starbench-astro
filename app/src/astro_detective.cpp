// SPDX-License-Identifier: GPL-3.0-or-later

#include "astro_detective.h"

#include "background.h"
#include "frame_review_view.h"
#include "image_session.h"
#include "image_window.h"
#include "live_comparison.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/colour_filter_array.h>
#include <starbench/world_coordinates.h>

#include <QAbstractTableModel>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace starbench::app {

class AstroDetective::Table : public QAbstractTableModel {
  public:
    explicit Table(AstroDetective& owner) : QAbstractTableModel(&owner), owner_(owner) {}

    void set_result(std::shared_ptr<DetectiveResult> result) {
        beginResetModel();
        owner_.result_ = std::move(result);
        endResetModel();
    }

    int rowCount(const QModelIndex& parent) const override {
        return !parent.isValid() && owner_.result_
                   ? static_cast<int>(owner_.result_->candidates.size())
                   : 0;
    }
    int columnCount(const QModelIndex& parent) const override { return parent.isValid() ? 0 : 5; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role == Qt::DisplayRole && orientation == Qt::Horizontal) {
            const QStringList columns{AstroDetective::tr("Change"), AstroDetective::tr("X"),
                                      AstroDetective::tr("Y"), AstroDetective::tr("Score"),
                                      AstroDetective::tr("Signal")};
            return columns.value(section);
        }
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount({})) {
            return {};
        }
        if (role == Qt::TextAlignmentRole && index.column() != 0) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
        if (role != Qt::DisplayRole) {
            return {};
        }
        const auto& candidate = owner_.result_->candidates[static_cast<std::size_t>(index.row())];
        switch (index.column()) {
        case 0:
            return candidate.change > 0 ? AstroDetective::tr("Brighter")
                                        : AstroDetective::tr("Fainter");
        case 1:
            return QString::number(candidate.x, 'f', 2);
        case 2:
            return QString::number(candidate.y, 'f', 2);
        case 3:
            return QString::number(candidate.significance, 'f', 1);
        default:
            return QString::number(candidate.change, 'g', 4);
        }
    }

  private:
    AstroDetective& owner_;
};

class AstroDetective::View : public FrameReviewView {
  public:
    explicit View(AstroDetective& owner) : FrameReviewView(&owner), owner_(owner) {}

    void pick(int row) {
        selected_ = row;
        if (row >= 0 && owner_.result_) {
            const auto& c = owner_.result_->candidates[static_cast<std::size_t>(row)];
            if (scale() < 1.0) {
                zoom_actual_pixels();
            }
            pan((centre() - QPointF(c.x, c.y)) * scale());
        }
        update();
    }

  protected:
    void paintEvent(QPaintEvent* event) override {
        FrameReviewView::paintEvent(event);
        if (!owner_.result_) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF middle(width() / 2.0, height() / 2.0);
        const double factor = scale() / devicePixelRatioF();
        const double radius = std::max(7.0, owner_.result_->fwhm * factor * 1.5);
        int row = 0;
        for (const auto& candidate : owner_.result_->candidates) {
            const QPointF p = middle + (QPointF(candidate.x, candidate.y) - centre()) * factor;
            painter.setPen(QPen(workspace_colour(), 3));
            painter.drawEllipse(p, radius, radius);
            painter.setPen(QPen(workspace_accent_colour(), 1));
            painter.drawEllipse(p, radius, radius);
            if (row == selected_) {
                painter.drawEllipse(p, radius + 3, radius + 3);
            }
            ++row;
        }
    }

  private:
    AstroDetective& owner_;
    int selected_ = -1;
};

AstroDetective::AstroDetective(QThreadPool& pool, Publish publish)
    : pool_(pool), publish_(std::move(publish)) {
    setObjectName(QStringLiteral("astro_detective"));
    setWindowTitle(tr("Astro Detective"));
    auto* layout = new QVBoxLayout(this);
    auto* note = new QLabel(tr("Use two linear images of one field in the same passband. "
                               "Candidates are provisional. Check both images for artefacts."),
                            this);
    note->setWordWrap(true);
    layout->addWidget(note);
    inputs_ = new ImagePair(tr("Reference"), tr("Comparison"), this);
    layout->addWidget(inputs_);

    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    auto* label = new QLabel(tr("Minimum score"), this);
    threshold_ = new DecimalSpinBox(this);
    threshold_->setDecimals(1);
    threshold_->setRange(2.0, 20.0);
    threshold_->setSingleStep(0.5);
    threshold_->setValue(5.0);
    threshold_->setToolTip(tr("The absolute mean change in the star core divided by the "
                              "estimated scatter. Higher scores reject more noise."));
    label->setBuddy(threshold_);
    row->addWidget(label);
    row->addWidget(threshold_);
    search_ = new QPushButton(this);
    search_->setObjectName(QStringLiteral("search"));
    search_->setText(tr("Cancel"));
    const int cancel_width = search_->sizeHint().width();
    search_->setText(tr("Search"));
    search_->setMinimumWidth(std::max(cancel_width, search_->sizeHint().width()));
    row->addWidget(search_);
    row->addStretch();
    fit_ = new QPushButton(tr("Fit"), this);
    row->addWidget(fit_);
    open_ = new QPushButton(tr("Open Difference"), this);
    open_->setObjectName(QStringLiteral("open_difference"));
    open_->setToolTip(tr("Opens the signed luminance difference on the reference grid without "
                         "the marks or the preview stretch."));
    row->addWidget(open_);

    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    view_ = new View(*this);
    view_->setObjectName(QStringLiteral("difference"));
    view_->setToolTip(tr("Comparison minus reference after alignment, level and star width "
                         "matching. The wheel zooms and dragging pans."));
    split->addWidget(view_);
    model_ = new Table(*this);
    table_ = new QTableView(this);
    table_->setObjectName(QStringLiteral("candidates"));
    table_->setModel(model_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setFont(fixed_width_font(font()));
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->setToolTip(tr("Select a candidate to centre it. Positions are in reference pixels, "
                          "with the first pixel centred at (0.5, 0.5). Signal is the mean "
                          "change in the core above the local sky."));
    split->addWidget(table_);
    split->setSizes({530, 410});
    auto* key = new QLabel(tr("Mid-grey means no change. Brighter and darker spots show "
                              "increases and decreases in the comparison."),
                           this);
    key->setWordWrap(true);
    layout->addWidget(key);
    state_ = new SteadyText(this);
    state_->set_least_lines(2);
    layout->addWidget(state_);

    connect(inputs_, &ImagePair::changed, this, &AstroDetective::inputs_changed);
    connect(threshold_, &QDoubleSpinBox::valueChanged, this, &AstroDetective::clear);
    connect(search_, &QPushButton::clicked, this, [this] {
        if (running()) {
            stop();
        } else {
            start();
        }
    });
    connect(fit_, &QPushButton::clicked, view_, &View::zoom_to_fit);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current) { view_->pick(current.row()); });
    connect(open_, &QPushButton::clicked, this, [this] {
        if (!publish_ || !result_ || opening_ || !inputs_->left())
            return;
        opening_ = true;
        update_actions();
        using Copy = std::shared_ptr<Image>;
        run_in_background<Copy>(
            pool_, this,
            [source = result_](const auto&) { return std::make_shared<Image>(source->difference); },
            [this, source = result_](Outcome<Copy> outcome) {
                opening_ = false;
                update_actions();
                if (result_ != source || !inputs_->left())
                    return;
                if (auto* problem = std::get_if<Failure>(&outcome)) {
                    state_->setText(failure_message(*problem));
                    return;
                }
                // A plate solve or undo can change the reference header without replacing pixels.
                auto image = std::get<Copy>(outcome);
                const auto& header = inputs_->left()->session().document().metadata();
                for (const auto& keyword : header.keywords) {
                    if (is_world_coordinate_keyword(keyword.name))
                        image->metadata().keywords.push_back(keyword);
                }
                publish_(std::move(image), tr("Difference"));
            });
    });
    clear();
}

AstroDetective::~AstroDetective() { stop(); }

void AstroDetective::set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active) {
    inputs_->set_windows(windows, active);
}

void AstroDetective::inputs_changed() {
    const auto image = [](ImageWindow* window) {
        return window ? window->session().image() : std::shared_ptr<const Image>{};
    };
    const auto a = image(inputs_->left());
    const auto b = image(inputs_->right());
    if (!a || !b || a != reference_.lock() || b != comparison_.lock()) {
        reference_ = a;
        comparison_ = b;
        clear();
    }
}

void AstroDetective::update_actions() {
    inputs_->setEnabled(!running());
    threshold_->setEnabled(!running());
    search_->setText(running() ? tr("Cancel") : tr("Search"));
    search_->setEnabled(running() ? !cancel_->load()
                                  : !reference_.expired() && !comparison_.expired());
    view_->setEnabled(result_ != nullptr);
    fit_->setEnabled(result_ != nullptr);
    open_->setEnabled(result_ && publish_ && !opening_);
}

void AstroDetective::clear() {
    stop();
    model_->set_result(nullptr);
    view_->pick(-1);
    view_->clear();
    state_->setText(reference_.expired() || comparison_.expired()
                        ? tr("Open two images to search for changes.")
                        : tr("Search compares the current composites, excluding previews."));
    update_actions();
}

void AstroDetective::stop() {
    if (cancel_) {
        cancel_->store(true);
        search_->setEnabled(false);
    }
}

void AstroDetective::start() {
    const auto a = reference_.lock();
    const auto b = comparison_.lock();
    if (!a || !b || !inputs_->left() || !inputs_->right()) {
        return;
    }
    clear();
    for (auto* window : {inputs_->left(), inputs_->right()}) {
        const auto& doc = window->session().document();
        const auto cfa = read_cfa_pattern(doc.metadata(), doc.channels(), doc.height());
        if (cfa.pattern || cfa.unrecognised) {
            state_->setText(tr("Debayer colour images before searching for changes."));
            return;
        }
    }
    const double threshold = threshold_->value();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    update_actions();
    state_->setText(tr("Searching…"));
    using Result = std::shared_ptr<DetectiveResult>;
    run_in_background<Result>(
        pool_, this,
        [a, b, cancel = cancel_, threshold](const auto& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            return std::make_shared<DetectiveResult>(detect_changes(*a, *b, threshold, context));
        },
        [this](Outcome<Result> outcome) {
            const auto stopped = std::exchange(cancel_, nullptr)->load();
            if (stopped) {
                state_->setText(tr("Search cancelled."));
            } else if (auto* problem = std::get_if<Failure>(&outcome)) {
                state_->setText(failure_message(*problem));
            } else {
                show_result(std::get<Result>(outcome));
            }
            update_actions();
        },
        [this](double fraction) {
            if (running() && !cancel_->load()) {
                state_->setText(tr("Searching… %1 %").arg(qRound(fraction * 100)));
            }
        });
}

void AstroDetective::show_result(std::shared_ptr<DetectiveResult> result) {
    if (!inputs_->left() || !inputs_->right()) {
        return;
    }
    auto& diff = result->difference;
    // A symmetric transfer centres zero on mid-grey. A noiseless pair still has a useful
    // display range for a source that changed.
    double range = result->noise * 8;
    if (range == 0) {
        for (const auto& candidate : result->candidates) {
            range = std::max(range, std::abs(candidate.change));
        }
        range = std::max(range, 1e-10);
    }
    ReviewPicture picture;
    picture.full = std::shared_ptr<const Image>(result, &diff);
    picture.width = diff.width();
    picture.height = diff.height();
    picture.transfers = {DisplayTransfer{.black = -range, .white = range}};
    view_->set_picture(std::move(picture));
    view_->zoom_to_fit();
    state_->setText(tr("%1 candidates · %2 star pairs · RMS %3 px · FWHM %4 px · "
                       "Gain %5 · Offset %6")
                        .arg(result->candidates.size())
                        .arg(result->pairs)
                        .arg(result->rms_residual, 0, 'f', 2)
                        .arg(result->fwhm, 0, 'f', 2)
                        .arg(result->gain, 0, 'g', 4)
                        .arg(result->offset, 0, 'g', 4));
    model_->set_result(std::move(result));
}

} // namespace starbench::app
