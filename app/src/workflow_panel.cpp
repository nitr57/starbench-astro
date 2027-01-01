// SPDX-License-Identifier: GPL-3.0-or-later

#include "workflow_panel.h"

#include "command_icons.h"
#include "direct_processes.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "settings.h"
#include "spacing.h"
#include "steady_text.h"

#include <starbench/publication.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFile>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

namespace starbench::app {
namespace {

using namespace Qt::StringLiterals;

constexpr auto library_key = "workflow/templates"_L1;
constexpr int max_steps = 1024;
constexpr int max_bytes = 16 * 1024 * 1024;

QString new_id() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

QJsonObject workflow(const QString& name, const QJsonArray& items = {}) {
    return {{"format"_L1, "starbench-workflow"_L1},
            {"version"_L1, 1},
            {"name"_L1, name},
            {"steps"_L1, items}};
}

QByteArray encode(const QJsonObject& value) {
    return QJsonDocument(value).toJson(QJsonDocument::Compact);
}

bool valid(const QJsonObject& value, bool active_copy = false, QByteArray* encoded = nullptr) {
    if (value.value("format"_L1) != "starbench-workflow"_L1 ||
        value.value("version"_L1).toInt() != 1 || !value.value("steps"_L1).isArray() ||
        value.value("name"_L1).toString().trimmed().isEmpty())
        return false;
    const auto steps = value.value("steps"_L1).toArray();
    if (steps.size() > max_steps)
        return false;
    const auto bytes = encode(value);
    if (bytes.size() > max_bytes)
        return false;
    QSet<QString> ids;
    for (const auto& entry : steps) {
        const auto step = entry.toObject();
        if (step.value("name"_L1).toString().trimmed().isEmpty() ||
            (step.contains("icon"_L1) && step.value("icon"_L1).toObject().empty()) ||
            (step.contains("action"_L1) && step.value("action"_L1) != "duplicate"_L1)) {
            return false;
        }
        if (active_copy) {
            const auto id = step.value("id"_L1).toString();
            if (id.isEmpty() || ids.contains(id))
                return false;
            ids.insert(id);
        }
    }
    if (encoded)
        *encoded = bytes;
    return true;
}

QJsonObject icon_data(const ProcessIcon& icon) {
    const auto written = write_process_icons_within_limits({&icon, 1});
    return QJsonDocument::fromJson(written.text).object();
}

QJsonObject process_step(const ProcessIcon& icon) {
    return {{"name"_L1, icon.name}, {"icon"_L1, icon_data(icon)}};
}

/// The process of a step that always acts on every layer (ProcessDeclaration::every_layer): such
/// a step has no target, and one that it was given is ignored. Null for every other step.
const Process* every_layer_process(const QJsonObject& step) {
    const auto payload = step.value(step.contains("draft"_L1) ? "draft"_L1 : "icon"_L1).toObject();
    if (payload.empty())
        return nullptr;
    const auto read = read_process_icons(encode(payload));
    if (read.icons.size() != 1)
        return nullptr;
    const Process* process = read.icons.front().process;
    return process != nullptr && process->declaration().every_layer ? process : nullptr;
}

QJsonObject as_template(QJsonObject value) {
    QJsonArray result;
    for (auto item : value.value("steps"_L1).toArray()) {
        auto step = item.toObject();
        for (auto key : {"id"_L1, "state"_L1, "layer"_L1, "draft"_L1})
            step.remove(key);
        result.append(step);
    }
    value.insert("steps"_L1, result);
    return value;
}

class WorkflowList final : public QTreeWidget {
  public:
    using QTreeWidget::QTreeWidget;
    std::function<void(int, int)> move_step;
    std::function<void(const ProcessIcon&)> add;

  protected:
    bool accepts(const QDropEvent& event) const {
        return event.source() == this ||
               event.mimeData()->hasFormat(QLatin1String(process_mime_type)) ||
               event.mimeData()->hasFormat(QLatin1String(process_icon_mime_type));
    }

