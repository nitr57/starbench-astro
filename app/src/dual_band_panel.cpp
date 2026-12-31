// SPDX-License-Identifier: GPL-3.0-or-later

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/catalogue_colour_calibration.h>

#include "dual_band_panel.h"

#include "camera_suggestion_box.h"
#include "catalogue_settings_panel.h"
#include "colour_calibration_panel.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "parameter_form.h"
#include "style.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/document.h>
#include <starbench/dual_band.h>
#include <starbench/process_sequence.h>

#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

QString default_note() {
    return DualBandPanel::tr("Without curves, H-alpha comes from red and O III from green and "
                             "blue; your camera's curves and your filter take off the crosstalk.");
}

void set_text_colour(QWidget& widget, const QColor& colour) {
    QPalette colours = widget.palette();
    colours.setColor(QPalette::WindowText, colour);
    widget.setPalette(colours);
}

} // namespace

std::optional<CalibrationCurves> calibration_curves(const ImageSession& session) {
    const Document& document = session.document();
    const auto history = document.history().first(document.history_position());
    const Process& calibration = *find_process(colour_calibration_identifier);
    for (auto step = history.rbegin(); step != history.rend(); ++step) {
        if (step->process && step->process->process == duo_narrowband_identifier) {
            // The factors of an earlier broadband calibration no longer describe the image.
            return std::nullopt;
        }
        if (!step->process || step->process->process != colour_calibration_identifier) {
            continue;
        }
        try {
            const ParameterSet parameters = step->process->parameter_set(calibration);
            const std::string& camera = parameters.choice("camera");
            CalibrationCurves curves;
            if (camera == "mono") {
                if (parameters.choice("filters") != "curves") {
                    return std::nullopt;
                }
                curves.sensor = parameters.choice("sensor");
                curves.channels = {parameters.choice("red_filter"),
                                   parameters.choice("green_filter"),
                                   parameters.choice("blue_filter")};
                curves.colour_sensor =
                    colour_sensor_of_curves(curves.sensor, curves.channels).value_or("");
            } else {
                curves.colour_sensor =
                    camera == "colour" ? parameters.choice("colour_sensor") : std::string("ideal");
            }
            const std::string glass =
                camera == "not_known" ? std::string("none") : parameters.choice("glass");
            curves.glass = glass == "none" ? std::string() : glass;
            const std::string& front = parameters.choice("front_filter");
            curves.front_filter = front == "none" ? std::string() : front;
            if (parameters.choice("factors") == "given") {
                curves.factors = std::array<double, 3>{parameters.real("red_factor"),
                                                       parameters.real("green_factor"),
                                                       parameters.real("blue_factor")};
            } else {
                curves.factors = std::array<double, 3>{1.0, 1.0, 1.0};
            }
            curves.step = step->description;
            return curves;
        } catch (const ParameterError&) {
            // A curve of the step that is no longer known.
            return std::nullopt;
        }
    }
    // An image saved and opened again: what its header keywords remember, by curves only (a
    // narrowband filter per channel is no curve to choose here).
    const std::optional<RememberedCalibration> remembered =
        remembered_calibration(document.metadata());
    if (!remembered) {
        return std::nullopt;
    }
    const auto is_curve = [](const std::string& text) { return !text.starts_with("line "); };
    if (!std::all_of(remembered->channels.begin(), remembered->channels.end(), is_curve) ||
        !is_curve(remembered->sensor) || !is_curve(remembered->front_filter)) {
        return std::nullopt;
    }
    if (!is_curve(remembered->glass)) {
        return std::nullopt;
    }
    CalibrationCurves curves;
    curves.sensor = remembered->sensor;
    curves.channels = remembered->channels;
    curves.colour_sensor = colour_sensor_of_curves(curves.sensor, curves.channels).value_or("");
    curves.front_filter =
        remembered->front_filter == "none" ? std::string() : remembered->front_filter;
    curves.glass = remembered->glass == "none" ? std::string() : remembered->glass;
    return curves;
}

