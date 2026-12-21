// SPDX-License-Identifier: GPL-3.0-or-later

// The parameters by which processes choose curves over wavelength (starbench/spectral_curves.h):
// choices whose options are the curves available when the choice is made, imported ones
// included, and the centre and width of a narrowband filter. Shared by the colour calibration
// (spectrophotometric_colour_calibration), broadband_star_colour and dual_band_separation, so
// that all list the same curves in the same order and describe a missing curve alike; the
// description of a camera built from them is processes/camera_description.h.
//
// Each choice is a list for one purpose (CurveList): a list offers what can be meant there and
// keeps every other curve of its kind valid, offered on request (OptionOffer::on_request), so
// that an unusual choice stays possible and settings stored before stay valid. The options are
// grouped by maker, makers and models in alphabetical order; a user interface shows the makers
// first and then the models of the maker chosen. Options that stand by themselves ("None",
// "Not known") have no group; the built-in curves are under "Built in", the imported ones under
// "Imported".
//
// The makers of the collections are written in several ways (spellings, a trailing space, a
// series name, "N/A"); shown_maker gives each one name (maker_spellings in curve_choices.cpp).
// Labels leave out the maker's name where the collection repeats it ("Optolong Optolong
// CLS-CCD" under Optolong is "CLS-CCD"). A curve that a collection holds twice, or that the
// other collection has for single models, is hidden (OptionOffer::hidden, hidden_curves in
// curve_choices.cpp); its identifier stays valid.

#pragma once

#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/spectral_curves.h>

#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

/// What to do about a curve that is gone, for the choices and for apply.
inline constexpr const char* missing_curve_help =
    "The curve may have been removed or imported on another computer: import it again (Import "
    "Curve in the window, 'starbench-cli curves --import' or starbench.import_spectral_curve), "
    "or choose another. For spcc. identifiers, download the Siril SPCC database in Settings or use "
    "starbench-cli curves --download-spcc --allow-download.";

/// The option of the choice of the filter in front of all channels, and of the protective
/// glass, that chooses none.
inline constexpr const char* no_filter = "none";

/// What a choice of curves is for. Each list offers (OptionOffer::listed):
enum class CurveList {
    /// The quantum efficiency of a mono sensor: "Not known" (the flat curve), the mono sensors
    /// of the collections and the imported sensors.
    sensor,
    /// A filter in front of the whole camera: "None", the collections' filters for the whole
    /// camera (light pollution, dual-band, UV/IR cut filters) and the imported filters.
    front_filter,
    /// The protective glass in front of the sensor: "Clear" (none), a UV/IR cut (the built-in
    /// band 400 to 700 nm) and the built-in filters of cameras of the collections, and the
    /// imported filters.
    glass,
    /// The red, green or blue filter of a mono camera: the ideal band of the channel, the
    /// collections' mono filters whose channel names that colour (an RGB set's red filter, the
    /// photometric R, SDSS r and i), and the imported filters.
    red,
    green,
    blue,
    /// A broadband filter of a mono camera whatever its colour, such as the continuum filter
    /// of Continuum Subtraction: the ideal bands of red, green, blue and luminance, the
    /// collections' mono filters and the imported filters.
    broadband,
    /// A white reference: the built-in ones, the collection's galaxies and its stars by spectral
    /// class, and the imported ones.
    white_reference,
};

/// The options of a choice of curves for the list: the curves available now. Every other curve
/// of the list's kind is an option too, offered on request, except the hidden ones. A first
/// option given comes before everything (such as "the one the image's calibration used").
[[nodiscard]] ChoiceParameter curve_choice(CurveList list, std::string default_value,
                                           std::optional<ChoiceOption> first = std::nullopt);

/// The kind of curves a list holds.
[[nodiscard]] CurveKind curve_list_kind(CurveList list) noexcept;

/// The name a maker of a collection's curve is shown with: one spelling for each maker, "Generic"
/// for none.
[[nodiscard]] std::string shown_maker(const CollectionEntry& entry);

/// The text without the maker's name at its start (as the raw and the shown spelling), for a
/// label under the maker; the text itself where nothing would be left.
[[nodiscard]] std::string without_maker(std::string_view text, const CollectionEntry& entry);

/// Whether the curve is hidden from every list (a duplicate, see the file's comment).
[[nodiscard]] bool hidden_curve(std::string_view identifier) noexcept;

/// A wavelength of 300 to 1100 nm, in steps of 0.1 nm.
[[nodiscard]] RealParameter wavelength_parameter(double default_value);

/// The full width of a narrowband filter, 1 to 50 nm, 7 nm by default.
[[nodiscard]] RealParameter bandwidth_parameter();

/// A condition of a parameter's use: the choice parameter has one of the options.
[[nodiscard]] ParameterCondition used_with(std::string parameter,
                                           std::initializer_list<std::string> options);

/// The same for a parameter whose row a user interface hides while it is not used.
[[nodiscard]] ParameterCondition shown_with(std::string parameter,
                                            std::initializer_list<std::string> options);

/// The curve of the kind that the choice parameter names; ProcessError with what to do for one
/// that is not available.
[[nodiscard]] Curve chosen_curve(const ParameterSet& parameters, std::string_view parameter,
                                 CurveKind kind);

/// A narrowband filter of the centre and full width (nm) as a text for a header keyword:
/// "line <centre> <width>", the numbers in the C locale.
[[nodiscard]] std::string narrowband_line_text(double centre, double width);

/// The curve a text of a header keyword names: a narrowband filter written by
/// narrowband_line_text, or a curve of the kind by its identifier; ProcessError with what to do
/// for a text that names neither.
[[nodiscard]] Curve curve_of_text(std::string_view text, CurveKind kind);

} // namespace starbench::detail
