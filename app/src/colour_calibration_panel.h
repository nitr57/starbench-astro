// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process window of Spectrophotometric Colour Calibration below its settings
// (process_window.h): what the target's header suggests for the camera, the import of curves
// and what the latest run found.
//
// The calibration's panel shows what the target's header suggests for the camera, sensor and
// filters, with a button that takes it into the form (camera_suggestion_box.h).
//
// Import Curve offers the kinds of curves (a filter, a channel of a colour sensor, the quantum
// efficiency of a sensor, a white reference); a file chosen is read and stored among the
// imported curves (starbench/spectral_curves.h), and the form lists the choices again
// (ParameterForm::refresh_choices), so that the new curve can be chosen at once.
//
// The choices of curves list the sensors and filters of the collections that come with Starbench
// in two steps, maker and model, and can be searched (ParameterForm); the rows of the camera
// that mean nothing for the kind of camera chosen are not shown. For a colour camera behind
// clear glass whose sensor's curves end before the near infrared, the note says that light
// beyond their end is not counted (infrared_note, which the panel of Dual-Band Separation uses
// too).
//
// The process has no live preview: a run asks the star catalogue and fits, which takes too long
// for every change of a setting. After a run that applied, the panel shows the fit
// (CatalogueColourCalibration): the three factors, the stars used, rejected and left out, the
// scatter around the lines, what the user should know (a slope that hints at a stretched image),
// and a plot of the measured colours of the stars against the colours their spectra give (or,
// for stars without a spectrum, their colour index BP - RP), with the fitted lines; the marks
// tell the kinds of stars apart. The window's message line says why a run failed; the panel then
// shows nothing of an earlier run.
//
// Flux Calibration has the same panel, for its camera and curves are described as the
// calibration's are; after a run it shows the zero point of each channel with its error, its
// factor and its pivot wavelength, the stars and the sky's brightness, and no plot.

#pragma once

#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include "steady_text.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <any>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class QLabel;
class QPushButton;

namespace starbench {
// Declared only: their headers reach a function named signals, which Qt's keyword of that name
// breaks where Qt's headers come first (starbench/catalogue_colour_calibration.h,
// starbench/broadband_star_colour.h).
struct CatalogueColourCalibration;
struct BroadbandStarColours;
struct FluxCalibration;
} // namespace starbench

namespace starbench::app {

class CameraSuggestionBox;
class KeptCurvesRow;
class ImageSession;
class ParameterForm;

/// The plot of the measured colours of the stars against the expected ones: red over green and
/// blue over green, as natural logarithms, each with its fitted line; stars the fit rejected are
/// drawn hollow.
class ColourFitPlot : public QWidget {
    Q_OBJECT

  public:
    explicit ColourFitPlot(QWidget* parent = nullptr);

    /// The fit to show; null for none.
    void set_fit(std::shared_ptr<const CatalogueColourCalibration> fit);
    [[nodiscard]] const std::shared_ptr<const CatalogueColourCalibration>& fit() const noexcept {
        return fit_;
    }
    /// The stars drawn, used and rejected, of both colours together.
    [[nodiscard]] std::size_t points() const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    std::shared_ptr<const CatalogueColourCalibration> fit_;
};

class ColourCalibrationPanel : public QWidget {
    Q_OBJECT

  public:
    /// The form whose choices of curves an import renews.
    explicit ColourCalibrationPanel(ParameterForm& form, QWidget* parent = nullptr);

    /// What a run found (ExecutionContext::findings, StepResult::findings); anything else, or
    /// nothing, hides the result.
    void show_findings(const std::any& findings);
    /// Hides the findings and keeps their room, for those of the run that starts.
    void clear_findings();
    [[nodiscard]] const std::shared_ptr<const CatalogueColourCalibration>& findings() const;

    /// Imports the curve file as a curve of the kind, as the button does after its file dialog
    /// (import_curve_or_ask); says how it went in the panel's note and returns whether it was
    /// imported.
    bool import_curve(const QString& file, CurveKind kind,
                      std::optional<CurveResponse> response = std::nullopt);

    /// The process window's target, whose header the suggestions read; null for none.
    void set_target(ImageSession* target);
    /// What the header suggests; null in the panel of Broadband Star Colour.
    [[nodiscard]] CameraSuggestionBox* suggestions() const noexcept { return suggestions_; }

    [[nodiscard]] QPushButton* import_button() const noexcept { return import_; }
    /// The note beside the button: that there is no live preview, or how the import went.
    [[nodiscard]] SteadyText* note() const noexcept { return note_; }
    [[nodiscard]] QLabel* summary() const noexcept { return summary_; }
    [[nodiscard]] QLabel* warnings() const noexcept { return warnings_; }
    [[nodiscard]] ColourFitPlot* plot() const noexcept { return plot_; }

