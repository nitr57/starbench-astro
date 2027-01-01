// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icon_panel.h"

#include "list_rows.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_symbols.h"
#include "small_widgets.h"
#include "spacing.h"
#include "style.h"
#include "tool_panel.h"

#include <QContextMenuEvent>
#include <QDrag>
#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QScopedValueRollback>
#include <QStackedWidget>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <set>
#include <utility>

namespace starbench::app {

namespace {

ProcessIconPanel::DragRunner& drag_runner() {
    static ProcessIconPanel::DragRunner runner;
    return runner;
}

/// The columns of a row: its name, what process or command it is, and its place in the order.
enum Column { name_column, process_column, order_column, column_count };

/// The identifier of the icon of a row, and its place among the rows. The place lies in another
/// column than the name: setting it must not touch a name that is being edited.
constexpr int id_role = Qt::UserRole + 1;
constexpr int place_role = Qt::UserRole + 2;

/// The height of the panel where nothing else gives it one.
constexpr int usual_height = 200;

/// The least width in which a part of the process still says something.
constexpr int least_process_width = 48;

class Row final : public QTreeWidgetItem {
  public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem& other) const override {
        return data(order_column, place_role).toInt() <
               other.data(order_column, place_role).toInt();
    }
};

/// Marks the panel as the place a drop lands on: a frame in the accent colour over all of it.
class DropMark final : public QWidget {
  public:
    explicit DropMark(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("process_icon_drop_mark"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.drawRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0));
    }
};

/// Sets a text only where it is another one, so that a row that stays is not drawn anew.
void set_text(QTreeWidgetItem& row, int column, const QString& text) {
    if (row.text(column) != text) {
        row.setText(column, text);
    }
}

} // namespace

