// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_workspace.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "image_session.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <utility>

namespace starbench::app {

FrameWorkspace::FrameWorkspace(QWidget* parent, Mode mode)
    : QWidget(parent), mode_(mode), destination_(new QComboBox(this)) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    if (mode != Mode::drizzle) {
        auto* add = new QPushButton(tr("Add Open Images..."), this);
        add->setObjectName(QStringLiteral("add_open_images"));
        connect(add, &QPushButton::clicked, this, &FrameWorkspace::choose);
        layout->addWidget(add);
    }
    destination_->setObjectName(QStringLiteral("frame_destination"));
    destination_->addItem(tr("Files"), QStringLiteral("files"));
    destination_->addItem(tr("New images"), QStringLiteral("memory"));
    destination_->addItem(tr("Files and new images"), QStringLiteral("both"));
    layout->addWidget(destination_);
    if (mode == Mode::integration) {
        use_memory();
        folder_ = new QLineEdit(this);
        folder_->setObjectName(QStringLiteral("output_folder"));
        folder_->setPlaceholderText(tr("Output folder"));
        auto* browse = new QPushButton(tr("Choose..."), this);
        layout->addWidget(folder_, 1);
        layout->addWidget(browse);
        folder_->hide();
        browse->hide();
        connect(browse, &QPushButton::clicked, this, [this] {
            const QString dir = file_dialogs::choose_folder(this, tr("Output folder"), folder());
            if (!dir.isEmpty()) {
                folder_->setText(QDir::toNativeSeparators(dir));
            }
        });
        connect(folder_, &QLineEdit::textChanged, this, &FrameWorkspace::changed);
        connect(destination_, &QComboBox::currentIndexChanged, this, [this, browse] {
            folder_->setVisible(files());
            browse->setVisible(files());
        });
    } else {
        layout->addStretch();
    }
    connect(destination_, &QComboBox::currentIndexChanged, this, &FrameWorkspace::changed);
}

bool FrameWorkspace::files() const { return destination_->currentIndex() != 1; }
bool FrameWorkspace::opens() const { return destination_->currentIndex() != 0; }
void FrameWorkspace::use_memory() { destination_->setCurrentIndex(1); }

QString FrameWorkspace::folder() const {
    return folder_ ? QDir::fromNativeSeparators(folder_->text().trimmed()) : QString();
}

QString FrameWorkspace::destination(const QString& path) const {
    return files() ? QDir::toNativeSeparators(path) : tr("New images");
}

void FrameWorkspace::keep(ProcessIcon& icon) const {
    icon.destination = destination_->currentData().toString();
    if (!folder().isEmpty()) {
        icon.paths[folder_->objectName()] = folder();
    }
}

void FrameWorkspace::restore(const ProcessIcon& icon) {
    const int index = destination_->findData(icon.destination);
    destination_->setCurrentIndex(index >= 0 ? index : (mode_ == Mode::integration ? 1 : 0));
    if (folder_) {
        const auto it = icon.paths.find(folder_->objectName());
        if (it != icon.paths.end()) {
            folder_->setText(QDir::toNativeSeparators(it->second));
        }
    }
}

void FrameWorkspace::refresh() {
    for (auto& [key, image] : choices_) {
        image.refresh(sessions);
    }
}

QString FrameWorkspace::remember(const QString& name) {
    OpenImageChoice image(name);
    image.refresh(sessions);
    for (const auto& [key, existing] : choices_) {
        if (existing == image) {
            return key;
        }
    }
    const QString key = QStringLiteral("open-frame-%1/%2.fits")
                            .arg(static_cast<qulonglong>(choices_.size()))
                            .arg(open_image_file_name(image.name()));
    choices_.emplace(key, image);
    return key;
}

const OpenImageChoice* FrameWorkspace::choice(const QString& key) const {
    const auto it = choices_.find(key);
    return it != choices_.end() ? &it->second : nullptr;
}

QString FrameWorkspace::label(const QString& key) const {
    const auto* image = choice(key);
    return image ? image->field_text() : QFileInfo(key).fileName();
}

QString FrameWorkspace::problem(const QString& key) const {
    const auto* image = choice(key);
    return image ? open_image_problem(*image, tr("frame")) : QString();
}

IconListFile FrameWorkspace::entry(const QString& key, bool used, bool marked) const {
    const auto* image = choice(key);
    return {image ? image->name() : key, used, marked, image != nullptr};
}

FrameIO FrameWorkspace::begin(const std::vector<std::filesystem::path>& paths) {
    FrameIO io;
    io.write_files = files();
    for (const auto& path : paths) {
        if (const auto* image = choice(QString::fromStdU16String(path.generic_u16string()))) {
            io.images.emplace(path, frame_snapshot(*image->session()));
        }
    }
    if (opens() && mode_ != Mode::integration) {
        results_ = std::make_shared<Results>(mode_ == Mode::drizzle ? 1 : paths.size());
        io.receive = [results = results_](std::size_t row, const std::filesystem::path& name,
                                         Image image) {
            results->at(row).emplace_back(name, std::move(image));
        };
    }
    return io;
}

void FrameWorkspace::finish(bool success) {
    auto results = std::move(results_);
    if (success && results) {
        for (auto& row : *results) {
            for (auto& [path, image] : row) {
                const auto base = QString::fromStdU16String(path.stem().u16string());
                emit image_made(std::make_shared<Image>(std::move(image)), base);
            }
        }
    }
}

void FrameWorkspace::choose() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Add Open Images"));
    auto* layout = new QVBoxLayout(dialog);
    auto* list = new QListWidget(dialog);
    list->setSelectionMode(QAbstractItemView::MultiSelection);
    if (sessions) {
        for (const auto* session : sessions()) {
            if (session) {
                list->addItem(session->name());
            }
        }
    }
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(list, &QListWidget::itemSelectionChanged, dialog, [list, buttons] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!list->selectedItems().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [this, list] {
        QStringList names;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->isSelected()) {
                names << list->item(i)->text();
            }
        }
        emit selected(names);
    });
    layout->addWidget(buttons);
    dialog->open();
}

} // namespace starbench::app