    void dragEnterEvent(QDragEnterEvent* event) override {
        if (accepts(*event))
            event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (accepts(*event))
            event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override {
        if (!accepts(*event))
            return;
        if (event->source() == this) {
            auto* target = itemAt(event->position().toPoint());
            if (!currentItem() || !currentItem()->parent())
                return;
            if (target && !target->parent())
                target = target->child(0);
            move_step(currentItem()->data(0, Qt::UserRole).toInt(),
                      target ? target->data(0, Qt::UserRole).toInt() : max_steps);
        } else {
            const auto& mime = *event->mimeData();
            if (mime.hasFormat(QLatin1String(process_icon_mime_type))) {
                const auto read =
                    read_process_icons(mime.data(QLatin1String(process_icon_mime_type)));
                for (const auto& icon : read.icons)
                    add(icon);
            } else {
                const auto id = mime.data(QLatin1String(process_mime_type)).toStdString();
                if (const auto* process = find_process(id))
                    add(ProcessIcon::with_defaults(*process));
                else if (const auto* command = find_icon_command(id))
                    add(ProcessIcon::with_defaults(*command));
            }
        }
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
};

} // namespace

WorkflowPanel::WorkflowPanel(MainWindow& window)
    : GuidedPanel(window, tr("Workflows"), QStringLiteral("workflow_dock"),
                  tr("Folds the workflow away."), QSize(284, 440)) {
    auto* layout = new QVBoxLayout(this);
    const int pad = spacing::panel_padding;
    layout->setContentsMargins(pad, pad, pad, pad);
    layout->setSpacing(spacing::related);
    auto* top = new QHBoxLayout;
    choice_ = new QComboBox(this);
    choice_->setObjectName(QStringLiteral("workflow_library"));
    choice_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    top->addWidget(choice_, 1);
    menu_ = new QToolButton(this);
    menu_->setText(QStringLiteral("…"));
    menu_->setToolTip(tr("Edit and share workflows"));
    menu_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(menu_);
    menu_->setMenu(menu);
    top->addWidget(menu_);
    layout->addLayout(top);
    progress_ = new SteadyText(this);
    layout->addWidget(progress_);
    layout->addWidget(steps_);
    auto* tree = new WorkflowList(this);
    list_ = tree;
    tree->setObjectName(QStringLiteral("workflow_steps"));
    tree->setHeaderHidden(true);
    tree->setDragDropMode(QAbstractItemView::DragDrop);
    tree->setDefaultDropAction(Qt::CopyAction);
    tree->setDragEnabled(true);
    tree->setAcceptDrops(true);
    tree->setExpandsOnDoubleClick(true);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->move_step = [this](int from, int to) {
        if (from < 0 || from >= items_.size())
            return;
        auto item = items_.takeAt(from).toObject();
        to = std::min(to, static_cast<int>(items_.size()));
        if (!items_.empty())
            item.insert("group"_L1, items_.at(std::min(to, static_cast<int>(items_.size()) - 1))
                                        .toObject()
                                        .value("group"_L1));
        items_.insert(to, item);
        store(to);
    };
    tree->add = [this](const ProcessIcon& icon) { append_icon(icon); };
    layout->addWidget(tree, 1);
    note_ = new SteadyText(this);
    note_->set_least_lines(3);
    layout->addWidget(note_);
    auto* actions = new QHBoxLayout;
    open_ = new QPushButton(tr("Open"), this);
    open_->setObjectName(QStringLiteral("workflow_open"));
    skip_ = new QPushButton(tr("Skip"), this);
    skip_->setObjectName(QStringLiteral("workflow_skip"));
    actions->addWidget(open_, 1);
    actions->addWidget(skip_);
    layout->addLayout(actions);
    menu->addAction(tr("New Workflow…"), this, [this] {
        QPointer<ImageSession> source = session();
        auto name = QInputDialog::getText(this, tr("New Workflow"), tr("Name")).trimmed();
        if (!name.isEmpty() && source && source == session())
            start(workflow(name));
    });
    menu->addAction(tr("From History…"), this, &WorkflowPanel::from_history);
    menu->addAction(tr("Add Manual Step…"), this, [this] { edit(-1); });
    menu->addAction(tr("Add Layer Copy"), this, [this] {
        insert({{"action"_L1, "duplicate"_L1}, {"name"_L1, tr("Duplicate layer")}});
    });
    menu->addAction(tr("Edit Step…"), this, [this] { edit(current()); });
    menu->addAction(tr("Save as Template…"), this, &WorkflowPanel::save_template);
    menu->addAction(tr("Delete Template…"), this, [this] {
        auto& settings = window_.settings().store();
        auto custom = settings.value(library_key).toMap();
        if (custom.empty()) {
            note_->setText(tr("No personal templates yet."));
            return;
        }
        const auto key = QInputDialog::getItem(this, tr("Delete Template"), tr("Template"),
                                               custom.keys(), 0, false);
        if (!key.isEmpty() &&
            QMessageBox::question(this, tr("Delete Template"), tr("Delete the selected template?"),
                                  QMessageBox::Yes | QMessageBox::Cancel,
                                  QMessageBox::Cancel) == QMessageBox::Yes) {
            custom.remove(key);
            settings.setValue(library_key, custom);
            library();
            refresh();
        }
    });
    menu->addAction(tr("Import…"), this, [this] { transfer(false); });
    menu->addAction(tr("Export…"), this, [this] { transfer(true); });
    menu->addAction(tr("Remove Workflow…"), this, [this] {
        QPointer<ImageSession> source = session();
        if (source &&
            QMessageBox::question(this, tr("Remove Workflow"),
                                  tr("Remove the workflow from this image? The image and its "
                                     "history stay unchanged."),
                                  QMessageBox::Yes | QMessageBox::Cancel,
                                  QMessageBox::Cancel) == QMessageBox::Yes &&
            source && source == session())
            source->set_workflow({});
    });
    connect(tree, &QTreeWidget::customContextMenuRequested, this, [this](QPoint point) {
        auto* entry = list_->itemAt(point);
        if (!entry || !entry->parent())
            return;
        list_->setCurrentItem(entry);
        const int i = current();
        QMenu options(this);
        options.addAction(tr("Edit Step…"), this, [this, i] { edit(i); });
        if (items_.at(i).toObject().contains("draft"_L1)) {
            options.addAction(tr("Use Current Settings for Template"), this, [this, i] {
                auto step = items_.at(i).toObject();
                step.insert("icon"_L1, step.take("draft"_L1));
                items_.replace(i, step);
                store(i);
            });
        }
        options.addAction(tr("Mark Done"), this, [this, i] { mark(i, QStringLiteral("done")); });
        options.addAction(tr("Reopen Step"), this, [this, i] { mark(i, {}); });
        options.addAction(tr("Remove Step"), this, [this, i] {
            items_.removeAt(i);
            store();
        });
        connect(session(), &ImageSession::history_changed, &options, &QMenu::close);
        connect(&window_, &MainWindow::active_image_changed, &options, &QMenu::close);
        options.exec(list_->viewport()->mapToGlobal(point));
    });
    connect(tree, &QTreeWidget::currentItemChanged, this, [this] { select(); });
    connect(tree, &QTreeWidget::itemActivated, this, [this] {
        if (current() >= 0)
            run(current());
    });
    connect(open_, &QPushButton::clicked, this, [this] { run(current()); });
    connect(skip_, &QPushButton::clicked, this,
            [this] { mark(current(), QStringLiteral("skip")); });
    connect(choice_, &QComboBox::activated, this, [this](int index) {
        if (index > 0)
            start(choice_->itemData(index).toJsonObject());
    });
    connect(&window, &MainWindow::active_image_changed, this, [this](ImageWindow* image) {
        bind(image);
        refresh();
    });
    install(QSize(284, 440));
    bind(window.active_image_window());
    library();
    refresh();
}

ImageSession* WorkflowPanel::session() const { return active() ? &image_->session() : nullptr; }

void WorkflowPanel::library() {
    choice_->clear();
    choice_->addItem(tr("Choose a workflow"));
    auto add = [this](const QString& name,
                      std::initializer_list<std::pair<QString, const char*>> processes) {
        QJsonArray rows;
        for (const auto& [group, id] : processes) {
            if (const auto* process = find_process(id)) {
                auto row = process_step(ProcessIcon::with_defaults(*process));
                row.insert("group"_L1, group);
                rows.append(row);
            }
        }
        choice_->addItem(name, workflow(name, rows));
    };
    const auto linear = tr("Linear");
    const auto stretch = tr("Stretch");
    const auto finish = tr("Finishing");
    add(tr("From stack to picture"), {{linear, "crop"},
                                      {linear, "gradient_removal"},
                                      {stretch, "statistical_stretch"},
                                      {finish, "curves"},
                                      {finish, "saturation"}});
    add(tr("RGB galaxies"), {{linear, "gradient_removal"},
                             {linear, "colour_balance"},
                             {stretch, "statistical_stretch"},
                             {finish, "dynamic_range_compression"},
                             {finish, "curves"},
                             {finish, "saturation"}});
    add(tr("Narrowband colours"), {{linear, "colour_balance"},
                                   {stretch, "statistical_stretch"},
                                   {finish, "green_cast_removal"},
                                   {finish, "curves"},
                                   {finish, "saturation"}});
    add(tr("Stars"), {{stretch, "star_stretch"}, {finish, "saturation"}});
    auto custom = window_.settings().store().value(library_key).toMap();
    if (!custom.empty())
        choice_->insertSeparator(choice_->count());
    for (auto it = custom.cbegin(); it != custom.cend(); ++it) {
        const auto value = QJsonDocument::fromJson(it.value().toByteArray()).object();
        if (valid(value))
            choice_->addItem(it.key(), value);
    }
}

void WorkflowPanel::start(QJsonObject value, bool from_document) {
    QPointer<ImageSession> source = session();
    if (!source || source->busy() || !valid(value)) {
        choice_->setCurrentIndex(0);
        return;
    }
    if (!source->document().archive().workflow.empty() &&
        QMessageBox::question(
            this, tr("Change Workflow"),
            tr("Replace this image’s workflow and its progress? Saved templates stay unchanged."),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
        choice_->setCurrentIndex(0);
        return;
    }
    if (!source || session() != source || source->busy()) {
        choice_->setCurrentIndex(0);
        return;
    }
    workflow_ = from_document ? value : as_template(value);
    items_ = {};
    for (const auto& row : workflow_.value("steps"_L1).toArray()) {
        auto step = row.toObject();
        step.insert("id"_L1, new_id());
        items_.append(step);
    }
    store();
}

int WorkflowPanel::current() const {
    auto* entry = list_->currentItem();
    return entry && entry->parent() ? entry->data(0, Qt::UserRole).toInt() : -1;
}

void WorkflowPanel::refresh() {
    auto* source = session();
    const bool ready = source && !source->busy();
    menu_->setEnabled(ready);
    choice_->setEnabled(ready);
    list_->setEnabled(ready);
    choice_->setCurrentIndex(0);
    const auto bytes =
        source ? QByteArray::fromStdString(source->document().archive().workflow) : QByteArray();
    workflow_ = QJsonDocument::fromJson(bytes).object();
    const bool recognised = valid(workflow_, true);
    if (!recognised)
        workflow_ = {};
    choice_->setItemText(0, recognised ? workflow_.value("name"_L1).toString()
                                       : tr("Choose a workflow"));
    auto* old = list_->currentItem();
    const QString selected =
        old && last_ == source ? old->data(0, Qt::UserRole + 1).toString() : QString();
    QSet<QString> folded;
    if (last_ == source) {
        for (int i = 0; i < list_->topLevelItemCount(); ++i) {
            const auto* group = list_->topLevelItem(i);
            if (!group->isExpanded())
                folded.insert(group->text(0));
        }
    }
    last_ = source;
    items_ = workflow_.value("steps"_L1).toArray();
    complete_.clear();
    if (source && recognised) {
        const auto& doc = source->document();
        const auto read = [this](const auto& entries) {
            for (const auto& entry : entries) {
                if (!entry.workflow_step.empty())
                    complete_.insert(to_qstring(entry.workflow_step));
            }
        };
        read(doc.archive().steps);
        read(doc.history().first(doc.history_position()));
    }
    list_->clear();
    QTreeWidgetItem* section = nullptr;
    QTreeWidgetItem* first = nullptr;
    QTreeWidgetItem* keep = nullptr;
    int count = 0;
    for (int i = 0; i < items_.size(); ++i) {
        const auto step = items_.at(i).toObject();
        const auto group = step.value("group"_L1).toString(tr("Steps"));
        if (!section || section->text(0) != group) {
            section = new QTreeWidgetItem(list_, {group});
            section->setFlags(Qt::ItemIsEnabled);
            section->setExpanded(!folded.contains(group));
        }
        const auto id = step.value("id"_L1).toString();
        const bool skip = step.value("state"_L1) == "skip"_L1;
        if (skip || step.value("state"_L1) == "done"_L1)
            complete_.insert(id);
        const bool done = complete_.contains(id);
        if (done)
            ++count;
        const QString mark = skip   ? QStringLiteral("–  ")
                             : done ? QStringLiteral("✓  ")
                                    : QStringLiteral("○  ");
        auto* row = new QTreeWidgetItem(section, {mark + step.value("name"_L1).toString()});
        row->setData(0, Qt::UserRole, i);
        row->setData(0, Qt::UserRole + 1, id);
        row->setToolTip(0, step.value("note"_L1).toString());
        if (!done && !first)
            first = row;
        if (!done && selected == id)
            keep = row;
    }
    set_progress(count, static_cast<int>(items_.size()));
    progress_->setText(source
                           ? tr("%1 · %2 of %3").arg(source->name()).arg(count).arg(items_.size())
                           : tr("Open an image to start."));
    if (keep || first) {
        auto* next = keep ? keep : first;
        next->parent()->setExpanded(true);
        list_->setCurrentItem(next);
    }
    select();
    if (!recognised && !bytes.isEmpty()) {
        list_->setEnabled(false);
        note_->setText(tr("This workflow cannot be read."));
    }
}

void WorkflowPanel::select() {
    const int i = current();
    const bool ok = session() && !session()->busy() && i >= 0 && i < items_.size();
    open_->setEnabled(ok);
    skip_->setEnabled(ok);
    if (i < 0 || i >= items_.size()) {
        note_->setText(items_.empty() ? tr("Choose a template or drag processes and icons here.")
                                      : tr("All steps completed or skipped."));
        return;
    }
    const auto step = items_.at(i).toObject();
    const bool manual = !step.contains("icon"_L1) && !step.contains("action"_L1);
    open_->setText(manual ? tr("Done") : tr("Open"));
    if (step.contains("action"_L1))
        open_->setText(tr("Apply"));
    QStringList lines;
    if (step.value("optional"_L1).toBool())
        lines << tr("Optional");
    if (auto* source = session()) {
        const auto& doc = source->document();
        const auto layer = step.value("layer"_L1).toString();
        const auto name = step.value("target"_L1).toString();
        if (every_layer_process(step) != nullptr) {
            lines << tr("Target: %1")
                         .arg(doc.pixel_layers().size() > 1 ? all_layers_text(doc, true)
                                                            : source->name());
        } else if (step.contains("target"_L1) || step.value("mask"_L1).toBool()) {
            std::optional<QString> match;
            for (std::size_t n = 0; n < doc.layer_count(); ++n) {
                const auto& item = doc.layer_at(n);
                if ((!layer.isEmpty() &&
                     layer == QString::number(static_cast<qulonglong>(item.id()))) ||
                    (layer.isEmpty() && name == to_qstring(item.name()))) {
                    if (match || (step.value("mask"_L1).toBool() && !item.mask())) {
                        match.reset();
                        break;
                    }
                    match =
                        item.name().empty() ? tr("Layer %1").arg(n + 1) : to_qstring(item.name());
                }
            }
            lines << (!match                           ? tr("Choose a target for %1.").arg(name)
                      : step.value("mask"_L1).toBool() ? tr("Mask of %1").arg(*match)
                                                       : tr("Target: %1").arg(*match));
        } else if (!manual)
            lines << tr("Target: %1").arg(target_name(doc).value_or(source->name()));
    }
    lines << step.value("note"_L1).toString();
    note_->setText(lines.join(QLatin1Char('\n')));
}

void WorkflowPanel::store(int selected, bool draft) {
    auto* source = session();
    if (!source || source->busy())
        return;
    if (workflow_.empty())
        workflow_ = workflow(tr("My workflow"));
    workflow_.insert("steps"_L1, items_);
    QByteArray bytes;
    if (!valid(workflow_, true, &bytes)) {
        refresh();
        note_->setText(tr("This workflow is too large or contains an invalid step."));
        return;
    }
    source->set_workflow(bytes.toStdString(), draft);
    if (selected >= 0) {
        for (int i = 0; i < list_->topLevelItemCount(); ++i) {
            auto* section = list_->topLevelItem(i);
            for (int j = 0; j < section->childCount(); ++j) {
                auto* item = section->child(j);
                if (item->data(0, Qt::UserRole).toInt() == selected)
                    list_->setCurrentItem(item);
            }
        }
    }
}

void WorkflowPanel::mark(int i, const QString& state) {
    if (i < 0 || i >= items_.size())
        return;
    auto item = items_.at(i).toObject();
    item.insert("state"_L1, state);
    if (state.isEmpty()) {
        item.insert("id"_L1, new_id());
    }
    items_.replace(i, item);
    store();
}

void WorkflowPanel::insert(QJsonObject item) {
    item.insert("id"_L1, new_id());
    if (!item.contains("group"_L1) && current() >= 0)
        item.insert("group"_L1, items_.at(current()).toObject().value("group"_L1));
    items_.append(item);
    store(static_cast<int>(items_.size()) - 1);
}

void WorkflowPanel::append_icon(const ProcessIcon& icon) {
    const auto step = process_step(icon);
    if (step.value("icon"_L1).toObject().empty()) {
        note_->setText(tr("This icon cannot be saved."));
        return;
    }
    insert(step);
}

void WorkflowPanel::edit(int i) {
    QPointer<ImageSession> source = session();
    if (!source || i >= items_.size())
        return;
    auto item = i < 0 ? QJsonObject() : items_.at(i).toObject();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Workflow Step"));
    auto* layout = new QFormLayout(&dialog);
    auto* name = new QLineEdit(item.value("name"_L1).toString(), &dialog);
    auto* group = new QComboBox(&dialog);
    group->setEditable(true);
    group->addItem(tr("Steps"));
    for (const auto& step : items_) {
        const auto text = step.toObject().value("group"_L1).toString();
        if (!text.isEmpty() && group->findText(text) < 0)
            group->addItem(text);
    }
    group->setCurrentText(item.value("group"_L1).toString(tr("Steps")));
    auto* note = new QPlainTextEdit(item.value("note"_L1).toString(), &dialog);
    auto* optional = new QCheckBox(tr("Optional"), &dialog);
    optional->setChecked(item.value("optional"_L1).toBool());
    auto* target = new QComboBox(&dialog);
    target->addItem(tr("Active target"));
    const auto& doc = source->document();
    int match = 0;
    for (std::size_t n = 0; n < doc.layer_count(); ++n) {
        const auto& layer = doc.layer_at(n);
        const auto id = QString::number(static_cast<qulonglong>(layer.id()));
        target->addItem(to_qstring(layer.name()), id);
        if (item.value("layer"_L1) == id ||
            (!item.contains("layer"_L1) && item.value("target"_L1) == to_qstring(layer.name()))) {
            match = match == 0 ? target->count() - 1 : -1;
        }
    }
    // Accepting an edit must not silently rebind a missing or ambiguous target.
    if (item.contains("layer"_L1) || item.contains("target"_L1) || item.value("mask"_L1).toBool()) {
        target->setPlaceholderText(tr("Original target unavailable"));
        target->setCurrentIndex(match > 0 ? match : -1);
    }
    auto* mask = new QCheckBox(tr("Use this layer’s mask"), &dialog);
    mask->setChecked(item.value("mask"_L1).toBool());
    mask->setEnabled(target->currentIndex() > 0);
    connect(target, &QComboBox::currentIndexChanged, mask,
            [mask](int index) { mask->setEnabled(index > 0); });
    if (const Process* process = every_layer_process(item)) {
        target->clear();
        target->addItem(all_layers_text(doc));
        target->setCurrentIndex(0);
        target->setEnabled(false);
        target->setToolTip(tr("%1 always acts on every layer, so the step has no target.")
                               .arg(to_qstring(process->declaration().label)));
        mask->setChecked(false);
        mask->setToolTip(target->toolTip());
    }
    layout->addRow(tr("Name"), name);
    layout->addRow(tr("Group"), group);
    layout->addRow(tr("Target"), target);
    layout->addRow(mask);
    layout->addRow(tr("Note"), note);
    layout->addRow(optional);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(&window_, &MainWindow::active_image_changed, &dialog, &QDialog::reject);
    connect(source, &ImageSession::history_changed, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || !source || source != session() ||
        name->text().trimmed().isEmpty())
        return;
    item.insert("name"_L1, name->text().trimmed());
    item.insert("group"_L1,
                group->currentText().trimmed().isEmpty() ? tr("Steps") : group->currentText());
    item.insert("note"_L1, note->toPlainText());
    item.insert("optional"_L1, optional->isChecked());
    if (target->currentIndex() > 0) {
        item.insert("target"_L1, target->currentText());
        item.insert("layer"_L1, target->currentData().toString());
        item.insert("mask"_L1, mask->isChecked());
    } else if (target->currentIndex() == 0) {
        item.remove("target"_L1);
        item.remove("layer"_L1);
        item.remove("mask"_L1);
    }
    if (i < 0)
        insert(item);
    else {
        items_.replace(i, item);
        store(i);
    }
}

void WorkflowPanel::run(int i) {
    auto* source = session();
    if (!source || source->busy() || i < 0 || i >= items_.size())
        return;
    const auto item = items_.at(i).toObject();
    const auto id = item.value("id"_L1).toString();
    const auto& doc = source->document();
    const auto name = item.value("target"_L1).toString();
    std::optional<Target> target;
    // An explicitly unnamed layer is still a target, including for mask edits.
    if (every_layer_process(item) == nullptr &&
        (item.contains("target"_L1) || item.value("mask"_L1).toBool())) {
        const auto key = item.value("layer"_L1).toString();
        const bool mask = item.value("mask"_L1).toBool();
        for (std::size_t n = 0; n < doc.layer_count(); ++n) {
            const auto& layer = doc.layer_at(n);
            if (key.isEmpty() ? name == to_qstring(layer.name())
                              : key == QString::number(static_cast<qulonglong>(layer.id()))) {
                if (target || (mask && !layer.mask())) {
                    target.reset();
                    break;
                }
                target = Target{layer.id(), mask ? TargetPart::mask : TargetPart::pixels};
            }
        }
        if (!target || !source->set_active_layer(this, target->layer, mask)) {
            edit(i);
            return;
        }
    }
    if (item.value("action"_L1) == "duplicate"_L1) {
        source->guide_step(this, "duplicate", id.toStdString(), {});
        source->duplicate_layer(this, doc.active_layer());
        return;
    }
    if (!item.contains("icon"_L1)) {
        mark(i, QStringLiteral("done"));
        return;
    }
    const auto payload = item.value(item.contains("draft"_L1) ? "draft"_L1 : "icon"_L1).toObject();
    const auto read = read_process_icons(encode(payload));
    if (read.icons.size() != 1 || !read.problems.empty()) {
        note_->setText(tr("The saved process or its settings are unavailable."));
        return;
    }
    const auto& icon = read.icons.front();
    if (!icon.process) {
        window_.process_icons().open_command(icon);
        note_->setText(tr("After completing the command, use Mark Done in the step menu."));
        return;
    }
    const auto& process = *icon.process;
    if (applies_at_once(process.declaration())) {
        if (QMessageBox::question(this, tr("Apply Process"),
                                  tr("Apply %1 to %2 now?")
                                      .arg(to_qstring(process.declaration().label), source->name()),
                                  QMessageBox::Yes | QMessageBox::Cancel,
                                  QMessageBox::Cancel) != QMessageBox::Yes ||
            source != session())
            return;
        auto& direct = window_.direct_processes();
        source->guide_step(&direct, process.declaration().identifier, id.toStdString(), target);
        direct.apply(process, *source);
        return;
    }
    auto* form = window_.open_process_window(process);
    form->set_pinned(false);
    form->set_pinned(true);
    if (target)
        form->require_workflow_target(*source, *target);
    ProcessIconWorkspace::load_into(*form, icon);
    window_.start_preview(*form);
    watch_step(form, source, id, target);
}

void WorkflowPanel::watch_step(ProcessWindow* form, ImageSession* source, const QString& id,
                               std::optional<Target> target) {
    connect(form, &ProcessWindow::method_replaced, this,
            [this, source = QPointer<ImageSession>(source), id, target](ProcessWindow* next) {
                if (source)
                    watch_step(next, source, id, target);
            });
    // Several guided process windows may be open for the same image. Bind the step
    // when its own window applies, after any draft changes in the other windows.
    connect(source, &ImageSession::step_started, form, [source, form, id, target](QObject* owner) {
        if (owner != form)
            return;
        const auto& document = source->document();
        const auto& archive = document.archive();
        const auto key = id.toStdString();
        const auto linked = [&](const HistoryStep& step) { return step.workflow_step == key; };
        if (std::ranges::any_of(archive.steps, linked) ||
            std::ranges::any_of(document.history().first(document.history_position()), linked))
            return;
        const auto active = QJsonDocument::fromJson(QByteArray::fromStdString(archive.workflow));
        for (const auto& entry : active.object().value("steps"_L1).toArray()) {
            const auto step = entry.toObject();
            if (step.value("id"_L1) == id && step.value("state"_L1).toString().isEmpty()) {
                source->guide_step(form, form->process().declaration().identifier, key, target);
                return;
            }
        }
    });
    const auto remember = [this, id, form, source = QPointer<ImageSession>(source)] {
        if (source && source == session() && form->target() == source &&
            !complete_.contains(id))
            remember_draft(id, form->keep_button()->icon());
    };
    // Keep live previews responsive during a drag. A click without a value change
    // must not create a draft, and keyboard and spin-box edits still commit immediately.
    const auto pending = std::make_shared<bool>(false);
    auto& parameters = form->form();
    for (auto* slider : parameters.findChildren<QSlider*>()) {
        connect(slider, &QSlider::sliderReleased, this, [pending, remember] {
            if (std::exchange(*pending, false))
                remember();
        });
    }
    connect(&parameters, &ParameterForm::changed, this, [pending, remember, form] {
        for (auto* slider : form->form().findChildren<QSlider*>()) {
            if (slider->isSliderDown()) {
                *pending = true;
                return;
            }
        }
        *pending = false;
        remember();
    });
}

void WorkflowPanel::remember_draft(const QString& id, const ProcessIcon& icon) {
    const auto payload = icon_data(icon);
    if (payload.empty() || !session() || session()->busy())
        return;
    for (int i = 0; i < items_.size(); ++i) {
        auto step = items_.at(i).toObject();
        if (step.value("id"_L1) != id)
            continue;
        if (step.value("draft"_L1).toObject() == payload)
            return;
        step.insert("draft"_L1, payload);
        items_.replace(i, step);
        store(-1, true);
        return;
    }
}

void WorkflowPanel::from_history() {
    QPointer<ImageSession> source = session();
    if (!source || source->busy())
        return;
    const auto steps = source->document().applied_steps();
    if (steps.empty()) {
        note_->setText(tr("No applied steps to import."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Workflow from History"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* title = new QLineEdit(tr("My workflow"), &dialog);
    layout->addWidget(title);
    auto* tree = new QTreeWidget(&dialog);
    tree->setHeaderLabel(tr("Include these steps"));
    layout->addWidget(tree);
    for (const auto& step : steps) {
        auto* row = new QTreeWidgetItem(tree, {to_qstring(step.description)});
        row->setCheckState(0, Qt::Checked);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(title, &QLineEdit::textChanged, buttons, [buttons](const QString& text) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || !source || source != session())
        return;
    // Older files could reuse a removed layer's identifier on reopening. Do not
    // attach an edit from before that removal to a different layer with the same id.
    std::map<LayerId, std::size_t> removed;
    for (std::size_t n = 0; n < steps.size(); ++n) {
        if (steps[n].kind == StepKind::remove_layer && steps[n].target)
            removed[steps[n].target->layer] = n;
    }
    QJsonArray rows;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        if (tree->topLevelItem(i)->checkState(0) != Qt::Checked)
            continue;
        const auto& step = steps[static_cast<std::size_t>(i)];
        QJsonObject row{{"name"_L1, to_qstring(step.description)}};
        if (step.process && !step.process->on_selection) {
            const auto* process = find_process(step.process->process);
            // An icon cannot say that all layers were chosen. A process that always takes them
            // needs nobody to say it.
            if (process != nullptr &&
                (!step.process->all_layers || process->declaration().every_layer)) {
                try {
                    auto icon = ProcessIcon::with_defaults(*process);
                    icon.parameters = step.process->parameter_set(*process);
                    icon.model = step.process->kept_model;
                    if (step.process->selection_combination) {
                        icon.combination = *step.process->selection_combination;
                        icon.mask_image = false;
                    }
                    const auto payload = icon_data(icon);
                    if (!payload.empty())
                        row.insert("icon"_L1, payload);
                } catch (const ParameterError&) {
                    // An unavailable setting stays readable as a manual instruction.
                }
            }
        }
        if (step.target && row.contains("icon"_L1)) {
            const auto& doc = source->document();
            const auto id = step.target->layer;
            const bool mask = step.target->part == TargetPart::mask;
            const auto gone = removed.find(id);
            if (!doc.contains(id) || (mask && !doc.layer(id).mask()) ||
                (gone != removed.end() && gone->second > static_cast<std::size_t>(i))) {
                // A missing target must never turn into an edit of the active pixels.
                row.remove("icon"_L1);
            } else {
                // Even a single layer can have two targets. Keep the identifier within
                // this document. Templates discard it when exported to other images.
                row.insert("layer"_L1, QString::number(static_cast<qulonglong>(id)));
                row.insert("target"_L1, to_qstring(doc.layer(id).name()));
                row.insert("mask"_L1, mask);
            }
        }
        row.insert("note"_L1, to_qstring(step.comment));
        rows.append(row);
    }
    if (!rows.empty())
        start(workflow(title->text(), rows), true);
}

void WorkflowPanel::save_template() {
    if (workflow_.empty())
        return;
    auto value = as_template(workflow_);
    const auto name = QInputDialog::getText(this, tr("Save Template"), tr("Name"),
                                            QLineEdit::Normal, value.value("name"_L1).toString())
                          .trimmed();
    if (name.isEmpty())
        return;
    auto& settings = window_.settings().store();
    auto custom = settings.value(library_key).toMap();
    if (custom.contains(name) &&
        QMessageBox::question(this, tr("Save Template"), tr("Replace the existing template?")) !=
            QMessageBox::Yes)
        return;
    value.insert("name"_L1, name);
    custom.insert(name, encode(value));
    settings.setValue(library_key, custom);
    library();
    refresh();
}

void WorkflowPanel::transfer(bool save) {
    const auto filter = tr("Starbench workflows (*.sbworkflow)");
    QPointer<ImageSession> source = session();
    if (save) {
        if (workflow_.empty())
            return;
        const auto payload = encode(as_template(workflow_));
        const auto title = tr("Export Workflow");
        auto path = file_dialogs::save_file(this, title, {}, filter, nullptr, false);
        if (path.isEmpty())
            return;
        if (!path.endsWith(".sbworkflow"_L1, Qt::CaseInsensitive))
            path += ".sbworkflow"_L1;
        const auto replace = file_dialogs::confirm_save(this, title, path);
        if (!replace)
            return;
        if (!*replace) {
            try {
                write_new_file(to_path(path), payload.toStdString());
            } catch (const std::exception& error) {
                note_->setText(to_qstring(error.what()));
            }
            return;
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size() ||
            !file.commit())
            note_->setText(file.errorString());
    } else {
        const auto path = file_dialogs::open_file(this, tr("Import Workflow"), {}, filter);
        if (path.isEmpty() || !source || source != session())
            return;
        QFile file(path);
        if (file.open(QIODevice::ReadOnly) && file.size() <= max_bytes) {
            const auto value = QJsonDocument::fromJson(file.read(max_bytes + 1)).object();
            if (valid(value)) {
                start(value);
                return;
            }
        }
        note_->setText(tr("This workflow cannot be read."));
    }
}

} // namespace starbench::app