class ProcessIconPanel::List final : public QTreeWidget {
  public:
    explicit List(ProcessIconPanel& panel) : QTreeWidget(panel.content_), panel_(panel) {
        setObjectName(QStringLiteral("process_icon_list"));
        setAccessibleName(ProcessIconPanel::tr("Process icons"));
        setColumnCount(column_count);
        setHeaderHidden(true);
        setRootIsDecorated(false);
        setUniformRowHeights(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        // F2 and the menu rename; a double-click opens.
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        // What is dropped here the panel takes, also while it shows no list.
        setDragDropMode(QAbstractItemView::DragOnly);
        setMouseTracking(true);
        use_list_rows(*this, {process_column, order_column});
        header()->setMinimumSectionSize(0);
        header()->setStretchLastSection(false);
        header()->setSectionResizeMode(name_column, QHeaderView::Stretch);
        header()->setSectionResizeMode(process_column, QHeaderView::Fixed);
        header()->setSectionResizeMode(order_column, QHeaderView::Fixed);
        connect(this, &QTreeWidget::itemEntered, this, [this](const QTreeWidgetItem* row) {
            const ProcessIcons::Entry* entry =
                panel_.icons_ ? panel_.icons_->find(icon_of(*row)) : nullptr;
            emit panel_.explanation_changed(entry != nullptr ? process_icon_explanation(entry->icon)
                                                             : QString());
        });
        connect(this, &QTreeWidget::viewportEntered, this,
                [this] { emit panel_.explanation_changed({}); });
    }

    /// Whether a name is being edited.
    [[nodiscard]] bool editing() const { return state() == EditingState; }

    /// The names come first: the process gets what they leave, or nothing where that is too
    /// little to read; the tooltip has it. The place in the order keeps its room while it is
    /// empty, so that nothing moves when several are selected.
    void share_width() {
        const int margin = style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, this) + 1;
        const auto digits = QString::number(topLevelItemCount()).size();
        const int order =
            fontMetrics().horizontalAdvance(QString(digits, QLatin1Char('8'))) + 2 * margin;
        const int left = viewport()->width() - sizeHintForColumn(name_column) - order;
        const int wanted = sizeHintForColumn(process_column);
        header()->resizeSection(order_column, order);
        header()->resizeSection(process_column, left >= std::min(wanted, least_process_width)
                                                    ? std::min(left, wanted)
                                                    : 0);
    }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QTreeWidget::resizeEvent(event);
        share_width();
    }

    void leaveEvent(QEvent* event) override {
        // A drag of its rows leaves the list too, and says what they can be dropped on.
        if (!panel_.workspace_ || !panel_.workspace_->layer().dragging()) {
            emit panel_.explanation_changed({});
        }
        QTreeWidget::leaveEvent(event);
    }

    void startDrag(Qt::DropActions /*supported*/) override {
        const std::vector<ProcessIcons::Id> ids = panel_.selected();
        if (!panel_.workspace_ || ids.empty()) {
            return;
        }
        const QPointer<ProcessIconLayer> layer(&panel_.workspace_->layer());
        const QPointer<ProcessIconPanel> panel(&panel_);
        const std::vector<ProcessIcon> icons = panel_.icons_->icons(ids);
        // The row that is pressed is the current one: its icon is the one the pointer carries.
        const QTreeWidgetItem* pressed = currentItem();
        const ProcessIcons::Id held =
            pressed != nullptr && pressed->isSelected() ? icon_of(*pressed) : ids.front();
        // Icons the reader would not take whole still move on the workspace, but carry no icons
        // elsewhere: the status line says why.
        const QString refusal = write_process_icons_within_limits(icons).refusal;
        emit panel_.explanation_changed(
            !refusal.isEmpty() ? refusal
            : ids.size() > 1   ? ProcessIconPanel::tr(
                                   "Drop on an image to apply the %1 process icons in their order, "
                                     "or on the workspace to move them there.")
                                   .arg(ids.size())
                             : ProcessIconPanel::tr(
                                   "Drop on an image to apply the process icon, on a window of the "
                                   "process to load its settings, or on the workspace to move it "
                                   "there."));
        // Windows take the drop only when the icons of the workspace are behind them.
        layer->set_in_front(false);
        layer->set_dragged(ids, held);
        auto* drag = new QDrag(this);
        drag->setMimeData(layer->mime_data(ids));
        drag->setPixmap(process_icon_picture(panel_.icons_->find(held)->icon, font(),
                                             devicePixelRatioF(), static_cast<int>(ids.size())));
        drag->setHotSpot(
            QPoint(ProcessIcons::icon_size.width() / 2, ProcessIcons::icon_size.height() / 2));
        if (drag_runner()) {
            drag_runner()(*drag);
            drag->deleteLater();
        } else {
            // Qt deletes the drag object when the drag has ended.
            drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
        }
        if (layer) {
            layer->set_dragged({});
        }
        if (panel) {
            emit panel->explanation_changed({});
        }
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        if (!panel_.workspace_) {
            return;
        }
        QPoint at = event->globalPos();
        QTreeWidgetItem* row = itemAt(event->pos());
        if (event->reason() == QContextMenuEvent::Keyboard) {
            row = currentItem();
            at = viewport()->mapToGlobal(row != nullptr ? visualItemRect(row).center()
                                                        : QPoint(8, 8));
        }
        // The menu is for the row it opens on, as on the workspace.
        if (row != nullptr && !row->isSelected()) {
            setCurrentItem(row, name_column,
                           QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        }
        panel_.popup_menu(row != nullptr ? panel_.selected() : std::vector<ProcessIcons::Id>{}, at);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (!panel_.workspace_ || editing()) {
            QTreeWidget::keyPressEvent(event);
            return;
        }
        ProcessIcons& icons = *panel_.icons_;
        switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (const QTreeWidgetItem* row = currentItem()) {
                panel_.workspace_->activate(icon_of(*row));
            }
            return;
        case Qt::Key_F2:
            if (const QTreeWidgetItem* row = currentItem()) {
                panel_.start_rename(icon_of(*row));
            }
            return;
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            icons.remove(selected_or_current());
            return;
        case Qt::Key_D:
            if ((event->modifiers() & Qt::ControlModifier) != 0) {
                icons.set_selection(icons.duplicate(selected_or_current()));
                return;
            }
            break;
        case Qt::Key_Escape:
            if (!selectedItems().empty()) {
                clearSelection();
                return;
            }
            break;
        default:
            break;
        }
        QTreeWidget::keyPressEvent(event);
    }

  private:
    /// What the keys act on: the selected icons, or the current one while none is selected.
    [[nodiscard]] std::vector<ProcessIcons::Id> selected_or_current() const {
        std::vector<ProcessIcons::Id> ids = panel_.selected();
        if (ids.empty() && currentItem() != nullptr) {
            ids.push_back(icon_of(*currentItem()));
        }
        return ids;
    }

    ProcessIconPanel& panel_;
};

