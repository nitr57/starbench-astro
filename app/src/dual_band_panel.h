// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process window of Dual-Band Separation below its settings (process_window.h):
// the curves of the camera and filter.
//
// What the target's header suggests comes first, as in the colour calibration's panel
// (camera_suggestion_box.h): of a colour camera its kind and sensor, and the filter in front as
// the dual-band filter's curve.
//
// Import Curve offers the curves the separation uses (a filter, a channel of a colour sensor, the
// quantum efficiency of a sensor); a file chosen is read and stored among the imported curves, and
// the form lists the choices again, as in the colour calibration's panel
// (colour_calibration_panel.h). The note warns of a colour sensor whose curves end before the
// near infrared behind clear glass, as there (infrared_note).
//
// Use Curves of Its Calibration takes the camera of the target's latest Spectrophotometric Colour
// Calibration (the step that is applied, unless its channels were narrowband lines): a colour
// camera by its sensor, or the sensor and the three channels' curves; the protective glass; if
// it had one, the filter in front as the dual-band filter's curve; and the factors that
// calibration multiplied the channels by, since the separation needs the response of the
// channels as they are in the image. Curves of a colour sensor's three channels with a flat
// sensor, as earlier versions described a colour camera, become that colour camera. An image
// without such a step in its history, such as one saved and opened again, gives the curves its
// header keywords remember (CALSENS, CALFRONT, CALRED, CALGREEN, CALBLUE, CALGLASS,
// starbench/broadband_star_colour.h); they keep no factors, so the factors stay as they are and
// the note asks for them. The button is off while the target has neither; its tooltip says why.
//
// Kept curves. A step or an adjustment layer of the process keeps the imported curves it reads
// with its settings (starbench/dual_band.h, KeptDualBandCurve), so that it keeps its pixels
// whatever the folder of imported curves comes to hold. Where the settings keep curves (the window
// of such a layer, or a step opened again from the history), a line below the buttons names
// them as kept and, where the folder's curve of the same identifier differs now or is gone, says
// so; Take Imported Curves, enabled where one differs, drops the kept curves that differ, so
// that the layer takes the imported ones and computes again (one step of the history) or Apply
// takes them. Without kept curves the line and the button are not shown.
//
// The window's Result choice above the settings says what Apply does with the lines: put them
// into the target, H-alpha in red and O III in green and blue, or open them as new images,
// NAME_Ha and NAME_OIII (ChannelCommands::make_new_images), as LRGB Combination's window makes
// its new image.

#pragma once

#include "steady_text.h"

#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <array>
#include <optional>
#include <string>
#include <string_view>

class QPushButton;

namespace starbench::app {

class CameraSuggestionBox;
class ImageSession;
class ParameterForm;

/// What the latest applied colour calibration of an image used: its curves and the factors it
/// multiplied the channels by, and the description of its step.
struct CalibrationCurves {
    /// The colour sensor of a colour camera (an option of colour_sensor, "ideal" for a camera
    /// that was not known); empty for a camera described by the sensor and channels below.
    std::string colour_sensor;
    std::string sensor;
    std::array<std::string, 3> channels;
    /// The filter in front of all channels; empty for none.
    std::string front_filter;
    /// The protective glass; empty for clear glass.
    std::string glass = {};
    /// Nothing where only the header keywords remember the calibration.
    std::optional<std::array<double, 3>> factors;
    /// The description of the step; empty where the curves come from the header keywords.
    std::string step;
};

/// The camera of the latest applied step of Spectrophotometric Colour Calibration in the
/// session's history, unless it described the channels by narrowband lines; without one, that
/// the header keywords of the image remember, if they name curves; nothing otherwise.
[[nodiscard]] std::optional<CalibrationCurves> calibration_curves(const ImageSession& session);

/// The parameters of Dual-Band Separation with the calibration's camera and factors (if it has
/// them): the matrix from the curves (filter_curve with the filter in front, else filter_bands,
/// keeping the bands).
[[nodiscard]] ParameterSet with_calibration_curves(ParameterSet parameters,
                                                   const CalibrationCurves& curves);

/// Imported curves stored in a history step or adjustment layer. Both dual-band
/// processes let the user compare them with the current imports and switch explicitly.
class KeptCurvesRow : public QWidget {
    Q_OBJECT

  public:
    explicit KeptCurvesRow(ParameterForm& form, QWidget* parent);
    void refresh();
    bool take_imported_curves();
    [[nodiscard]] QPushButton* take_button() const noexcept { return take_; }
    [[nodiscard]] SteadyText* kept_line() const noexcept { return kept_; }

  signals:
    void note(const QString& text, bool problem);

  private:
    ParameterForm& form_;
    SteadyText* kept_ = nullptr;
    QPushButton* take_ = nullptr;
};

class DualBandPanel : public QWidget {
    Q_OBJECT

  public:
    explicit DualBandPanel(ParameterForm& form, QWidget* parent = nullptr);

    /// The process window's target, whose colour calibration the panel offers; null for none.
    void set_target(ImageSession* target);

    /// Imports the curve file as a curve of the kind, as the button does after its file dialog;
    /// says how it went in the note and returns whether it was imported.
    bool import_curve(const QString& file, CurveKind kind,
                      std::optional<CurveResponse> response = std::nullopt);
    /// Sets the curves of the target's colour calibration, as the button does; false if there
    /// are none.
    bool use_calibration_curves();

    /// Takes the imported curves in place of the kept ones that differ, as the button does;
    /// false if none differs.
    bool take_imported_curves();
    /// Shows the kept curves of the form's settings again; the window calls it where it sets
    /// them without notice (the settings of its adjustment layer).
    void update_kept();

    [[nodiscard]] QPushButton* import_button() const noexcept { return import_; }
    [[nodiscard]] QPushButton* take_button() const noexcept { return kept_row_->take_button(); }
    [[nodiscard]] SteadyText* kept_line() const noexcept { return kept_row_->kept_line(); }
    [[nodiscard]] QPushButton* calibration_button() const noexcept { return calibration_; }
    [[nodiscard]] SteadyText* note() const noexcept { return note_; }
    [[nodiscard]] CameraSuggestionBox* suggestions() const noexcept { return suggestions_; }

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    void choose_file(CurveKind kind, std::optional<CurveResponse> response = std::nullopt);
    void show_note(const QString& text, bool problem);
    void update_calibration();
    void update_infrared_note();

    ParameterForm& form_;
    /// The note of infrared_note shown last; empty for none.
    QString infrared_;
    QPointer<ImageSession> target_;
    QMetaObject::Connection history_connection_;
    CameraSuggestionBox* suggestions_ = nullptr;
    QPushButton* import_ = nullptr;
    QPushButton* calibration_ = nullptr;
    SteadyText* note_ = nullptr;
    KeptCurvesRow* kept_row_ = nullptr;
};

} // namespace starbench::app
