// SPDX-License-Identifier: GPL-3.0-or-later

#include "variants_dialog.h"

#include "background.h"
#include "direct_processes.h"
#include "file_io.h"
#include "history_panel.h"
#include "history_text.h"
#include "live_comparison.h"
#include "steady_text.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace starbench::app {

namespace {

struct Details {
    QString name;
    QString comment;
};

std::optional<Details> edit(QWidget* parent, ImageSession* session, const QString& title,
                            Details initial, bool recomputes = false) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto* layout = new QFormLayout(&dialog);
    auto* name = new QLineEdit(initial.name, &dialog);
    name->setObjectName(QStringLiteral("variant_name"));
    name->selectAll();
    layout->addRow(VariantsDialog::tr("Name"), name);
    auto* comment = new QPlainTextEdit(initial.comment, &dialog);
    comment->setObjectName(QStringLiteral("variant_comment"));
    layout->addRow(VariantsDialog::tr("Comment"), comment);
    if (recomputes) {
        auto* warning = new QLabel(
            VariantsDialog::tr(
                "Starbench will repeat the steps from an earlier snapshot. The result may differ "
                "from the original."),
            &dialog);
        warning->setWordWrap(true);
        layout->addRow(warning);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(name, &QLineEdit::textChanged, &dialog, [buttons](const QString& text) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(session, &ImageSession::history_changed, &dialog, &QDialog::reject);
    QObject::connect(session, &QObject::destroyed, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return Details{name->text().trimmed(), comment->toPlainText()};
}

QIcon preview(const ProjectSnapshot& saved) {
    const auto pixels = QByteArray::fromBase64(QByteArray::fromStdString(saved.variant->thumbnail),
                                               QByteArray::AbortOnBase64DecodingErrors);
    const auto size = variant_preview_size;
    if (pixels.size() != size.width() * size.height() * 3)
        return {};
    const QImage view(reinterpret_cast<const uchar*>(pixels.constData()), size.width(),
                      size.height(), size.width() * 3, QImage::Format_RGB888);
    return QIcon(QPixmap::fromImage(view));
}

} // namespace

void VariantsDialog::create(HistoryPanel& panel, ImageSession::VariantStart start,
                            QWidget* parent) {
    QPointer<ImageSession> session = panel.session();
    if (!session || session->busy())
        return;
    const auto& saved = session->document().archive().snapshots;
    auto number =
        std::ranges::count_if(saved, [](const auto& entry) { return entry.variant.has_value(); });
    QString label;
    do {
        label = tr("Variant %1").arg(++number);
    } while (std::ranges::any_of(saved, [&](const auto& entry) {
        return entry.variant && to_qstring(entry.name) == label;
    }));
    const auto details =
        edit(parent, session, tr("New Variant"), {label, {}}, !start.steps.empty());
    if (details && session && session == panel.session())
        session->branch_variant(std::move(start), details->name, details->comment);
}

VariantsDialog::VariantsDialog(HistoryPanel& panel)
    : QDialog(&panel), panel_(panel), session_(panel.session()) {
    setWindowTitle(tr("Variants · %1").arg(session_->name()));
    setObjectName(QStringLiteral("variants_dialog"));
    resize(740, 480);
    auto* layout = new QVBoxLayout(this);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("variants_tree"));
    tree_->setHeaderLabels({tr("Variant"), tr("Status"), tr("Comment")});
    tree_->setIconSize(variant_preview_size);
    tree_->setColumnWidth(0, 300);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(tree_, 1);

    auto* actions = new QHBoxLayout;
    layout->addLayout(actions);
    const auto add = [this, actions](const QString& text, const QString& id) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(id);
        actions->addWidget(button);
        return button;
    };
    branch_ = add(tr("Branch from Current…"), QStringLiteral("branch_variant"));
    switch_ = add(tr("Switch"), QStringLiteral("switch_variant"));
    rename_ = add(tr("Edit…"), QStringLiteral("edit_variant"));
    main_ = add(tr("Make Main"), QStringLiteral("main_variant"));
    remove_ = add(tr("Delete…"), QStringLiteral("remove_variant"));