ProcessIconPanel::ProcessIconPanel(ProcessIconWorkspace& workspace, QWidget* parent)
    : QWidget(parent), workspace_(&workspace), icons_(&workspace.icons()) {
    setObjectName(QStringLiteral("process_icon_panel"));
    setAcceptDrops(true);
    content_ = new QWidget(this);
    header_ = new PanelHeader(tr("Process Icons"), Icon::chevron_left, content_);
    header_->setObjectName(QStringLiteral("process_icon_header"));
    header_->setToolTip(tr("Folds the process icons away."));
    // How many there are, quiet at the right of the header, as in that of the layers.
    header_->subject()->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QPalette count_colours = header_->subject()->palette();
    count_colours.setColor(QPalette::WindowText, muted_text_colour());
    header_->subject()->setPalette(count_colours);

    list_ = new List(*this);
    empty_label_ = empty_panel_line(tr("Drag a process here"), content_);
    empty_label_->setObjectName(QStringLiteral("process_icons_empty"));
    pages_ = new QStackedWidget(content_);
    pages_->addWidget(empty_label_);
    pages_->addWidget(list_);

    auto* content_layout = new QVBoxLayout(content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(spacing::tight);
    content_layout->addWidget(header_);
    content_layout->addWidget(pages_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(content_);
    drop_mark_ = new DropMark(this);

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(icons_, &ProcessIcons::changed, this, &ProcessIconPanel::update_rows);
    connect(icons_, &ProcessIcons::selection_changed, this, &ProcessIconPanel::update_selection);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (!updating_ && icons_) {
            const QScopedValueRollback choosing(choosing_, true);
            const std::vector<ProcessIcons::Id> chosen = selected();
            icons_->set_selection(chosen);
            // The keys on the workspace act on the current icon there: on what is chosen here.
            if (workspace_ && !chosen.empty()) {
                const QTreeWidgetItem* current = list_->currentItem();
                workspace_->layer().set_current(current != nullptr && current->isSelected()
                                                    ? icon_of(*current)
                                                    : chosen.front());
            }
        }
    });
    connect(list_, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* row) {
        if (workspace_) {
            workspace_->activate(icon_of(*row));
        }
    });
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* row, int column) {
        if (!updating_ && column == name_column) {
            take_name(row);
        }
    });
    update_rows();
}

void ProcessIconPanel::set_drag_runner(DragRunner runner) { drag_runner() = std::move(runner); }

bool ProcessIconPanel::takes(const QDropEvent& event) const {
    return workspace_ && !workspace_->layer().dragging() &&
           ProcessIconLayer::accepts(*event.mimeData());
}

void ProcessIconPanel::drag_over(QDropEvent& event) {
    if (!takes(event)) {
        // Its own rows too: what they can be dropped on is in the status line already.
        event.ignore();
        return;
    }
    event.setDropAction(Qt::CopyAction);
    event.accept();
    if (drop_mark_->isHidden()) {
        drop_mark_->setGeometry(rect());
        drop_mark_->show();
        drop_mark_->raise();
        emit explanation_changed(tr("Drop to add it to the process icons."));
    }
}

void ProcessIconPanel::end_drop_mark() {
    if (!drop_mark_->isHidden()) {
        drop_mark_->hide();
        emit explanation_changed({});
    }
}

void ProcessIconPanel::dragEnterEvent(QDragEnterEvent* event) { drag_over(*event); }

void ProcessIconPanel::dragMoveEvent(QDragMoveEvent* event) { drag_over(*event); }

void ProcessIconPanel::dragLeaveEvent(QDragLeaveEvent* event) {
    end_drop_mark();
    QWidget::dragLeaveEvent(event);
}

void ProcessIconPanel::dropEvent(QDropEvent* event) {
    drag_over(*event);
    end_drop_mark();
    // In a free place: where the pointer is says nothing about the workspace.
    if (event->isAccepted() && !workspace_->layer().drop(*event->mimeData(), std::nullopt, false)) {
        event->ignore();
    }
}

void ProcessIconPanel::contextMenuEvent(QContextMenuEvent* event) {
    // While there are no rows: the menu of the background, which loads icons from a file.
    if (workspace_ && !list_->isVisible()) {
        popup_menu({}, event->globalPos());
    }
}

void ProcessIconPanel::popup_menu(const std::vector<ProcessIcons::Id>& ids, QPoint at) {
    QMenu* menu = workspace_->context_menu(
        ids, [panel = QPointer<ProcessIconPanel>(this)](ProcessIcons::Id id) {
            if (panel) {
                panel->start_rename(id);
            }
        });
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(at);
}

void ProcessIconPanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    content_->setVisible(expanded);
    emit expanded_changed(expanded);
}

QTreeWidget* ProcessIconPanel::list() const noexcept { return list_; }

QSize ProcessIconPanel::sizeHint() const {
    return {ToolPanelMeasures::default_width, usual_height};
}

ProcessIcons::Id ProcessIconPanel::icon_of(const QTreeWidgetItem& row) {
    return row.data(name_column, id_role).toULongLong();
}

std::vector<ProcessIcons::Id> ProcessIconPanel::rows() const {
    std::vector<ProcessIcons::Id> ids;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        ids.push_back(icon_of(*list_->topLevelItem(i)));
    }
    return ids;
}

std::vector<ProcessIcons::Id> ProcessIconPanel::selected() const {
    std::vector<ProcessIcons::Id> ids;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        if (const QTreeWidgetItem* row = list_->topLevelItem(i); row->isSelected()) {
            ids.push_back(icon_of(*row));
        }
    }
    return ids;
}