ParameterSet with_calibration_curves(ParameterSet parameters, const CalibrationCurves& curves) {
    // The kind of camera given first, so that the curves set below do not stand for it.
    if (curves.colour_sensor == "ideal" && curves.glass.empty()) {
        parameters.set("camera", std::string("not_known"));
    } else if (!curves.colour_sensor.empty()) {
        parameters.set("camera", std::string("colour"));
        parameters.set("colour_sensor", curves.colour_sensor);
    } else {
        parameters.set("camera", std::string("curves"));
        parameters.set("sensor", curves.sensor);
        constexpr std::array<const char*, 3> channels{"red_filter", "green_filter", "blue_filter"};
        for (std::size_t c = 0; c < 3; ++c) {
            parameters.set(channels[c], curves.channels[c]);
        }
    }
    if (parameters.choice("camera") != "not_known") {
        parameters.set("glass", curves.glass.empty() ? std::string("none") : curves.glass);
    }
    constexpr std::array<const char*, 3> factors{"red_factor", "green_factor", "blue_factor"};
    for (std::size_t c = 0; c < 3; ++c) {
        if (curves.factors) {
            parameters.set(factors[c], (*curves.factors)[c]);
        }
    }
    if (!curves.front_filter.empty()) {
        parameters.set("matrix", std::string("filter_curve"));
        parameters.set("filter_curve", curves.front_filter);
    } else if (parameters.choice("matrix") == "coefficients") {
        parameters.set("matrix", std::string("filter_bands"));
    }
    return parameters;
}