  signals:
    /// The panel shows more or less: the window may need another height.
    void size_changed();
    /// New findings are shown, from this widget on, after size_changed.
    void findings_shown(QWidget* from);
    /// Findings that were shown are not any more, and leave their room empty.
    void findings_cleared();

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    /// Hides the findings and the room they had.
    void drop_findings();

    void choose_file(CurveKind kind, std::optional<CurveResponse> response = std::nullopt);
    void show_note(const QString& text, bool problem);
    /// Shows or takes away the note of infrared_note after the form changed.
    void update_infrared_note();

    ParameterForm& form_;
    /// The panel of Broadband Star Colour or of Flux Calibration rather than of the calibration.
    bool star_colour_ = false;
    bool flux_ = false;
    /// The note of infrared_note shown last; empty for none.
    QString infrared_;
    CameraSuggestionBox* suggestions_ = nullptr;
    KeptCurvesRow* kept_row_ = nullptr;
    QPushButton* import_ = nullptr;
    SteadyText* note_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* warnings_ = nullptr;
    ColourFitPlot* plot_ = nullptr;
};

/// Whether the window of the process with this identifier has the panel: the calibration's,
/// Broadband Star Colour's and Flux Calibration's.
[[nodiscard]] bool has_colour_calibration_panel(std::string_view identifier);

/// The parameters of a camera described by its colour sensor: the choice of the kind of camera
/// and its option of a colour camera, the sensor and the glass.
struct ColourCameraParameters {
    std::string camera = "camera";
    std::string colour = "colour";
    std::string sensor = "colour_sensor";
    std::string glass = "glass";
};

/// The parameters of Broadband Star Colour's image channels.
[[nodiscard]] ColourCameraParameters star_colour_channel_parameters();

/// Imports the curve file as a curve of the kind and, for a filter, with the response
/// (import_curve_file). When an imported curve has
/// its identifier, asks over parent whether to replace that one, and returns nothing when the user
/// keeps it. Throws CurveError as import_curve_file does.
[[nodiscard]] std::optional<Curve>
import_curve_or_ask(QWidget* parent, const QString& file, CurveKind kind,
                    std::optional<CurveResponse> response = std::nullopt);

/// The note on a file that import_curve_or_ask did not import, as the user chose.
[[nodiscard]] QString curve_kept_note(const QString& file);

/// Where the parameters describe a colour camera by its sensor, behind clear glass, and the
/// curves of the sensor end before the near infrared (750 nm), which the sensor records without
/// a UV/IR cut: the note that the calibration counts no light beyond their end. Empty
/// otherwise.
[[nodiscard]] QString infrared_note(const ParameterSet& parameters,
                                    const ColourCameraParameters& names);

/// Every text infrared_note can give for the sensors the declaration's parameter lists now, for
/// the room of a note.
[[nodiscard]] QStringList infrared_notes(const ProcessDeclaration& declaration,
                                         const ColourCameraParameters& names);

/// The note on the files of curves (imported ones and those of the collections) that were left
/// out, one line each with the reason; empty for none.
[[nodiscard]] QString left_out_curves_note();

/// What Broadband Star Colour found, for the user, one line each: the stars per source of their
/// colours, the catalogue's depth, the anchor of the measured colours.
[[nodiscard]] QString star_colour_summary(const BroadbandStarColours& found);

/// The same for an answer of the MCP server; empty for findings of anything else.
[[nodiscard]] QJsonObject star_colour_json(const std::any& findings);

/// The result of a fit for the user, one line each: the factors, the stars (with a spectrum
/// and calibrated through their colour index), the scatter.
[[nodiscard]] QString colour_fit_summary(const CatalogueColourCalibration& fit);

/// For the log and the message of a step: what the fit in the findings of a run used, the stars
/// with a spectrum and those calibrated through their colour index, in one sentence (for
/// Broadband Star Colour, where the stars' colours came from); empty for findings of anything
/// else.
[[nodiscard]] QString colour_fit_sentence(const std::any& findings);

/// The same for an answer of the MCP server: the factors and the counts of stars; empty for
/// findings of anything else.
[[nodiscard]] QJsonObject colour_fit_json(const std::any& findings);

/// What Flux Calibration found, for the user, one line each: per channel the zero point, its
/// error, the factor and the pivot wavelength; the stars; the sky's brightness.
[[nodiscard]] QString flux_scale_summary(const FluxCalibration& found);

/// The same for an answer of the MCP server; empty for findings of anything else.
[[nodiscard]] QJsonObject flux_scale_json(const std::any& findings);

} // namespace starbench::app
