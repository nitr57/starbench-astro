// SPDX-License-Identifier: GPL-3.0-or-later

#include "history_panel.h"

#include "background.h"
#include "direct_processes.h"
#include "file_io.h"
#include "help_tip.h"
#include "history_text.h"
#include "icons.h"
#include "image_session.h"
#include "list_rows.h"
#include "small_widgets.h"
#include "spacing.h"
#include "style.h"
#include "variants_dialog.h"

#include <starbench/document.h>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QEnterEvent>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

namespace starbench::app {

namespace {

/// How often the panel looks again where the states are kept while it is shown, in ms.
constexpr int locations_interval = 1000;

/// Width of the panel when it is unfolded at first.
constexpr int unfolded_width = 240;

/// The mark of where a state is kept: a solid dot (memory), a circular arrow (recomputed), a
/// cylinder (disk) or a cross (no longer available). The marks differ in form, so that they do
/// not depend on colour.
Icon location_mark(StateLocation location) {
    switch (location) {
    case StateLocation::memory:
        break;
    case StateLocation::recomputed:
        return Icon::recomputed;
    case StateLocation::disk:
        return Icon::on_disk;
    case StateLocation::unavailable:
        return Icon::close;
    }
    return Icon::in_memory;
}

/// The side of the symbols in a row, in pixels.
constexpr int row_symbol_side = 16;

/// The font of the times: of one width, so that the times line up, at the size of the rows.
QFont time_font(const QFont& font) {
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font.pointSizeF() > 0.0) {
        fixed.setPointSizeF(font.pointSizeF());
    }
    return fixed;
}

/// Draws the rows of the history panel as the style draws the rows of a list: the current state
/// as a selected row with an accent bar at its left edge and semibold text; undone states in the
/// muted text colour and in italics; at the left the row's number, then the mark of where the
/// state is kept; at the right the short word for states that are not in memory and the time
/// the step was made.
class HistoryDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& /*index*/) const override {
        // A row of every list (list_rows.h), also where the times' font is taller.
        return {100, std::max(list_row_height_for(option.font),
                              QFontMetrics(time_font(option.font)).height() + list_row_padding)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        const QRect rect = option.rect;
        const bool current = index.data(HistoryModel::current_role).toBool();
        const bool undone = index.data(HistoryModel::undone_role).toBool();
        const bool reachable = index.data(HistoryModel::reachable_role).toBool();
        const auto location =
            static_cast<StateLocation>(index.data(HistoryModel::location_role).toInt());
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;

        const bool marker = index.data(HistoryModel::snapshot_role).isValid();
        // The row's background as the style draws it: the current state selected, marked by
        // form as well, by the bar at its left edge.
        draw_panel_row_background(*painter, option, current);

        // Undone states, states that cannot be chosen, the numbers and the times are quieter;
        // on the hover fill and the selection they take the secondary text colour, which keeps
        // its contrast there.
        const QColor quiet = hovered || current ? secondary_text_colour() : muted_text_colour();
        const QColor ink = current                  ? selected_text_colour()
                           : (undone || !reachable) ? quiet
                                                    : text_colour();
        // The mark of where the state is kept is a symbol: secondary at rest, as in every list.
        const QColor symbol = current                  ? selected_text_colour()
                              : (undone || !reachable) ? quiet
                              : hovered                ? text_colour()
                                                       : secondary_text_colour();
        const int middle = rect.top() + rect.height() / 2;
        const int symbol_top = middle - row_symbol_side / 2;

        // The number, right-aligned in a column as wide as the largest one, of two digits at
        // the least.
        const QFontMetrics metrics(option.font);
        const int rows = index.model() != nullptr ? index.model()->rowCount() : 1;
        const auto digits = static_cast<int>(std::max<qsizetype>(2, QString::number(rows).size()));
        const int number_width = metrics.horizontalAdvance(QString(digits, QLatin1Char('0')));
        int x = rect.left() + current_row_bar_width + 4;
        if (marker) {
            QColor shade = accent_colour();
            shade.setAlpha(32);
            painter->fillRect(rect, shade);
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent_colour());
            painter->setRenderHint(QPainter::Antialiasing);
            const int centre = x + row_symbol_side / 2;
            painter->drawPolygon(QPolygon{{centre, middle - 6},
                                          {centre + 6, middle},
                                          {centre, middle + 6},
                                          {centre - 6, middle}});
            x += row_symbol_side + 6;
        } else {
            painter->setFont(option.font);
            painter->setPen(quiet);
            painter->drawText(QRect(x, rect.top(), number_width, rect.height()),
                              Qt::AlignRight | Qt::AlignVCenter,
                              QString::number(index.data(HistoryModel::number_role).toInt()));
            x += number_width + 6;
            draw_icon(*painter, location_mark(location),
                      QRectF(x, symbol_top, row_symbol_side, row_symbol_side), symbol);
            x += row_symbol_side + 5;
        }

