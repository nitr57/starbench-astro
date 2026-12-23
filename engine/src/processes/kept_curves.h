// SPDX-License-Identifier: GPL-3.0-or-later

// Imported curves kept with the parameters of a process that chooses curves by identifier
// (processes/curve_choices.h, camera_description.h), or reads the curves the header of the
// image names, so that a step or an adjustment layer of it gives the same result whatever the
// folder of imported curves comes to hold: the process settles them
// (ProcessDeclaration::settle_files), and a document keeps the settled parameters. The curves
// that come with Starbench, built in or of the collections, are kept by their identifier alone.
// Used by Dual-Band Separation, which can be an adjustment layer, and Broadband Star Colour,
// whose steps without the catalogue are computed again; the colour calibrations settle their
// curves into the factors they fit, and Continuum Subtraction into the share of the line it
// subtracts (see docs/developer/process-declarations.md): they keep no curves, but their choices
// are keepable too, so that a settled step that still names a curve removed since reads and
// replays, and their checks refuse such a value while the curves are read (unavailable_curve).
//
// The curves are kept in a text parameter of the process (kept_curves_parameter), one block per
// curve: a line "# kept for: <parameter> <value>", with " red", " green" or " blue" after the
// value for a channel of a colour sensor, and then the curve as curve_text writes it, which
// reads back as the same curve. A block stands for the curve of the choice parameter while that
// parameter has the value: a choice set to another curve no longer uses it, and the next
// settling drops it. A block of a parameter that the other settings do not use now (the filter
// curve while the coefficients give the matrix) stays while the choice keeps its value, so that
// switching back finds the curve that was kept. A curve that the header of the image names (a
// keyword of its colour calibration, remember_calibration) has "header:" and the keyword in
// place of the parameter and the keyword's text as the value; it stands for that curve while the
// header names it so. The blocks are written in the order of the parameters, those of the header
// after them, so that equal curves give equal texts.
//
// The choices that can name a kept curve accept, besides the curves available now, every other
// identifier of the form of an imported curve (keepable_curve_choice): a curve that was removed
// from the folder after it was kept stays a valid value. The process's check refuses such a
// value unless the parameters keep its curve (missing_curve).

#pragma once

#include "processes/curve_choices.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/spectral_curves.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// The identifier of the text parameter that keeps the curves.
inline constexpr const char* kept_curves_identifier = "kept_curves";

/// The most bytes the kept curves may take as text.
inline constexpr std::size_t kept_curves_maximum_length = 2'000'000;

/// The text parameter that keeps the curves: settled (TextParameter::settled), advanced, empty by
/// default.
[[nodiscard]] ParameterDeclaration kept_curves_parameter();

/// A choice of curves for the list (curve_choice, with its first option) whose value may also
/// name an imported curve that is not available now.
[[nodiscard]] ChoiceParameter keepable_curve_choice(CurveList list, std::string default_value,
                                                    std::optional<ChoiceOption> first = {});

/// The choice of a colour sensor (colour_sensor_choice) whose value may also name an imported
/// sensor that is not available now.
[[nodiscard]] ChoiceParameter keepable_colour_sensor_choice();

/// One kept curve.
struct KeptCurve {
    /// The choice parameter whose value named the curve, or header_curve_prefix and the keyword
    /// for a curve the header of the image named.
    std::string parameter;
    /// That value: the curve's identifier, or for a colour sensor the sensor's.
    std::string value;
    /// For a colour sensor the channel, 0 red, 1 green, 2 blue; nothing otherwise.
    std::optional<std::size_t> channel;
    Curve curve;
};

/// Whether the curve comes with Starbench: built in or of a collection (collection_curves).
[[nodiscard]] bool shipped_curve(std::string_view identifier);

/// The curves of a text of kept curves. Throws CurveError for a text that is not one.
[[nodiscard]] std::vector<KeptCurve> read_kept_curves(std::string_view text);