    auto* form = new QFormLayout;
    layout->addLayout(form);
    const auto row = [this, form](QComboBox*& box, QPushButton*& button, const QString& caption,
                                  const QString& action, const QString& id) {
        auto* line = new QHBoxLayout;
        box = new QComboBox(this);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(12);
        line->addWidget(box, 1);
        button = new QPushButton(action, this);
        button->setObjectName(id);
        line->addWidget(button);
        form->addRow(caption, line);
    };
    row(partner_, compare_, tr("Compare with"), tr("Live Comparison…"),
        QStringLiteral("compare_variants"));
    row(processes_, settings_, tr("Process step"), tr("Open Settings"),
        QStringLiteral("variant_settings"));
    processes_->setObjectName(QStringLiteral("variant_process"));
    hint_ = new SteadyText(this);
    hint_->set_least_lines(2);
    layout->addWidget(hint_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::finished, this, [this] {
        if (loading_)
            loading_->store(true);
    });
    connect(session_, &QObject::destroyed, this, &QDialog::reject);
    connect(session_, &ImageSession::history_changed, this, &VariantsDialog::refresh);
    connect(session_, &ImageSession::busy_changed, this, &VariantsDialog::select);
    connect(session_, &ImageSession::step_finished, this,
            [this](QObject* owner, const StepResult& result) {
                if (owner == session_ && result.kind == StepResult::Kind::failed)
                    hint_->setText(result.message);
            });
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &VariantsDialog::select);
    connect(branch_, &QPushButton::clicked, this, [this] {
        create(panel_, {.position = session_->document().history_position()}, this);
    });
    connect(switch_, &QPushButton::clicked, this, [this] {
        if (const auto* saved = selected())
            session_->switch_variant(saved->variant->id);
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, switch_, &QPushButton::click);
    connect(main_, &QPushButton::clicked, this, [this] {
        if (const auto* saved = selected())
            session_->mark_main_variant(saved->variant->id);
    });
    connect(rename_, &QPushButton::clicked, this, [this] {
        if (const auto* saved = selected()) {
            const auto id = saved->variant->id;
            const auto details =
                edit(this, session_, tr("Edit Variant"),
                     {to_qstring(saved->name), to_qstring(saved->variant->comment)});
            if (details && session_)
                session_->edit_variant(id, details->name, details->comment);
        }
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (const auto* saved = selected()) {
            const auto id = saved->variant->id;
            if (QMessageBox::question(
                    this, tr("Delete Variant"),
                    tr("Delete “%1”? Its branches will be kept. This cannot be undone, and the "
                       "variant's own undo history goes with it.")
                        .arg(to_qstring(saved->name)),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes &&
                session_)
                session_->remove_variant(id);
        }
    });
    connect(compare_, &QPushButton::clicked, this, &VariantsDialog::compare);
    connect(settings_, &QPushButton::clicked, this, &VariantsDialog::settings);
    refresh();
}

const ProjectSnapshot* VariantsDialog::selected() const {
    const auto* item = tree_->currentItem();
    if (!item || !session_)
        return nullptr;
    const auto& snapshots = session_->document().archive().snapshots;
    const auto index = static_cast<std::size_t>(item->data(0, Qt::UserRole).toULongLong());
    return index < snapshots.size() && snapshots[index].variant ? &snapshots[index] : nullptr;
}

void VariantsDialog::refresh() {
    const QSignalBlocker block(tree_);
    tree_->clear();
    const auto& archive = session_->document().archive();
    const auto live =
        QIcon(QPixmap::fromImage(variant_thumbnail(session_->image(), *session_->statistics())));
    std::map<std::string, QTreeWidgetItem*> items;
    QTreeWidgetItem* current = nullptr;
    for (std::size_t i = 0; i < archive.snapshots.size(); ++i) {
        const auto& saved = archive.snapshots[i];
        if (!saved.variant)
            continue;
        const auto& meta = *saved.variant;
        auto* item = new QTreeWidgetItem;
        items.emplace(meta.id, item);
        const bool active = meta.id == archive.active_variant;
        if (active)
            current = item;
        item->setIcon(0, active ? live : preview(saved));
        item->setData(0, Qt::UserRole, static_cast<qulonglong>(i));
        item->setText(0, to_qstring(saved.name));
        item->setText(1, active ? (meta.primary ? tr("Current · Main") : tr("Current"))
                                : (meta.primary ? tr("Main") : QString()));
        item->setText(2, to_qstring(meta.comment).simplified());
        item->setToolTip(2, to_qstring(meta.comment).toHtmlEscaped());
    }
    for (const auto& saved : archive.snapshots) {
        if (!saved.variant)
            continue;
        const auto& meta = *saved.variant;
        if (meta.parent.empty())
            tree_->addTopLevelItem(items.at(meta.id));
        else
            items.at(meta.parent)->addChild(items.at(meta.id));
    }
    if (items.empty()) {
        current = new QTreeWidgetItem(tree_);
        current->setText(0, tr("Original"));
        current->setText(1, tr("Current · Main"));
        current->setIcon(0, live);
    }
    tree_->expandAll();
    tree_->setCurrentItem(current);
    select();
}

void VariantsDialog::select() {
    if (!session_)
        return;
    const bool ready = !session_->busy() && !loading_;
    const auto& archive = session_->document().archive();
    const auto* saved = selected();
    const bool active = !saved || saved->variant->id == archive.active_variant;
    partner_->clear();
    for (std::size_t i = 0; i < archive.snapshots.size(); ++i) {
        const auto& other = archive.snapshots[i];
        if (other.variant && &other != saved) {
            partner_->addItem(to_qstring(other.name), static_cast<qulonglong>(i));
            if (other.variant->id == archive.active_variant)
                partner_->setCurrentIndex(partner_->count() - 1);
        }
    }
    steps_ = active ? session_->document().applied_steps()
                    : (saved->source ? saved->source->steps : saved->document->archive().steps);
    processes_->clear();
    for (std::size_t i = 0; i < steps_.size(); ++i) {
        const auto& step = steps_[i];
        if (!step.process || step.kind == StepKind::process_on_selection)
            continue;
        const auto* process = find_process(step.process->process);
        if (process && !applies_at_once(process->declaration())) {
            processes_->addItem(
                QStringLiteral("%1 · %2").arg(i + 1).arg(full_step_description(step)),
                static_cast<qulonglong>(i));
        }
    }
    branch_->setEnabled(ready);
    switch_->setEnabled(ready && !active);
    rename_->setEnabled(ready && saved);
    main_->setEnabled(ready && saved && !saved->variant->primary);
    remove_->setEnabled(ready && !active);
    compare_->setEnabled(ready && saved && partner_->count());
    settings_->setEnabled(ready && processes_->count());
    hint_->setText(
        loading_
            ? tr("Loading variants…")
            : tr("Switching keeps your edits. Open Settings uses the selected step on the current "
                 "variant. Save as a Starbench project to keep all variants."));
}

void VariantsDialog::settings() {
    const auto index = static_cast<std::size_t>(processes_->currentData().toULongLong());
    const auto& step = steps_.at(index).process.value();
    const auto* process = find_process(step.process);
    if (!process || session_ != panel_.session())
        return;
    try {
        const auto parameters = step.parameter_set(*process);
        const auto model = step.kept_model;
        accept();
        emit panel_.open_step_requested(*process, parameters, model);
    } catch (const ProcessError& error) {
        hint_->setText(to_qstring(error.what()));
    }
}

VariantsDialog::~VariantsDialog() {
    if (loading_)
        loading_->store(true);
}

void VariantsDialog::compare() {
    const auto index = static_cast<std::size_t>(partner_->currentData().toULongLong());
    const auto& archive = session_->document().archive();
    const auto source = [&](ProjectSnapshot saved) {
        if (saved.variant->id == archive.active_variant) {
            saved.composite = session_->image();
            saved.source.reset();
        }
        return saved;
    };
    const auto left = source(*selected());
    const auto right = source(archive.snapshots.at(index));
    loading_ = std::make_shared<std::atomic<bool>>(false);
    select();
    struct Pair {
        std::shared_ptr<const Image> left;
        std::shared_ptr<const Image> right;
        DisplayTransfer common;
    };
    run_in_background<Pair>(
        session_->background_pool(), this,
        [left, right, cancel = loading_](const auto& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            auto a = left.load_composite(context.part(0.0, 0.4));
            auto b = right.load_composite(context.part(0.4, 0.8));
            auto statistics = image_statistics(*a, context.part(0.8, 1.0));
            return Pair{a, b, suggest_display_transfers(statistics).front()};
        },
        [this,
         title =
             tr("Live Comparison · %1 | %2").arg(to_qstring(left.name), to_qstring(right.name))](
            Outcome<Pair> result) {
            const bool cancelled = loading_->load();
            loading_.reset();
            select();
            if (cancelled || !session_)
                return;
            if (const auto* pair = std::get_if<Pair>(&result)) {
                auto* dialog = new QDialog(this);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->setWindowTitle(title);
                dialog->resize(900, 600);
                auto* layout = new QVBoxLayout(dialog);
                auto* comparison = new LiveComparison(dialog);
                comparison->set_variants(pair->left, pair->right, pair->common);
                layout->addWidget(comparison);
                dialog->open();
            } else {
                hint_->setText(failure_message(std::get<Failure>(result)));
            }
        });
}

} // namespace starbench::app
