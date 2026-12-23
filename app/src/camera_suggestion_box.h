// SPDX-License-Identifier: GPL-3.0-or-later

// What the target's header suggests for the camera (starbench/camera_suggestions.h), in the panels
// of Spectrophotometric Colour Calibration, Flux Calibration and Dual-Band Separation: one quiet
// line per finding ("From the header: sensor Sony IMX571 (camera ZWO ASI2600MC Pro).", "The header
// names the camera X, which the camera table and the collections do not know."), what is suggested
// first, in a place of one line that the window keeps on a small screen (the others follow an
// ellipsis and stand in its tooltip), and one button, Take Suggestions, that sets the suggested
// settings in the form. The button is off while the form has them already or nothing is suggested,
// and where the process would refuse the target with them (Flux Calibration a colour camera for one
// channel); its tooltip lists what it would set, or says why there is nothing to take.
//
// When the window gets a target (it opens for an image, or the target changes), a suggestion
// that is certain, the colour camera that a mosaic pattern or a debayer record shows, is taken
// by itself, but only into a form that nobody has set: not after the user changed a setting,
// not after settings were loaded from a process icon or a step of the history (each sets the
// form at once, ParameterForm::set_parameters), and not after Reset. A form taken over that way
// goes back to its settings before when the next target suggests nothing certain. Everything
// else waits for the button. The lines follow the target's history (a debayer, an edit of the
// header), without taking anything.

#pragma once

#include "steady_text.h"

#include <starbench/camera_suggestions.h>

#include <QMetaObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>

class QPushButton;

namespace starbench::app {

class ImageSession;
class ParameterForm;

/// The lines for the user, one per finding, through tr(): the suggested sensor first, then the
/// other suggestions, then a camera table that was left out, then what is ambiguous, unknown or
/// unusable.
[[nodiscard]] QStringList camera_suggestion_lines(const CameraSuggestions& suggestions);

class CameraSuggestionBox : public QWidget {
    Q_OBJECT

  public:
    explicit CameraSuggestionBox(ParameterForm& form, QWidget* parent = nullptr);

    /// The process window's target; null for none.
    void set_target(ImageSession* target);

    /// Takes the suggestions into the form, as the button does; returns whether a setting
    /// changed.
    bool take_suggestions();

    [[nodiscard]] const CameraSuggestions& suggestions() const noexcept { return suggestions_; }
    /// Whether the form has been set by anyone but this box since the window opened.
    [[nodiscard]] bool form_set() const noexcept { return form_set_; }
    [[nodiscard]] SteadyText* lines() const noexcept { return lines_; }
    [[nodiscard]] QPushButton* take_button() const noexcept { return take_; }

  private:
    /// Reads the target's header anew; with take_certain, takes the certain suggestions into a
    /// form nobody has set.
    void update(bool take_certain);
    void update_button();
    /// Takes the suggestions (only the certain ones, if certain_only) into the parameters, unless
    /// the process would refuse the target with them and does not without: then the parameters
    /// stay, and the reason is returned.
    [[nodiscard]] QString take_into(ParameterSet& parameters, bool certain_only) const;

    ParameterForm& form_;
    QPointer<ImageSession> target_;
    QMetaObject::Connection history_connection_;
    CameraSuggestions suggestions_;
    /// The form's settings before the first certain suggestion was taken by itself.
    std::optional<ParameterSet> untouched_;
    bool form_set_ = false;
    bool taking_ = false;
    SteadyText* lines_ = nullptr;
    QPushButton* take_ = nullptr;
};

} // namespace starbench::app
