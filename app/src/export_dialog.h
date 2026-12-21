// SPDX-License-Identifier: GPL-3.0-or-later

// File › Export: the image as composed (its layers flattened, as Save As flattens them) written
// to a PNG or JPEG file for sharing, by export_image of starbench/image_export.h. The file is
// asked for first (File Browser or the system's dialog, file_dialogs.h, with the kinds PNG and
// JPEG), then this small dialog asks for what the format needs: the bits per sample of a PNG
// file or the quality of a JPEG file, "As shown" (the window's display stretch applied, off by
// default) and the longest side in pixels (empty for the image's size). Its choices, the format
// and the folder are remembered in the settings for the next export, also after a restart.
//
// An export never changes the image: not its file, its name, its saved state or its history
// (ImageSession::export_image). No header keyword goes into the file.

#pragma once

#include "display_stretch.h"
#include "steady_text.h"

#include <starbench/image_export.h>

#include <QDialog>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPushButton;
class QSettings;
class QSpinBox;

namespace starbench::app {

/// What the export dialog asks, as the user left it last.
struct ExportChoices {
    /// 8 or 16, for PNG.
    int png_bits = 8;
    /// 1 to 100, for JPEG.
    int jpeg_quality = default_jpeg_quality;
    /// Whether the window's display stretch is applied.
    bool as_shown = false;
    /// The pixels of the longer side; none for the image's size.
    std::optional<std::size_t> longest_side;

    friend bool operator==(const ExportChoices&, const ExportChoices&) = default;
};

/// The choices kept in the settings, or the defaults where none are kept or a kept one is out of
/// its range.
[[nodiscard]] ExportChoices remembered_export_choices(const QSettings& store);
/// Keeps the choices for remembered_export_choices.
void remember_export_choices(QSettings& store, const ExportChoices& choices);

/// The kinds of the file request: "PNG (*.png)" and "JPEG (*.jpg *.jpeg)", in the order of
/// ExportFormat.
[[nodiscard]] QStringList export_filters();
/// The format of a kind of export_filters; PNG for any other text.
[[nodiscard]] ExportFormat export_format_of_filter(const QString& filter);
/// The format exported last (PNG at first).
[[nodiscard]] ExportFormat remembered_export_format(const QSettings& store);
/// The folder exported to last, if it still exists; empty otherwise.
[[nodiscard]] QString remembered_export_folder(const QSettings& store);
/// Keeps the format and the folder of this file for the next export.
void remember_export_file(QSettings& store, const QString& file_path, ExportFormat format);

/// The file the request proposes for an image with this file (empty for none) and name: the
/// image's name with the format's extension ("M31.png"), in the folder exported to last,
/// otherwise in the folder of the image's file, otherwise without a folder (the request then
/// starts where the Open and Save dialogs do).
[[nodiscard]] QString propose_export_file(const QSettings& store, const QString& image_file,
                                          const QString& name, ExportFormat format);

/// The file chosen and its format: a name ending in .png, .jpg or .jpeg keeps it and its format
/// is that one; otherwise the extension of the kind chosen is added ("M31.fits" becomes
/// "M31.fits.png").
struct ExportFile {
    QString path;
    ExportFormat format = ExportFormat::png;
};
[[nodiscard]] ExportFile export_file_of(const QString& chosen, ExportFormat kind);

/// The options of export_image for the choices: the format, the bits or quality, the longest
/// side and, with as_shown, the transfers of the display stretch (none without).
[[nodiscard]] ExportOptions export_options_of(ExportFormat format, const ExportChoices& choices,
                                              const DisplayStretch& stretch);

class ExportDialog : public QDialog {
    Q_OBJECT

  public:
    /// format is the one of the file chosen; choices those to show at first. stretched says
    /// whether the window shows the image with a display stretch (one that changes it): without
    /// one "As shown" changes nothing and is disabled. image_size is the size of the image, for
    /// the hint of the longest side.
    ExportDialog(ExportFormat format, const ExportChoices& choices, bool stretched,
                 QSize image_size, QWidget* parent = nullptr);

    /// The choices as the dialog shows them; those of the other format as they were given.
    [[nodiscard]] ExportChoices choices() const;

    // The parts, for tests.
    [[nodiscard]] QComboBox* bits_box() const noexcept { return bits_; }
    [[nodiscard]] QSpinBox* quality_box() const noexcept { return quality_; }
    [[nodiscard]] QCheckBox* as_shown_box() const noexcept { return as_shown_; }
    [[nodiscard]] QLineEdit* longest_side_field() const noexcept { return longest_side_; }
    [[nodiscard]] SteadyText* notice_label() const noexcept { return notice_; }
    [[nodiscard]] QPushButton* export_button() const noexcept { return export_button_; }

  private:
    void update_notice();

    ExportFormat format_;
    ExportChoices given_;
    bool stretched_;
    QComboBox* bits_ = nullptr;
    QSpinBox* quality_ = nullptr;
    QCheckBox* as_shown_ = nullptr;
    QLineEdit* longest_side_ = nullptr;
    SteadyText* notice_ = nullptr;
    QPushButton* export_button_ = nullptr;
};

} // namespace starbench::app
