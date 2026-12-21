// SPDX-License-Identifier: GPL-3.0-or-later

#include "export_dialog.h"

#include "file_io.h"
#include "form_layout.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace starbench::app {

namespace {

const QString bits_key = QStringLiteral("export/png_bits");
const QString quality_key = QStringLiteral("export/jpeg_quality");
const QString as_shown_key = QStringLiteral("export/as_shown");
const QString longest_side_key = QStringLiteral("export/longest_side");
const QString format_key = QStringLiteral("export/format");
const QString folder_key = QStringLiteral("export/folder");

QString extension_of(ExportFormat format) {
    return format == ExportFormat::jpeg ? QStringLiteral("jpg") : QStringLiteral("png");
}

} // namespace

ExportChoices remembered_export_choices(const QSettings& store) {
    ExportChoices choices;
    const int bits = store.value(bits_key, choices.png_bits).toInt();
    if (bits == 8 || bits == 16) {
        choices.png_bits = bits;
    }
    const int quality = store.value(quality_key, choices.jpeg_quality).toInt();
    if (quality >= 1 && quality <= 100) {
        choices.jpeg_quality = quality;
    }
    choices.as_shown = store.value(as_shown_key, false).toBool();
    const qlonglong side = store.value(longest_side_key, 0).toLongLong();
    if (side >= 1 && static_cast<unsigned long long>(side) <= largest_export_side) {
        choices.longest_side = static_cast<std::size_t>(side);
    }
    return choices;
}

void remember_export_choices(QSettings& store, const ExportChoices& choices) {
    store.setValue(bits_key, choices.png_bits);
    store.setValue(quality_key, choices.jpeg_quality);
    store.setValue(as_shown_key, choices.as_shown);
    store.setValue(longest_side_key,
                   static_cast<qulonglong>(choices.longest_side.value_or(std::size_t{0})));
}

QStringList export_filters() {
    // The context of the translations below.
    constexpr const char* context = "starbench::app::ExportFormats";
    return {QCoreApplication::translate(context, "PNG (*.png)"),
            QCoreApplication::translate(context, "JPEG (*.jpg *.jpeg)")};
}

ExportFormat export_format_of_filter(const QString& filter) {
    return filter == export_filters().at(1) ? ExportFormat::jpeg : ExportFormat::png;
}

ExportFormat remembered_export_format(const QSettings& store) {
    return store.value(format_key).toString() == QStringLiteral("jpeg") ? ExportFormat::jpeg
                                                                        : ExportFormat::png;
}

QString remembered_export_folder(const QSettings& store) {
    const QString folder = store.value(folder_key).toString();
    return !folder.isEmpty() && QFileInfo(folder).isDir() ? folder : QString();
}

void remember_export_file(QSettings& store, const QString& file_path, ExportFormat format) {
    store.setValue(format_key,
                   format == ExportFormat::jpeg ? QStringLiteral("jpeg") : QStringLiteral("png"));
    if (!file_path.isEmpty()) {
        store.setValue(folder_key, QFileInfo(file_path).absolutePath());
    }
}

QString propose_export_file(const QSettings& store, const QString& image_file, const QString& name,
                            ExportFormat format) {
    const QString file_name = name + QLatin1Char('.') + extension_of(format);
    QString folder = remembered_export_folder(store);
    if (folder.isEmpty() && !image_file.isEmpty()) {
        folder = QFileInfo(image_file).absolutePath();
    }
    return folder.isEmpty() ? file_name : QDir(folder).filePath(file_name);
}

ExportFile export_file_of(const QString& chosen, ExportFormat kind) {
    if (const auto named = export_format_from_extension(to_path(chosen))) {
        return {chosen, *named};
    }
    return {chosen + QLatin1Char('.') + extension_of(kind), kind};
}

ExportOptions export_options_of(ExportFormat format, const ExportChoices& choices,
                                const DisplayStretch& stretch) {
    ExportOptions options;
    options.format = format;
    options.png_bits = choices.png_bits;
    options.jpeg_quality = choices.jpeg_quality;
    options.longest_side = choices.longest_side;
    if (choices.as_shown) {
        options.transfers = stretch.transfers;
    }
    return options;
}