        // From the right: the time, then the word for where the state is kept.
        int right = rect.right() - 6;
        const QString time = index.data(HistoryModel::time_role).toString();
        if (!time.isEmpty()) {
            const QFont fixed = time_font(option.font);
            const int width = QFontMetrics(fixed).horizontalAdvance(time);
            painter->setFont(fixed);
            painter->setPen(quiet);
            painter->drawText(QRect(right - width + 1, rect.top(), width, rect.height()),
                              Qt::AlignRight | Qt::AlignVCenter, time);
            right -= width + 8;
        }
        const QString word = index.data(HistoryModel::location_word_role).toString();
        if (!word.isEmpty()) {
            const int width = metrics.horizontalAdvance(word);
            painter->setFont(option.font);
            painter->setPen(quiet);
            painter->drawText(QRect(right - width + 1, rect.top(), width, rect.height()),
                              Qt::AlignRight | Qt::AlignVCenter, word);
            right -= width + 6;
        }

        QFont font = option.font;
        font.setWeight(current || marker ? QFont::DemiBold : QFont::Normal);
        font.setItalic(undone);
        const QRect text_rect(x, rect.top(), std::max(0, right - x), rect.height());
        painter->setFont(font);
        painter->setPen(marker ? text_colour() : ink);
        painter->drawText(text_rect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(index.data(Qt::DisplayRole).toString(),
                                                        Qt::ElideRight, text_rect.width()));
        painter->restore();
    }
};

int boundary(const ImageSession* session) {
    return session ? static_cast<int>(session->document().archive().steps.size()) : 0;
}

// A saved step precedes the opened state. Rows after it are live undo positions.
const HistoryStep& row_step(const ImageSession& session, int row) {
    const auto& document = session.document();
    if (row < boundary(&session)) {
        return document.archive().steps.at(static_cast<std::size_t>(row));
    }
    return document.history()[static_cast<std::size_t>(row - boundary(&session) - 1)];
}

} // namespace

QString time_of_day_text(StepTime time) {
    const auto since_epoch =
        std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch());
    return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(since_epoch.count()))
        .toString(QStringLiteral("HH:mm:ss"));
}

// --- HistoryModel -----------------------------------------------------------------------------

HistoryModel::HistoryModel(QObject* parent) : QAbstractListModel(parent) {}

void HistoryModel::set_session(ImageSession* session) {
    if (session == session_) {
        return;
    }
    disconnect(history_connection_);
    session_ = session;
    if (session_) {
        history_connection_ =
            connect(session_, &ImageSession::history_changed, this, &HistoryModel::refresh);
    }
    beginResetModel();
    rows_ = read_rows();
    position_ = session_ ? session_->document().archive().steps.size() +
                               session_->document().history_position()
                         : 0;
    endResetModel();
    emit refreshed();
}

std::vector<HistoryModel::Row> HistoryModel::read_rows() const {
    std::vector<Row> rows;
    if (!session_) {
        return rows;
    }
    const Document& document = session_->document();
    const auto steps = document.history();
    const std::vector<bool> reachable = reachable_states(document);
    rows.reserve(document.archive().steps.size() + steps.size() + 1);
    for (const auto& saved : document.archive().steps) {
        Row row;
        row.text = full_step_description(saved);
        row.state.location = StateLocation::disk;
        row.process = saved.process && saved.kind != StepKind::process_on_selection;
        if (saved.recorded)
            row.time = time_of_day_text(*saved.recorded);
        if (!saved.comment.empty())
            row.text += QStringLiteral(" · ") + to_qstring(saved.comment);
        rows.push_back(std::move(row));
    }
    for (std::size_t position = 0; position <= steps.size(); ++position) {
        Row row;
        row.text = position == 0 ? session_->start_text()
                                 : step_description_with_texts(document, position - 1);
        if (!position && !document.archive().steps.empty())
            row.text = tr("Saved state");
        if (position && !steps[position - 1].comment.empty())
            row.text += QStringLiteral(" · ") + to_qstring(steps[position - 1].comment);
        if (position > 0 && steps[position - 1].recorded) {
            row.time = time_of_day_text(*steps[position - 1].recorded);
        }
        row.state = document.state_info(position);
        row.reachable = reachable[position];
        // A step on the weights of the selection (feather, grow, shrink) is not offered: its
        // process window would act on the image.
        row.process = position > 0 && steps[position - 1].process.has_value() &&
                      steps[position - 1].kind != StepKind::process_on_selection;
        rows.push_back(std::move(row));
    }
    for (std::size_t i = 0; i < rows.size(); ++i)
        rows[i].logical = static_cast<int>(i);
    const auto& snapshots = document.archive().snapshots;
    if (snapshots.empty())
        return rows;

    // Insert at gaps between states. The opened/saved state is an extra row, not a step.
    std::multimap<std::size_t, Row> markers;
    for (std::size_t i = 0; i < snapshots.size(); ++i) {
        const auto& saved = snapshots[i];
        if (saved.variant)
            continue;
        const auto at = snapshot_position(document, saved);
        Row row;
        row.snapshot = static_cast<int>(i);
        row.text =
            at ? to_qstring(saved.name) : tr("%1 · Other branch").arg(to_qstring(saved.name));
        if (saved.created)
            row.time = time_of_day_text(*saved.created);
        const auto gap = at ? *at + (*at >= document.archive().steps.size() ? 1 : 0) : rows.size();
        markers.emplace(gap, std::move(row));
    }
    std::vector<Row> result;
    result.reserve(rows.size() + markers.size());
    auto next = markers.begin();
    for (std::size_t i = 0; i <= rows.size(); ++i) {
        while (next != markers.end() && next->first == i) {
            result.push_back(std::move(next->second));
            ++next;
        }
        if (i < rows.size())
            result.push_back(std::move(rows[i]));
    }
    return result;
}