/// The text of the curves, in the order of the parameters of the declaration and of the channels.
[[nodiscard]] std::string kept_curves_text(std::vector<KeptCurve> curves,
                                           const ProcessDeclaration& declaration);

/// The curves the parameters keep; ParameterError for a text that is not one.
[[nodiscard]] std::vector<KeptCurve> kept_curves_of(const ParameterSet& parameters);

/// The start of the parameter of a kept curve that the header of the image named, before the
/// keyword.
inline constexpr std::string_view header_curve_prefix = "header:";

/// The curves that a process's parameters choose, or the header of its image names: the one they
/// keep where there is one, otherwise the curve available now (chosen_curve, curve_of_text). It
/// notes the imported curves it gives, for settled.
class CurveLookup {
  public:
    /// For a set with kept_curves_parameter, and the header of the image the process acts on
    /// where it reads curves the header names; ParameterError for a text of kept curves that is
    /// not one. The parameters and the header must outlive the lookup.
    explicit CurveLookup(const ParameterSet& parameters, const ImageMetadata* header = nullptr);

    /// The curve of the kind that the choice parameter names; ProcessError with what to do for
    /// one that is neither kept nor available.
    [[nodiscard]] Curve curve(std::string_view parameter, CurveKind kind);
    /// The curve a choice of a filter in front or of the protective glass names; nothing for
    /// "none".
    [[nodiscard]] std::optional<Curve> optional_filter(std::string_view parameter);
    /// The curves of the colour sensor the choice parameter names.
    [[nodiscard]] std::array<Curve, 3> colour_sensor(std::string_view parameter);

    /// The curve of the kind that the text of the header keyword names (curve_of_text): the one
    /// kept for that keyword and text where there is one, otherwise the curve available now;
    /// ProcessError for a text that names neither.
    [[nodiscard]] Curve header_curve(std::string_view keyword, std::string_view text,
                                     CurveKind kind);
    /// The same; nothing for a text that names neither.
    [[nodiscard]] std::optional<Curve> header_curve_if_any(std::string_view keyword,
                                                           std::string_view text, CurveKind kind);

    /// The parameters with every imported curve given so far kept, and the kept curves of
    /// choices that still have their values and of keywords the header still names so;
    /// ProcessError for kept curves beyond kept_curves_maximum_length.
    [[nodiscard]] ParameterSet settled() const;

  private:
    [[nodiscard]] const KeptCurve* kept_for_header(std::string_view keyword, std::string_view text,
                                                   CurveKind kind) const;
    [[nodiscard]] bool still_named(const KeptCurve& kept_curve) const;
    [[nodiscard]] const KeptCurve* kept(std::string_view parameter,
                                        std::optional<std::size_t> channel) const;
    void note(std::string_view parameter, std::optional<std::size_t> channel, const Curve& curve);
    void note_value(std::string_view parameter, std::optional<std::size_t> channel,
                    std::string_view value, const Curve& curve);

    const ParameterSet& parameters_;
    const ImageMetadata* header_;
    std::vector<KeptCurve> kept_;
    std::vector<KeptCurve> given_;
};

/// For a check: the first of the choice parameters (curves) and colour sensor parameters
/// (sensors) whose value names neither a curve available now nor one the parameters keep, said
/// as chosen_curve says it, whether the other settings use it or not; nothing if there is none.
[[nodiscard]] std::optional<std::string> missing_curve(const ParameterSet& parameters,
                                                       std::span<const std::string_view> curves,
                                                       std::span<const std::string_view> sensors);

/// For the check of a process that keeps no curves because its step settles them into numbers
/// (the colour calibration, Continuum Subtraction), whose choices are keepable so that a settled
/// step still reads after a curve was removed: the first of the choice parameters (curves) and
/// colour sensor parameters (sensors) whose value names no curve available now, said as
/// chosen_curve says it; nothing if there is none. To be asked only while the curves are read.
[[nodiscard]] std::optional<std::string>
unavailable_curve(const ParameterSet& parameters, std::span<const std::string_view> curves,
                  std::span<const std::string_view> sensors);

} // namespace starbench::detail