ExportDialog::ExportDialog(ExportFormat format, const ExportChoices& choices, bool stretched,
                           QSize image_size, QWidget* parent)
    : QDialog(parent), format_(format), given_(choices), stretched_(stretched) {
    setWindowTitle(tr("Export Image"));
    setObjectName(QStringLiteral("export_dialog"));

    auto* intro = new QLabel(format == ExportFormat::png
                                 ? tr("Writes the image as composed, its layers flattened, to a "
                                      "PNG file for sharing, in sRGB and without its header.")
                                 : tr("Writes the image as composed, its layers flattened, to a "
                                      "JPEG file for sharing, in sRGB and without its header."),
                             this);
    intro->setWordWrap(true);

    auto* grid = new QGridLayout;
    form_layout::set_grid(*grid);
    int row = 0;
    if (format == ExportFormat::png) {
        bits_ = new QComboBox(this);
        bits_->setObjectName(QStringLiteral("export_bits"));
        bits_->addItem(tr("8 bits"), 8);
        bits_->addItem(tr("16 bits"), 16);
        bits_->setCurrentIndex(choices.png_bits == 16 ? 1 : 0);
        bits_->setToolTip(tr("8 bits per sample is what browsers and screens show, in half the "
                             "size; 16 bits keeps finer steps for further editing."));
        grid->addWidget(new QLabel(tr("Bits per sample"), this), row, 0);
        grid->addWidget(bits_, row, 1, Qt::AlignLeft);
    } else {
        quality_ = new QSpinBox(this);
        quality_->setObjectName(QStringLiteral("export_quality"));
        quality_->setRange(1, 100);
        quality_->setValue(choices.jpeg_quality);
        quality_->setToolTip(tr("1 to 100: higher keeps more detail in a larger file. From %1 "
                                "up the colours keep the full resolution, which small stars "
                                "need.")
                                 .arg(jpeg_full_chroma_quality));
        grid->addWidget(new QLabel(tr("Quality"), this), row, 0);
        grid->addWidget(quality_, row, 1, Qt::AlignLeft);
    }
    ++row;

    longest_side_ = new QLineEdit(this);
    longest_side_->setObjectName(QStringLiteral("export_longest_side"));
    longest_side_->setValidator(
        new QIntValidator(1, static_cast<int>(largest_export_side), longest_side_));
    const int longest = std::max(image_size.width(), image_size.height());
    longest_side_->setPlaceholderText(tr("%1 (the image's size)").arg(longest));
    if (choices.longest_side) {
        longest_side_->setText(QString::number(*choices.longest_side));
    }
    longest_side_->setToolTip(tr("The pixels of the longer side of the file; the image is "
                                 "resampled to it. Empty for the image's size."));
    grid->addWidget(new QLabel(tr("Longest side"), this), row, 0);
    auto* side_row = new QHBoxLayout;
    form_layout::set_row(*side_row);
    side_row->addWidget(longest_side_);
    side_row->addWidget(new QLabel(tr("pixels"), this));
    side_row->addStretch(1);
    grid->addLayout(side_row, row, 1);
    ++row;

    as_shown_ = new QCheckBox(tr("As shown"), this);
    as_shown_->setObjectName(QStringLiteral("export_as_shown"));
    as_shown_->setChecked(choices.as_shown);
    as_shown_->setEnabled(stretched);
    as_shown_->setToolTip(
        stretched ? tr("Applies the display stretch of the window to the file, so that it "
                       "looks as the image does on the screen. The image itself is not changed.")
                  : tr("Applies the display stretch of the window to the file. The window "
                       "shows the image without one, so the file looks as the screen does."));
    grid->addWidget(as_shown_, row, 1);

    // One line, kept also while it says nothing, so that the buttons stay where they are.
    notice_ = new SteadyText(this);
    notice_->setObjectName(QStringLiteral("export_notice"));
    const QString notice = tr("The file will look darker than the screen: the window shows the "
                              "image with its display stretch.");
    notice_->set_possible_texts({notice});

    auto* cancel = new QPushButton(tr("Cancel"), this);
    cancel->setObjectName(QStringLiteral("export_cancel"));
    export_button_ = new QPushButton(tr("Export"), this);
    export_button_->setObjectName(QStringLiteral("export_accept"));
    set_button_look(*export_button_, ButtonLook::primary);
    export_button_->setDefault(true);
    auto* commands = new QHBoxLayout;
    form_layout::set_row(*commands);
    commands->addStretch(1);
    commands->addWidget(cancel);
    commands->addWidget(export_button_);

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addWidget(intro);
    layout->addLayout(grid);
    layout->addWidget(notice_);
    layout->addLayout(commands);

    connect(as_shown_, &QCheckBox::toggled, this, &ExportDialog::update_notice);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(export_button_, &QPushButton::clicked, this, &QDialog::accept);
    update_notice();
}

ExportChoices ExportDialog::choices() const {
    ExportChoices choices = given_;
    if (bits_ != nullptr) {
        choices.png_bits = bits_->currentData().toInt();
    }
    if (quality_ != nullptr) {
        choices.jpeg_quality = quality_->value();
    }
    // Disabled, the box keeps the user's choice for an image that is shown stretched.
    choices.as_shown = as_shown_->isChecked();
    bool number = false;
    const qulonglong side = longest_side_->text().trimmed().toULongLong(&number);
    choices.longest_side = number && side >= 1 && side <= largest_export_side
                               ? std::optional<std::size_t>(static_cast<std::size_t>(side))
                               : std::nullopt;
    return choices;
}

void ExportDialog::update_notice() {
    const bool differs = stretched_ && !as_shown_->isChecked();
    notice_->setText(differs ? notice_->possible_texts().front() : QString());
}

} // namespace starbench::app