int HistoryModel::logical_row(int visual) const {
    return visual < 0 || visual >= rowCount() ? -1
                                              : rows_[static_cast<std::size_t>(visual)].logical;
}

int HistoryModel::visual_row(int logical) const {
    if (logical < 0)
        return -1;
    if (rows_.empty())
        return 0;
    for (int i = logical; i < rowCount(); ++i)
        if (logical_row(i) == logical)
            return i;
    return -1;
}

void HistoryModel::refresh() {
    std::vector<Row> rows = read_rows();
    const std::size_t position = session_ ? session_->document().archive().steps.size() +
                                                session_->document().history_position()
                                          : 0;
    if (rows.size() == rows_.size()) {
        rows_ = std::move(rows);
        position_ = position;
        if (!rows_.empty()) {
            emit dataChanged(index(0), index(static_cast<int>(rows_.size()) - 1));
        }
    } else {
        beginResetModel();
        rows_ = std::move(rows);
        position_ = position;
        endResetModel();
    }
    emit refreshed();
}

void HistoryModel::refresh_locations() {
    if (!session_) {
        return;
    }
    const Document& document = session_->document();
    const auto offset = document.archive().steps.size();
    const auto markers = static_cast<std::size_t>(std::ranges::count_if(
        document.archive().snapshots, [](const auto& saved) { return !saved.variant; }));
    if (offset + document.history().size() + 1 + markers != rows_.size()) {
        refresh();
        return;
    }
    const std::vector<bool> reachable = reachable_states(document);
    int first = -1;
    int last = -1;
    for (int i = 0; i < rowCount(); ++i) {
        Row& row = rows_[static_cast<std::size_t>(i)];
        if (row.logical < boundary(session_))
            continue;
        const auto position = static_cast<std::size_t>(row.logical) - offset;
        const StateInfo state = document.state_info(position);
        if (state.location != row.state.location || state.disk_bytes != row.state.disk_bytes ||
            state.recompute_seconds != row.state.recompute_seconds ||
            reachable[position] != row.reachable) {
            row.state = state;
            row.reachable = reachable[position];
            if (first < 0) {
                first = i;
            }
            last = i;
        }
    }
    if (first >= 0) {
        emit dataChanged(index(first), index(last));
    }
}

int HistoryModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

Qt::ItemFlags HistoryModel::flags(const QModelIndex& index) const {
    return index.isValid() ? Qt::ItemIsEnabled : Qt::NoItemFlags;
}

QString HistoryModel::explanation(int row) const {
    const Row& data = rows_[static_cast<std::size_t>(row)];
    if (data.snapshot >= 0) {
        return tr("%1. Double-click to rename. Right-click to restore, open as a new image or "
                  "delete.")
            .arg(data.text);
    }
    row = data.logical;
    const auto position = static_cast<std::size_t>(row);
    QStringList parts;
    // The number the row shows: the opened state is 1, the state after step n is n + 1.
    parts << (row == boundary(session_) && session_ ? session_->start_explanation()
                                                    : tr("%1. %2.").arg(row + 1).arg(data.text));
    if (!data.time.isEmpty()) {
        parts << tr("Made at %1.").arg(data.time);
    }
    if (session_ && row != boundary(session_)) {
        const auto& step = row_step(*session_, row);
        if (step.recorded) {
            const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(
                step.recorded->time_since_epoch());
            parts << QDateTime::fromMSecsSinceEpoch(time.count()).date().toString(Qt::ISODate);
        }
        if (!step.program.empty())
            parts << tr("Starbench %1").arg(to_qstring(step.program));
    }
    if (row < boundary(session_)) {
        const auto& saved = row_step(*session_, row);
        if (saved.process) {
            for (const auto& parameter : saved.process->parameters) {
                parts << to_qstring(parameter.parameter) + QStringLiteral(" = ") +
                             to_qstring(parameter_value_text(parameter.value)).left(128);
            }
        }
        parts << tr("Saved history. Undo starts at the saved state.");
    } else if (position == position_) {
        parts << tr("The image is in this state now.");
    } else {
        parts << (position > position_ ? tr("Undone: clicking it redoes the steps up to here.")
                                       : tr("Clicking it undoes the steps after it."));
        parts << state_location_text(data.state);
        if (!data.reachable) {
            parts << tr("It cannot be chosen.");
        }
    }
    if (data.process && session_) {
        const auto& step = row_step(*session_, row);
        if (const Process* process = find_process(step.process->process)) {
            parts << tr("Double-click to open %1 with the settings of this step.")
                         .arg(to_qstring(process->declaration().label));
        }
    }
    return parts.join(QLatin1Char(' '));
}