DualBandPanel::DualBandPanel(ParameterForm& form, QWidget* parent) : QWidget(parent), form_(form) {
    setObjectName(QStringLiteral("dual_band_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);

    suggestions_ = new CameraSuggestionBox(form_, this);
    layout->addWidget(suggestions_);
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    import_ = new QPushButton(tr("Import Curve..."), this);
    import_->setObjectName(QStringLiteral("import_curve"));
    import_->setToolTip(tr("Reads a curve from a text file of wavelengths and values (CSV or "
                           "columns) and keeps it among the curves to choose from: the "
                           "transmission of a filter or the response of a channel, or the "
                           "quantum efficiency of a sensor."));
    auto* menu = new QMenu(import_);
    menu->setObjectName(QStringLiteral("import_curve_menu"));
    menu->addAction(tr("Filter..."), this,
                    [this] { choose_file(CurveKind::filter, CurveResponse::filter); });
    menu->addAction(tr("Colour Sensor Channel..."), this,
                    [this] { choose_file(CurveKind::filter, CurveResponse::colour_sensor); });
    menu->addAction(tr("Sensor Quantum Efficiency..."), this,
                    [this] { choose_file(CurveKind::sensor); });
    menu->addSeparator();
    menu->addAction(CatalogueSettingsPanel::spcc_download_text(), this, [this] {
        if (CatalogueSettingsPanel::download_spcc(this)) {
            form_.refresh_choices();
        }
    });
    import_->setMenu(menu);
    row->addWidget(import_);
    calibration_ = new QPushButton(tr("Use Curves of Its Calibration"), this);
    calibration_->setObjectName(QStringLiteral("use_calibration_curves"));
    connect(calibration_, &QPushButton::clicked, this, [this] { use_calibration_curves(); });
    row->addWidget(calibration_);
    row->addStretch(1);
    layout->addLayout(row);

    kept_row_ = new KeptCurvesRow(form_, this);
    connect(kept_row_, &KeptCurvesRow::note, this, &DualBandPanel::show_note);
    layout->addWidget(kept_row_);

    // The note keeps the room of its longest known text, so that the settings and buttons do not
    // move when it changes.
    note_ = new SteadyText(this);
    note_->setObjectName(QStringLiteral("dual_band_note"));
    note_->setTextFormat(Qt::PlainText);
    note_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    note_->set_least_lines(2);
    QStringList notes{default_note()};
    notes << infrared_notes(form_.declaration(), ColourCameraParameters{});
    note_->set_possible_texts(notes);
    layout->addWidget(note_);
    const QString left_out = left_out_curves_note();
    show_note(left_out, !left_out.isEmpty());

    connect(&form_, &ParameterForm::changed, this, &DualBandPanel::update_infrared_note);
    update_infrared_note();
    update_calibration();
}

void DualBandPanel::update_kept() { kept_row_->refresh(); }

bool DualBandPanel::take_imported_curves() { return kept_row_->take_imported_curves(); }

KeptCurvesRow::KeptCurvesRow(ParameterForm& form, QWidget* parent) : QWidget(parent), form_(form) {
    setObjectName(QStringLiteral("kept_curves_row"));
    auto* kept_layout = new QHBoxLayout(this);
    kept_layout->setContentsMargins(0, 0, 0, 0);
    form_layout::set_row(*kept_layout);
    kept_ = new SteadyText(this);
    kept_->setObjectName(QStringLiteral("kept_curves_line"));
    kept_->setTextFormat(Qt::PlainText);
    kept_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    kept_->set_least_lines(2);
    set_text_colour(*kept_, secondary_text_colour());
    kept_layout->addWidget(kept_, 1);
    take_ = new QPushButton(tr("Take Imported Curves"), this);
    take_->setObjectName(QStringLiteral("take_imported_curves"));
    take_->setToolTip(tr("Takes the curves as they are imported now in place of the kept ones "
                         "that differ from them; the settings compute with those from then "
                         "on."));
    connect(take_, &QPushButton::clicked, this, [this] { take_imported_curves(); });
    kept_layout->addWidget(take_, 0, Qt::AlignTop);
    connect(&form_, &ParameterForm::changed, this, &KeptCurvesRow::refresh);
    connect(&form_, &ParameterForm::parameters_set, this, &KeptCurvesRow::refresh);
    refresh();
}

void KeptCurvesRow::refresh() {
    const ParameterSet parameters = form_.parameters();
    std::vector<KeptDualBandCurve> curves;
    try {
        if (parameters.declaration().identifier != duo_narrowband_identifier ||
            parameters.choice("factors") != "given") {
            curves = kept_dual_band_curves(parameters);
        }
    } catch (const ParameterError&) {
        // Kept curves that cannot be read: the problem line of the window says so.
    }
    setVisible(!curves.empty());
    if (curves.empty()) {
        take_->setEnabled(false);
        return;
    }
    // One entry per parameter: the three channels of a colour sensor are the sensor.
    QStringList kept;
    QStringList differ;
    QStringList gone;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        const KeptDualBandCurve& curve = curves[i];
        const bool first = i == 0 || curves[i - 1].parameter != curve.parameter;
        const ParameterDeclaration* declared =
            parameters.declaration().find_parameter(curve.parameter);
        const QString label =
            declared != nullptr ? to_qstring(declared->label) : to_qstring(curve.parameter);
        const QString named =
            tr("%1 \"%2\"")
                .arg(label, curve.channel.empty() ? to_qstring(curve.name)
                                                  : to_qstring(parameters.choice(curve.parameter)));
        if (first) {
            kept << named;
        }
        QStringList& changed = curve.state == KeptCurveState::differs ? differ : gone;
        if (curve.state != KeptCurveState::same && !changed.contains(named)) {
            changed << named;
        }
    }
    QString text = tr("Kept with these settings as they were imported: %1.")
                       .arg(kept.join(QStringLiteral("; ")));
    if (!differ.isEmpty()) {
        text += QLatin1Char(' ') + tr("Imported again since with other values: %1.")
                                       .arg(differ.join(QStringLiteral("; ")));
    }
    if (!gone.isEmpty()) {
        text += QLatin1Char(' ') +
                tr("No longer among the imported curves: %1.").arg(gone.join(QStringLiteral("; ")));
    }
    kept_->setText(text);
    bool takes = false;
    try {
        takes = with_imported_curves(parameters) != parameters;
    } catch (const ParameterError&) {
    }
    take_->setEnabled(takes);
}

void DualBandPanel::showEvent(QShowEvent* event) {
    // The folder of imported curves is not watched: it is looked at again when the window shows.
    update_kept();
    QWidget::showEvent(event);
}

bool KeptCurvesRow::take_imported_curves() {
    const ParameterSet parameters = form_.parameters();
    try {
        ParameterSet taken = with_imported_curves(parameters);
        if (taken == parameters) {
            return false;
        }
        // Settled at once, as a document keeps them, so that the line names them as kept.
        if (const auto& settle = parameters.declaration().settle_files) {
            taken = settle(taken, ImageMetadata{});
        }
        form_.set_parameters(taken);
    } catch (const std::exception& error) {
        emit note(tr("The imported curves cannot be taken: %1").arg(to_qstring(error.what())),
                  true);
        return false;
    }
    emit note(tr("Took the imported curves in place of the kept ones that differed."), false);
    return true;
}

void DualBandPanel::update_infrared_note() {
    const ParameterSet parameters = form_.parameters();
    // Only where the curves count: with the matrix of the coefficients the camera is not used.
    const QString note = parameters.choice("matrix") == "coefficients"
                             ? QString()
                             : infrared_note(parameters, ColourCameraParameters{});
    if (note == infrared_) {
        return;
    }
    if (!note.isEmpty() || note_->text() == infrared_) {
        show_note(note, false);
    }
    infrared_ = note;
}

void DualBandPanel::set_target(ImageSession* target) {
    if (target == target_) {
        return;
    }
    disconnect(history_connection_);
    target_ = target;
    if (target != nullptr) {
        history_connection_ = connect(target, &ImageSession::history_changed, this,
                                      &DualBandPanel::update_calibration);
    }
    suggestions_->set_target(target);
    update_calibration();
}

void DualBandPanel::update_calibration() {
    const std::optional<CalibrationCurves> curves =
        target_ != nullptr ? calibration_curves(*target_) : std::nullopt;
    calibration_->setEnabled(curves.has_value());
    if (!curves) {
        calibration_->setToolTip(
            target_ != nullptr
                ? tr("%1 has no Spectrophotometric Colour Calibration by the curves of its "
                     "channels in its history or its header keywords.")
                      .arg(target_->name())
                : tr("There is no target image."));
        return;
    }
    const QString camera =
        curves->colour_sensor.empty()
            ? tr("sensor %1, channels %2, %3 and %4")
                  .arg(to_qstring(curves->sensor), to_qstring(curves->channels[0]),
                       to_qstring(curves->channels[1]), to_qstring(curves->channels[2]))
            : tr("colour sensor %1").arg(to_qstring(curves->colour_sensor));
    QString tip =
        curves->factors
            ? tr("Takes the camera of the colour calibration of %1 (%2): %3, and the factors it "
                 "multiplied the channels by.")
                  .arg(target_->name(), to_qstring(curves->step), camera)
            : tr("Takes the camera of the colour calibration of %1 that its header keywords "
                 "remember: %2. The header keeps no factors.")
                  .arg(target_->name(), camera);
    if (!curves->glass.empty()) {
        tip += QLatin1Char(' ') + tr("Its protective glass is %1.").arg(to_qstring(curves->glass));
    }
    if (!curves->front_filter.empty()) {
        tip += QLatin1Char(' ') + tr("Its filter in front, %1, becomes the dual-band filter's "
                                     "curve.")
                                      .arg(to_qstring(curves->front_filter));
    }
    calibration_->setToolTip(tip);
}

bool DualBandPanel::use_calibration_curves() {
    const std::optional<CalibrationCurves> curves =
        target_ != nullptr ? calibration_curves(*target_) : std::nullopt;
    if (!curves) {
        return false;
    }
    try {
        form_.set_parameters(with_calibration_curves(form_.parameters(), *curves));
    } catch (const ParameterError& error) {
        show_note(
            tr("The curves of the calibration cannot be used: %1").arg(to_qstring(error.what())),
            true);
        return false;
    }
    show_note(curves->factors
                  ? tr("Took the curves and factors of the colour calibration of %1.")
                        .arg(target_->name())
                  : tr("Took the curves of the colour calibration of %1 from its header, which "
                       "keeps no factors: give those the calibration multiplied the channels by "
                       "under Red, Green and Blue factor.")
                        .arg(target_->name()),
              false);
    return true;
}

void DualBandPanel::show_note(const QString& text, bool problem) {
    note_->setText(text.isEmpty() ? default_note() : text);
    set_text_colour(*note_, problem ? problem_colour() : secondary_text_colour());
}

void DualBandPanel::choose_file(CurveKind kind, std::optional<CurveResponse> response) {
    const QString file = file_dialogs::open_file(
        this, tr("Import Curve"), QString(), tr("Curves (*.csv *.txt *.dat *.tsv);;All Files (*)"));
    if (!file.isEmpty()) {
        import_curve(file, kind, response);
    }
}

bool DualBandPanel::import_curve(const QString& file, CurveKind kind,
                                 std::optional<CurveResponse> response) {
    try {
        const std::optional<Curve> curve = import_curve_or_ask(this, file, kind, response);
        if (!curve) {
            show_note(curve_kept_note(file), false);
            return false;
        }
        form_.refresh_choices();
        update_kept();
        show_note(tr("Imported \"%1\" (%2) from %3; it is among the choices now.")
                      .arg(to_qstring(curve->name()), to_qstring(curve->identifier()),
                           QFileInfo(file).fileName()),
                  false);
        return true;
    } catch (const std::exception& error) {
        show_note(
            tr("%1 was not imported: %2").arg(QFileInfo(file).fileName(), to_qstring(error.what())),
            true);
        return false;
    }
}

} // namespace starbench::app
