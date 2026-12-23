// SPDX-License-Identifier: GPL-3.0-or-later

// The description of a camera by the questions its owner can answer, shared by the colour
// calibration (spectrophotometric_colour_calibration), broadband_star_colour and
// dual_band_separation: what kind of camera it is (not known, colour, or mono with filters),
// for a colour camera its sensor as one choice that stands for the curves of its red, green and
// blue pixels, the protective glass in front of the sensor, and the filter in front of the whole
// camera; for a mono camera the sensor's efficiency and the three filters (curves or narrowband
// lines). Each process declares the parameters it needs with these pieces under its own
// identifiers (the curve lists are processes/curve_choices.h) and turns them into a
// CameraResponse with camera_of.
//
// A colour sensor is named by the identifier of its model: for a sensor of the collections the
// identifier its channels' curves share before their last part ("spcc.sony_imx571" for
// "spcc.sony_imx571.red", ".green", ".blue"); for imported curves the identifier that three
// imported curves of the kind filter share before "_red", "_green" and "_blue" (or with '.' or
// '-'), except those whose import said that they are filters (CurveResponse::filter), so that
// a user's own colour camera, imported as three curves "mycam_red", "mycam_green" and
// "mycam_blue", is one entry "mycam"; and "ideal" for the ideal bands of Starbench
// (ideal_red, ideal_green, ideal_blue), the sensor that is not known.

#pragma once

#include "processes/curve_choices.h"

#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The model of an imported curve: its identifier without "_red" (or with '.' or '-'), and the
/// channel; nothing for another identifier.
[[nodiscard]] std::optional<std::pair<std::string, std::size_t>>
imported_channel(std::string_view identifier);

/// The options of the kind of camera.
inline constexpr const char* camera_not_known = "not_known";
inline constexpr const char* camera_colour = "colour";
inline constexpr const char* camera_mono = "mono";

/// The colour sensor that is not known: the ideal bands.
inline constexpr const char* ideal_colour_sensor = "ideal";

/// "Not known": the ideal bands with a flat efficiency.
[[nodiscard]] ChoiceOption not_known_camera_option();
/// "Colour camera": a one-shot colour camera, its sensor's three channels.
[[nodiscard]] ChoiceOption colour_camera_option();
/// "Mono camera with filters".
[[nodiscard]] ChoiceOption mono_camera_option();

/// What the collection's curves of a colour sensor include, for help texts.
inline constexpr const char* colour_sensor_curves_note =
    "The curves of a colour sensor are the response of its red, green and blue pixels as the "
    "makers of cameras with that sensor publish them: the colour filters of the pixels and the "
    "sensor's efficiency together, so no sensor curve is added. The collection does not say "
    "which glass was in front when they were measured; where a curve ends (many end at about "
    "700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in "
    "front.";

/// A colour sensor: one entry that stands for the curves of its three channels.
struct ColourSensorModel {
    /// See the file's comment.
    std::string identifier;
    std::string label;
    /// The maker, "Imported", or empty for the ideal bands.
    std::string group;
    /// Where the curves come from and the wavelengths they cover.
    std::string help;
    /// The identifiers of the curves of red, green and blue.
    std::array<std::string, 3> channels;
    /// The shortest and longest wavelength all three curves cover, in nanometres.
    double first_wavelength = 0.0;
    double last_wavelength = 0.0;
};

/// The colour sensors available now: the ideal bands, the imported ones, then those of the
/// collections by maker and model.
[[nodiscard]] std::vector<ColourSensorModel> colour_sensor_models();

/// The colour sensor of the identifier, if it is available.
[[nodiscard]] std::optional<ColourSensorModel> find_colour_sensor(std::string_view identifier);

/// The colour sensor whose curves these are, red, green and blue, if they are one's.
[[nodiscard]] std::optional<ColourSensorModel>
colour_sensor_of_channels(const std::array<std::string, 3>& channels);

/// The choice of a colour sensor: the models available now, by maker; "ideal" by default.
[[nodiscard]] ChoiceParameter colour_sensor_choice();

/// The curves of the colour sensor the choice parameter names; ProcessError with what to do for
/// one that is not available.
[[nodiscard]] std::array<Curve, 3> chosen_colour_sensor(const ParameterSet& parameters,
                                                        std::string_view parameter);

/// The ideal bands of red, green and blue.
[[nodiscard]] std::array<Curve, 3> ideal_bands();

/// The camera of three channels of curves, a filter in front and protective glass (each
/// nothing for none) and a sensor: each channel's filters are its curve, then the filter in
/// front, then the glass, so that a camera without glass multiplies its curves in the order
/// earlier versions did.
[[nodiscard]] CameraResponse camera_of(const std::array<Curve, 3>& channels,
                                       const std::optional<Curve>& front,
                                       const std::optional<Curve>& glass, Curve sensor);

/// The curve a choice of a filter in front or of the protective glass names; nothing for "none".
[[nodiscard]] std::optional<Curve> optional_filter(const ParameterSet& parameters,
                                                   std::string_view parameter);

} // namespace starbench::detail