QVariant HistoryModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    if (row.snapshot >= 0) {
        if (role == snapshot_role)
            return row.snapshot;
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != time_role)
            return {};
    }
    const auto position = static_cast<std::size_t>(row.logical);
    switch (role) {
    case Qt::DisplayRole:
        return row.text;
    case Qt::ToolTipRole:
        return explanation(index.row());
    case location_role:
        return static_cast<int>(row.state.location);
    case current_role:
        return position == position_;
    case undone_role:
        return position > position_;
    case reachable_role:
        return row.reachable;
    case process_role:
        return row.process;
    case location_word_role:
        if (row.logical < boundary(session_))
            return tr("saved");
        if (position == position_ || row.state.location == StateLocation::memory) {
            return QString();
        }
        return state_location_word(row.state.location);
    case number_role:
        return row.logical + 1;
    case time_role:
        return row.time;
    default:
        return {};
    }
}

// --- HistoryPanel -----------------------------------------------------------------------------

HistoryPanel::HistoryPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("history_panel"));
    model_ = new HistoryModel(this);

    // Unfolded: the header, the list or a sentence without an image, and the progress of a move
    // and its messages.
    content_ = new QWidget(this);
    header_ = new PanelHeader(tr("History"), Icon::chevron_right, content_);
    header_->setObjectName(QStringLiteral("history_header"));
    header_->setToolTip(tr("Folds the history away."));
    auto* snapshots =
        header_->add_button(Icon::plus, tr("Create Snapshot"), QStringLiteral("history_snapshots"));
    connect(snapshots, &QAbstractButton::clicked, this, &HistoryPanel::create_snapshot);
    auto* variants =
        header_->add_button(Icon::restore, tr("Variants…"), QStringLiteral("history_variants"));
    connect(variants, &QAbstractButton::clicked, this, &HistoryPanel::show_variants);
    title_ = header_->subject();
    title_->setObjectName(QStringLiteral("history_title"));
    // The image's name at the right of the header, quiet.
    title_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QPalette name_colours = title_->palette();
    name_colours.setColor(QPalette::WindowText, muted_text_colour());
    title_->setPalette(name_colours);

    list_ = new QListView(content_);
    list_->setObjectName(QStringLiteral("history_list"));
    list_->setModel(model_);
    list_->setItemDelegate(new HistoryDelegate(list_));
    list_->setUniformItemSizes(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setMouseTracking(true);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    // Clicked, the list takes the keys: the arrow keys step through the states (step_by_key).
    list_->setFocusPolicy(Qt::ClickFocus);

    // What the panel will show, in one muted line.
    empty_label_ = empty_panel_line(tr("The steps of the active image"), content_);
    empty_label_->setObjectName(QStringLiteral("history_empty"));

    pages_ = new QStackedWidget(content_);
    pages_->addWidget(empty_label_);
    pages_->addWidget(list_);

    progress_ = new QProgressBar(content_);
    progress_->setObjectName(QStringLiteral("history_progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(12);
    cancel_ = new QPushButton(tr("Cancel"), content_);
    cancel_->setObjectName(QStringLiteral("history_cancel"));
    auto* progress_row = new QHBoxLayout;
    progress_row->setContentsMargins(spacing::list_inset, 0, spacing::list_inset, 0);
    progress_row->addWidget(progress_, 1);
    progress_row->addWidget(cancel_);
    progress_->hide();
    cancel_->hide();

    // Shown only while there is something to say, between the list and the progress: the list
    // gives it the room, so that Cancel stays where it is. It keeps the same height whatever it
    // says (steady_text.h).
    message_ = new SteadyText(content_);
    message_->setObjectName(QStringLiteral("history_message"));
    message_->setMargin(spacing::tight);
    message_->set_least_lines(3);
    message_->hide();

    auto* content_layout = new QVBoxLayout(content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(spacing::tight);
    content_layout->addWidget(header_);
    content_layout->addWidget(pages_, 1);
    content_layout->addWidget(message_);
    content_layout->addLayout(progress_row);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(content_, 1);
    setMinimumWidth(200);
    resize(unfolded_width, height());

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(list_, &QListView::clicked, this, [this](const QModelIndex& index) {
        key_row_.reset();
        choose_row(index.row());
    });
    connect(list_, &QListView::doubleClicked, this,
            [this](const QModelIndex& index) { open_step(index.row()); });
    connect(list_, &QListView::customContextMenuRequested, this, &HistoryPanel::show_context_menu);
    list_->viewport()->installEventFilter(this);
    list_->installEventFilter(this);
    // Off the rows, the tooltip says how the list is used.
    help_tip_ = new HelpTip(this);
    help_tip_->set_fallback(hint_text());
    connect(cancel_, &QPushButton::clicked, this, [this] {
        if (ImageSession* current = session(); current != nullptr && moving_) {
            current->cancel_step();
        }
    });
    connect(model_, &HistoryModel::refreshed, this, &HistoryPanel::scroll_to_current);

    locations_timer_.setInterval(locations_interval);
    connect(&locations_timer_, &QTimer::timeout, this, [this] {
        if (isVisible() && expanded_) {
            model_->refresh_locations();
        }
    });
    locations_timer_.start();
    set_session(nullptr);
}

HistoryPanel::~HistoryPanel() {
    // The parts of the panel are destroyed after its members; what they signal on the way must
    // not reach the panel any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

void HistoryPanel::set_session(ImageSession* session) {
    if (session == this->session() && session != nullptr) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    moving_ = false;
    key_row_.reset();
    auto* take = header_->findChild<QAbstractButton*>(QStringLiteral("history_snapshots"));
    take->setEnabled(session && !session->busy());
    if (session)
        connections_.push_back(
            connect(session, &ImageSession::busy_changed, take, &QAbstractButton::setDisabled));
    progress_->hide();
    cancel_->hide();
    show_message(QString(), false);
    model_->set_session(session);
    if (session != nullptr) {
        connections_.push_back(connect(session, &ImageSession::step_started, this,
                                       [this](QObject* owner) { step_started(owner); }));
        connections_.push_back(
            connect(session, &ImageSession::step_progress, this, &HistoryPanel::step_progress));
        connections_.push_back(
            connect(session, &ImageSession::step_finished, this, &HistoryPanel::step_finished));
        connections_.push_back(
            connect(session, &ImageSession::step_refused, this, &HistoryPanel::step_refused));
        connections_.push_back(
            connect(session, &ImageSession::file_path_changed, this, &HistoryPanel::update_title));
        connections_.push_back(
            connect(session, &ImageSession::name_changed, this, &HistoryPanel::update_title));
        connections_.push_back(
            connect(session, &ImageSession::history_changed, this, &HistoryPanel::update_title));
        connections_.push_back(connect(session, &QObject::destroyed, this, [this] {
            // The image was closed; the main window names the next active one.
            connections_.clear();
            moving_ = false;
            progress_->hide();
            cancel_->hide();
            model_->set_session(nullptr);
            pages_->setCurrentWidget(empty_label_);
            update_title();
        }));
    }
    pages_->setCurrentWidget(session != nullptr ? static_cast<QWidget*>(list_) : empty_label_);
    update_title();
}

void HistoryPanel::update_title() {
    const ImageSession* current = session();
    header_->set_buttons_visible(current != nullptr);
    auto text = current ? current->name() : QString();
    if (current && !current->document().archive().active_variant.empty()) {
        const auto& archive = current->document().archive();
        for (const auto& saved : archive.snapshots) {
            if (saved.variant && saved.variant->id == archive.active_variant)
                text = to_qstring(saved.name) + QStringLiteral(" · ") + text;
        }
    }
    title_->setText(text);
    title_->setToolTip(current != nullptr ? subject_tooltip(current->name(), current->file_path())
                                          : QString());
}

void HistoryPanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    content_->setVisible(expanded);
    if (expanded) {
        model_->refresh_locations();
        scroll_to_current();
    }
    emit expanded_changed(expanded);
}

void HistoryPanel::scroll_to_current() {
    if (model_->rowCount() > 0) {
        list_->scrollTo(model_->index(model_->current_row()), QAbstractItemView::EnsureVisible);
    }
}

void HistoryPanel::choose_row(int row) {
    ImageSession* current = session();
    if (current == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    row = model_->logical_row(row);
    if (row < boundary(current) || row == model_->logical_row(model_->current_row())) {
        return;
    }
    show_message(QString(), false);
    current->move_to(this, static_cast<std::size_t>(row - boundary(current)));
}

void HistoryPanel::open_step(int row) {
    const auto saved = model_->index(row).data(HistoryModel::snapshot_role);
    if (saved.isValid()) {
        rename_snapshot(static_cast<std::size_t>(saved.toInt()));
        return;
    }
    const auto found = step_process(row);
    if (!found) {
        return;
    }
    if (const auto* message = std::get_if<QString>(&*found)) {
        show_message(*message, true);
        return;
    }
    const auto& [process, parameters] = std::get<0>(*found);
    // A process without parameters has no settings to open (direct_processes.h).
    if (applies_at_once(process->declaration())) {
        return;
    }
    emit open_step_requested(*process, parameters, kept_model_of(row));
}

std::optional<std::variant<std::pair<const Process*, ParameterSet>, QString>>
HistoryPanel::step_process(int row) const {
    const ImageSession* current = session();
    row = model_->logical_row(row);
    if (current == nullptr || row < 0 || row == boundary(current)) {
        return std::nullopt;
    }
    const HistoryStep& step = row_step(*current, row);
    if (!step.process || step.kind == StepKind::process_on_selection) {
        return std::nullopt;
    }
    const Process* process = find_process(step.process->process);
    if (process == nullptr) {
        return tr("The process of this step, %1, is not part of this program.")
            .arg(to_qstring(step.process->process));
    }
    try {
        return std::pair{process, step.process->parameter_set(*process)};
    } catch (const ParameterError& error) {
        return tr("The settings of this step cannot be used any more: %1")
            .arg(to_qstring(error.what()));
    }
}

ModelKept HistoryPanel::kept_model_of(int row) const {
    const ImageSession* current = session();
    row = model_->logical_row(row);
    if (current == nullptr || row < 0 || row == boundary(current)) {
        return ModelKept::none;
    }
    const HistoryStep& step = row_step(*current, row);
    return step.process ? step.process->kept_model : ModelKept::none;
}

void HistoryPanel::keep_step(int row) {
    const auto found = step_process(row);
    if (!found) {
        return;
    }
    if (const auto* message = std::get_if<QString>(&*found)) {
        show_message(*message, true);
        return;
    }
    const auto& [process, parameters] = std::get<0>(*found);
    emit keep_step_requested(*process, parameters, kept_model_of(row));
}

void HistoryPanel::create_snapshot() {
    auto* source = session();
    if (!source || source->busy())
        return;
    source->save_snapshot();
    const int latest = static_cast<int>(source->document().archive().snapshots.size()) - 1;
    for (int i = model_->current_row() + 1; i < model_->rowCount(); ++i) {
        const auto row = model_->index(i);
        if (row.data(HistoryModel::snapshot_role) == QVariant(latest)) {
            list_->scrollTo(row);
            break;
        }
    }
}

void HistoryPanel::rename_snapshot(std::size_t index) {
    QPointer<ImageSession> source = session();
    if (!source || source->busy() || index >= source->document().archive().snapshots.size())
        return;
    const auto saved = source->document().archive().snapshots[index];
    const auto name = QInputDialog::getText(this, tr("Rename Snapshot"), tr("Name"),
                                            QLineEdit::Normal, to_qstring(saved.name));
    if (source && source == session() && index < source->document().archive().snapshots.size() &&
        source->document().archive().snapshots[index].same_state(saved))
        source->rename_snapshot(index, name);
}

void HistoryPanel::snapshot_menu(QMenu& menu, std::size_t index) {
    QPointer<ImageSession> source = session();
    const auto saved = source->document().archive().snapshots.at(index);
    const auto valid = [this, source, index, saved] {
        return source && source == session() && !source->busy() &&
               index < source->document().archive().snapshots.size() &&
               source->document().archive().snapshots[index].same_state(saved);
    };
    menu.addAction(tr("Branch from Snapshot…"), this,
                   [this, valid, index] {
                       if (valid())
                           VariantsDialog::create(*this, {.snapshot = index}, this);
                   })
        ->setEnabled(!source->busy());
    menu.addAction(tr("Open Snapshot as New Image"), this,
                   [this, index] { emit snapshot_requested(index); });
    menu.addAction(
            tr("Restore Snapshot…"), this,
            [this, source, index, valid] {
                if (QMessageBox::question(this, tr("Restore Snapshot"),
                                          tr("Restore this snapshot in the current image? The "
                                             "current state will be kept as "
                                             "another snapshot. Undo and redo will start over."),
                                          QMessageBox::Yes | QMessageBox::No,
                                          QMessageBox::No) == QMessageBox::Yes &&
                    valid())
                    source->restore_snapshot(index);
            })
        ->setEnabled(!source->busy());
    menu.addAction(tr("Rename Snapshot…"), this, [this, index] { rename_snapshot(index); })
        ->setEnabled(!source->busy());
    menu.addSeparator();
    menu.addAction(tr("Delete Snapshot…"), this,
                   [this, source, index, valid] {
                       if (QMessageBox::question(this, tr("Delete Snapshot"),
                                                 tr("Delete this snapshot? This cannot be "
                                                    "undone."),
                                                 QMessageBox::Yes | QMessageBox::No,
                                                 QMessageBox::No) == QMessageBox::Yes &&
                           valid())
                           source->remove_snapshot(index);
                   })
        ->setEnabled(!source->busy());
}

namespace {

struct Start {
    std::size_t index;
    std::size_t position;
};

std::optional<Start> nearest_snapshot(const Document& document, std::size_t end,
                                      bool allow_exact = false) {
    std::optional<Start> start;
    const auto& saved = document.archive().snapshots;
    for (std::size_t i = 0; i < saved.size(); ++i) {
        if (saved[i].variant && saved[i].variant->id == document.archive().active_variant)
            continue;
        const auto at = snapshot_position(document, saved[i]);
        if (at && (*at < end || (allow_exact && *at == end)) && (!start || *at >= start->position))
            start = Start{i, *at};
    }
    return start;
}

// A project is input from a file. Only allow self-contained built-in processes and
// require an explicit target where replay would otherwise guess the active layer.
bool can_recompute(const HistoryStep& step) {
    if (!step.replayable || !step.process || step.process->kept_model == ModelKept::layer)
        return false;
    const Process* process = find_process(step.process->process);
    if (!process)
        return false;
    const auto& info = process->declaration();
    if (!info.repeatable || !info.external_tool.empty() || !info.script.empty())
        return false;
    if (step.process->selection_combination) {
        if (step.kind != StepKind::select_by_process || step.process->on_selection ||
            step.process->all_layers || step.target)
            return false;
    } else if (step.process->on_selection) {
        if (step.kind != StepKind::process_on_selection || step.process->all_layers || step.target)
            return false;
    } else if (info.header_only || !info.keeps_size) {
        const auto kind = info.header_only ? StepKind::set_metadata : StepKind::whole_image_process;
        if (step.kind != kind || step.target || step.process->all_layers)
            return false;
    } else if (step.kind != StepKind::process ||
               step.target.has_value() == step.process->all_layers)
        return false;
    try {
        const auto parameters = step.process->parameter_set(*process);
        return !process->needs_images(parameters) && !process->needs_catalogue(parameters);
    } catch (const ProcessError&) {
        return false;
    }
}

} // namespace

void HistoryPanel::show_variants() {
    if (session()) {
        VariantsDialog dialog(*this);
        dialog.exec();
    }
}

void HistoryPanel::branch_from(int row) {
    auto* source = session();
    const int logical = model_->logical_row(row);
    if (!source || source->busy() || logical < 0)
        return;
    if (logical >= boundary(source)) {
        const auto position = static_cast<std::size_t>(logical - boundary(source));
        if (source->document().can_move_to(position)) {
            VariantsDialog::create(*this, {.position = position}, this);
            return;
        }
    }
    recompute_to(row, true);
}

void HistoryPanel::recompute_to(int row, bool branch) {
    auto* source = session();
    const int logical = model_->logical_row(row);
    const int offset = boundary(source);
    if (!source || source->busy() || logical < 0 || logical == offset)
        return;
    const auto end = static_cast<std::size_t>(logical < offset ? logical + 1 : logical);
    const auto& document = source->document();
    const auto start = nearest_snapshot(document, end, branch);
    if (!start) {
        show_message(tr("There is no earlier snapshot on this branch."), true);
        return;
    }
    std::vector<HistoryStep> steps;
    for (auto i = start->position; i < end; ++i) {
        const int number = static_cast<int>(i) + (i >= document.archive().steps.size() ? 1 : 0);
        const auto& step = row_step(*source, number);
        if (!step.visibility && step.kind == StepKind::select_by_process) {
            show_message(tr("This selection has no record of layer visibility and mask switches. "
                            "No steps were run."),
                         true);
            return;
        }
        if (!can_recompute(step)) {
            show_message(tr("Cannot repeat step %1 (%2). No steps were run.")
                             .arg(number + 1)
                             .arg(full_step_description(step)),
                         true);
            return;
        }
        steps.push_back(step);
    }
    show_message({}, false);
    if (branch)
        VariantsDialog::create(*this, {.snapshot = start->index, .steps = std::move(steps)}, this);
    else
        emit snapshot_requested(start->index, std::move(steps));
}

void HistoryPanel::show_context_menu(const QPoint& point) {
    const QModelIndex index = list_->indexAt(point);
    if (!index.isValid()) {
        return;
    }
    const int row = index.row();
    QMenu menu(this);
    QPointer<ImageSession> source = session();
    if (!source)
        return;
    connect(source, &ImageSession::history_changed, &menu, &QMenu::close);
    connect(source, &QObject::destroyed, &menu, &QMenu::close);
    connect(model_, &QAbstractItemModel::modelReset, &menu, &QMenu::close);
    const int logical = model_->logical_row(row);
    if (logical < 0) {
        snapshot_menu(menu,
                      static_cast<std::size_t>(index.data(HistoryModel::snapshot_role).toInt()));
        menu.exec(list_->viewport()->mapToGlobal(point));
        return;
    }
    QAction* go = menu.addAction(tr("Go to This State"));
    go->setEnabled(row != model_->current_row() &&
                   index.data(HistoryModel::reachable_role).toBool());
    connect(go, &QAction::triggered, this, [this, row] { choose_row(row); });
    if (index.data(HistoryModel::process_role).toBool()) {
        const HistoryStep& step = row_step(*session(), logical);
        const Process* process = find_process(step.process->process);
        // A process without parameters has no settings to open again.
        if (process == nullptr || !applies_at_once(process->declaration())) {
            QAction* open = menu.addAction(process != nullptr
                                               ? tr("Open %1 with These Settings")
                                                     .arg(to_qstring(process->declaration().label))
                                               : tr("Open the Process with These Settings"));
            open->setEnabled(process != nullptr);
            connect(open, &QAction::triggered, this, [this, row] { open_step(row); });
        }
        QAction* keep = menu.addAction(tr("Keep as Icon"));
        keep->setObjectName(QStringLiteral("history_keep_as_icon"));
        keep->setToolTip(tr("Keeps the process with the settings of this step as an icon on the "
                            "workspace."));
        keep->setEnabled(process != nullptr);
        connect(keep, &QAction::triggered, this, [this, row] { keep_step(row); });
    }
    const auto offset = boundary(source);
    const auto target = static_cast<std::size_t>(logical < offset ? logical + 1 : logical);
    auto* branch = menu.addAction(tr("Branch from Here…"), this, [this, row] { branch_from(row); });
    branch->setEnabled(!source->busy() &&
                       (index.data(HistoryModel::reachable_role).toBool() ||
                        nearest_snapshot(source->document(), target, true).has_value()));
    branch->setToolTip(tr("Keeps the current variant and starts another at this step."));
    if (logical != offset && !source->document().archive().snapshots.empty()) {
        auto* repeat = menu.addAction(tr("Recompute to Here in a New Image"), this,
                                      [this, row] { recompute_to(row); });
        const auto end = static_cast<std::size_t>(logical < offset ? logical + 1 : logical);
        repeat->setEnabled(!source->busy() &&
                           nearest_snapshot(source->document(), end).has_value());
        repeat->setToolTip(tr("Runs the steps from the nearest earlier snapshot. Results may "
                              "differ from the original."));
    }
    if (logical != offset && row <= model_->current_row()) {
        auto* note = menu.addAction(tr("Edit Comment…"));
        note->setEnabled(!source->busy());
        connect(note, &QAction::triggered, this, [this, source, row, logical, offset] {
            if (!source || session() != source || source->busy())
                return;
            bool ok = false;
            const auto old = row_step(*source, logical);
            const auto text = QInputDialog::getMultiLineText(
                this, tr("Step Comment"), tr("Comment"), to_qstring(old.comment), &ok);
            if (ok && source && session() == source && row <= model_->current_row() &&
                model_->logical_row(row) == logical && boundary(source) == offset &&
                row_step(*source, logical).recorded == old.recorded) {
                source->set_step_comment(
                    static_cast<std::size_t>(logical < offset ? logical : logical - 1), text);
            }
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Create Snapshot"), this, &HistoryPanel::create_snapshot)
        ->setEnabled(!source->busy());
    auto* workflow = menu.addAction(tr("Create Workflow from History…"), this,
                                    &HistoryPanel::workflow_requested);
    workflow->setEnabled(!source->busy() && model_->logical_row(model_->current_row()) > 0);
    menu.exec(list_->viewport()->mapToGlobal(point));
}

QString HistoryPanel::hint_text() {
    return tr("Click a state to go back or forward to it; after a click, the arrow keys step "
              "back and forward. Double-click a process step to open its process with the "
              "settings it used; its context menu also keeps it as an icon.");
}

bool HistoryPanel::step_by_key(int key) {
    ImageSession* current = session();
    const int rows = model_->rowCount();
    if (current == nullptr || rows == 0) {
        return false;
    }
    // From where the keys have led so far: a key pressed while the image still moves counts
    // from the row asked for, not from the row the image is at.
    const int at = model_->current_row();
    const int from = model_->logical_row(key_row_.value_or(at));
    int row = from;
    switch (key) {
    case Qt::Key_Up:
        row = from - 1;
        break;
    case Qt::Key_Down:
        row = from + 1;
        break;
    case Qt::Key_Home:
        row = 0;
        break;
    case Qt::Key_End:
        row = rows - 1;
        break;
    default:
        return false;
    }
    const int last = boundary(current) + static_cast<int>(current->document().history().size());
    row = model_->visual_row(std::clamp(row, boundary(current), last));
    if (key_row_) {
        // One move at a time: the image goes there once the move under way has ended
        // (follow_keys).
        key_row_ = row;
        return true;
    }
    if (row != at) {
        key_row_ = row;
        choose_row(row);
    }
    return true;
}

void HistoryPanel::follow_keys() {
    ImageSession* current = session();
    if (current == nullptr || !key_row_ || moving_) {
        return;
    }
    const int row = *key_row_;
    if (row == model_->current_row()) {
        key_row_.reset();
        return;
    }
    choose_row(row);
}

bool HistoryPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier) {
            if (step_by_key(key->key())) {
                return true;
            }
        }
    }
    if (watched == list_->viewport() && event->type() == QEvent::ToolTip) {
        // The tooltip as plain text: an expression may hold "<", which a tooltip would take for
        // markup. Wrapped at a readable width.
        const auto* help = static_cast<QHelpEvent*>(event);
        const QModelIndex index = list_->indexAt(help->pos());
        if (!index.isValid()) {
            // Off the rows the panel says how the list is used (help_tip.h).
            QToolTip::hideText();
            event->ignore();
            return true;
        }
        const QString text = index.data(Qt::ToolTipRole).toString();
        QToolTip::showText(help->globalPos(),
                           QStringLiteral("<p style='white-space:pre-wrap'>") +
                               text.toHtmlEscaped() + QStringLiteral("</p>"),
                           list_->viewport(), list_->visualRect(index));
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void HistoryPanel::show_message(const QString& text, bool problem) {
    QPalette colours = message_->palette();
    colours.setColor(QPalette::WindowText,
                     problem ? problem_colour() : palette().color(QPalette::WindowText));
    message_->setPalette(colours);
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
}

void HistoryPanel::step_started(QObject* owner) {
    if (owner != this) {
        return;
    }
    moving_ = true;
    progress_->setValue(0);
    progress_->show();
    cancel_->show();
}

void HistoryPanel::step_progress(QObject* owner, double fraction) {
    if (owner == this) {
        progress_->setValue(static_cast<int>(fraction * progress_steps));
    }
}

void HistoryPanel::step_finished(QObject* owner, const StepResult& result) {
    if (owner != this) {
        return;
    }
    moving_ = false;
    progress_->hide();
    cancel_->hide();
    const bool problem = result.kind == StepResult::Kind::failed;
    const bool cancelled = result.kind == StepResult::Kind::cancelled;
    show_message(problem || cancelled ? result.message : QString(), problem);
    if (problem || cancelled || key_row_ == model_->current_row()) {
        key_row_.reset();
    } else if (key_row_) {
        // The keys may have asked for a further row while the image moved. Once the session has
        // ended this step, since it takes no step from within the end of another.
        QTimer::singleShot(0, this, &HistoryPanel::follow_keys);
    }
}

void HistoryPanel::step_refused(QObject* owner, const QString& reason) {
    if (owner == this) {
        key_row_.reset();
        show_message(reason, true);
    }
}

} // namespace starbench::app
