// SPDX-License-Identifier: GPL-3.0-or-later

#include "tool_panel_settings.h"

#include "file_io.h"
#include "list_rows.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "section_title.h"
#include "spacing.h"
#include "style.h"

#include <QBrush>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <string_view>

namespace starbench::app {

namespace {

/// The identifier of the process or command of a row.
constexpr int entry_role = Qt::UserRole + 1;

/// The least height of the list, which grows with the dialog.
constexpr int least_list_height = 240;

/// The row of a group's title, which looks as section titles do (section_title.h). Its box
/// follows those of its entries, and sets them.
class GroupTitle final : public QTreeWidgetItem {
  public:
    GroupTitle(QTreeWidget* list, const QString& title) : QTreeWidgetItem(list, {title}) {
        setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                 Qt::ItemIsAutoTristate);
    }

    [[nodiscard]] QVariant data(int column, int role) const override {
        // Asked for as the row is drawn, so that both follow the theme and the font.
        if (role == Qt::ForegroundRole) {
            return QBrush(secondary_text_colour());
        }
        if (role == Qt::FontRole && treeWidget() != nullptr) {
            return section_title_font(treeWidget()->font());
        }
        return QTreeWidgetItem::data(column, role);
    }
};

} // namespace

ToolPanelSettings::ToolPanelSettings(QSettings& store, QWidget* parent)
    : QWidget(parent), store_(store) {
    setObjectName(QStringLiteral("tool_panel_settings"));

    auto* text = new QLabel(
        tr("The tool panel lists the processes with a tick, also under Favourites and Recently "
           "used. The others stay within reach through its search and the menus."),
        this);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);

    list_ = new QTreeWidget(this);
    list_->setObjectName(QStringLiteral("tool_panel_shown"));
    list_->setHeaderHidden(true);
    list_->setUniformRowHeights(true);
    list_->setMinimumHeight(least_list_height);
    use_list_rows(*list_);

    const HiddenProcesses hidden(store_);
    for (const CatalogueGroup& group : catalogue_groups(listed_processes(), catalogue_commands())) {
        auto* title = new GroupTitle(list_, group.title);
        title->setToolTip(0, tr("The box shows or hides the whole group."));
        for (const CatalogueEntry& entry : group.entries) {
            auto* item = new QTreeWidgetItem(title, {entry.label()});
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setData(0, entry_role, to_qstring(entry.identifier()));
            item->setIcon(0, process_symbol_icon(entry.identifier()));
            item->setToolTip(0, entry.summary());
            item->setCheckState(0, hidden.contains(entry) ? Qt::Unchecked : Qt::Checked);
        }
        title->setExpanded(true);
    }

    auto* all = new QPushButton(tr("Show All"), this);
    all->setObjectName(QStringLiteral("tool_panel_show_all"));
    all->setToolTip(tr("Ticks every process, so that the tool panel lists them all again."));
    connect(all, &QPushButton::clicked, this, &ToolPanelSettings::show_all);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing::related);
    layout->addWidget(text);
    layout->addWidget(list_, 1);
    layout->addWidget(all, 0, Qt::AlignLeft);
}

void ToolPanelSettings::store() {
    HiddenProcesses hidden(store_);
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* title = list_->topLevelItem(i);
        for (int j = 0; j < title->childCount(); ++j) {
            const QTreeWidgetItem* item = title->child(j);
            const QByteArray identifier = item->data(0, entry_role).toString().toUtf8();
            hidden.set_hidden(
                find_entry(std::string_view(identifier.constData(),
                                            static_cast<std::size_t>(identifier.size()))),
                item->checkState(0) == Qt::Unchecked);
        }
    }
}

void ToolPanelSettings::show_all() {
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        // With the title, all its entries.
        list_->topLevelItem(i)->setCheckState(0, Qt::Checked);
    }
}

} // namespace starbench::app