QTreeWidgetItem* ProcessIconPanel::row_of(ProcessIcons::Id id) const {
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        if (QTreeWidgetItem* row = list_->topLevelItem(i); icon_of(*row) == id) {
            return row;
        }
    }
    return nullptr;
}

void ProcessIconPanel::start_rename(ProcessIcons::Id id) {
    if (QTreeWidgetItem* row = row_of(id)) {
        list_->setCurrentItem(row, name_column, QItemSelectionModel::NoUpdate);
        list_->editItem(row, name_column);
    }
}

void ProcessIconPanel::take_name(QTreeWidgetItem* row) {
    const ProcessIcons::Id id = icon_of(*row);
    if (!icons_) {
        return;
    }
    // An empty name is refused; the row then shows the name the icon has, and a name that was
    // cleaned as it is now.
    icons_->rename(id, row->text(name_column));
    update_rows();
}

void ProcessIconPanel::update_rows() {
    if (!icons_) {
        return;
    }
    {
        const QScopedValueRollback updating(updating_, true);
        for (int i = list_->topLevelItemCount(); i-- > 0;) {
            QTreeWidgetItem* row = list_->topLevelItem(i);
            if (icons_->find(icon_of(*row)) != nullptr) {
                continue;
            }
            if (row == list_->currentItem()) {
                // Qt would make the next row the current one, and Delete pressed again would
                // delete an icon that was never selected.
                list_->setCurrentItem(nullptr, name_column, QItemSelectionModel::NoUpdate);
            }
            delete list_->takeTopLevelItem(i);
        }
        int place = 0;
        bool sorted = true;
        for (const ProcessIcons::Id id : icons_->in_reading_order()) {
            const ProcessIcon& icon = icons_->find(id)->icon;
            QTreeWidgetItem* row = row_of(id);
            // A new row is filled before it goes into the list, which would otherwise read the
            // names anew and lose the text of one that is being edited.
            std::unique_ptr<Row> added;
            if (row == nullptr) {
                added = std::make_unique<Row>();
                row = added.get();
                row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable |
                              Qt::ItemIsDragEnabled);
                row->setData(name_column, id_role, QVariant::fromValue(qulonglong{id}));
                row->setIcon(name_column, process_symbol_icon(icon.identifier()));
            }
            set_text(*row, name_column, icon.name);
            set_text(*row, process_column, icon.name == icon.label() ? QString() : icon.label());
            const QString tip = process_icon_tip(icon);
            for (int column = name_column; column < column_count; ++column) {
                if (row->toolTip(column) != tip) {
                    row->setToolTip(column, tip);
                }
            }
            if (row->data(order_column, place_role) != place) {
                row->setData(order_column, place_role, place);
            }
            if (added) {
                list_->addTopLevelItem(added.release());
            }
            sorted = sorted && list_->indexOfTopLevelItem(row) == place;
            ++place;
        }
        if (!sorted) {
            list_->sortItems(order_column, Qt::AscendingOrder);
        }
        list_->share_width();
        header_->subject()->setText(place > 0 ? QString::number(place) : QString());
        pages_->setCurrentWidget(place > 0 ? static_cast<QWidget*>(list_) : empty_label_);
    }
    // The order of the selected ones may be another one now, and new rows may be selected.
    update_selection();
}

void ProcessIconPanel::update_selection() {
    if (!icons_) {
        return;
    }
    const QScopedValueRollback updating(updating_, true);
    const std::vector<ProcessIcons::Id> chosen = icons_->in_reading_order(icons_->selection());
    const std::set<ProcessIcons::Id> set(chosen.begin(), chosen.end());
    // The keys act on the current row: after a choice on the workspace, on one of the chosen, from
    // which Shift and the arrow keys then go on. A choice in the list leaves the current row, and
    // with it the list, where it is; so does an open editor, which would close.
    const QTreeWidgetItem* current = list_->currentItem();
    if (!choosing_ && !list_->editing() && !chosen.empty() &&
        (current == nullptr || !set.contains(icon_of(*current)))) {
        list_->setCurrentIndex(list_->indexFromItem(row_of(chosen.front())));
    }
    int number = 0;
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = list_->topLevelItem(i);
        const bool is_chosen = set.contains(icon_of(*row));
        // Selecting what is selected already would end a range that Shift goes on with.
        if (row->isSelected() != is_chosen) {
            row->setSelected(is_chosen);
        }
        number += is_chosen ? 1 : 0;
        set_text(*row, order_column,
                 is_chosen && chosen.size() > 1 ? QString::number(number) : QString());
    }
}

} // namespace starbench::app
