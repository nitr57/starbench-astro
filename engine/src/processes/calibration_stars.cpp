// SPDX-License-Identifier: GPL-3.0-or-later

// The catalogue stars of an image's field for a calibration (processes/calibration_stars.h).

#include "processes/calibration_stars.h"

#include "catalogue/sky_density.h"
#include "processes/camera_description.h"
#include "processes/kept_curves.h"
#include "text/number_text.h"

#include <starbench/spectral_curves.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

// The magnitude limits of the catalogue query. A whole field down to G = 15 is of the order of a
// hundred thousand sources in the Milky Way, which the archive sends slowly, while the fit uses
// at most most_stars of them. The first query therefore goes down to where the image is expected
// to hold twice most_stars where the sky is as dense as in the Milky Way's plane (three times the
// mean density of catalogue/sky_density.h), and a query that gives too few stars with a spectrum
// (or with a colour index, where those count too) is followed by one further down by as much as the
// shortfall needs (half again, at least half a magnitude), up to the limit of the settings. Tiles
// fetched to a limit stay in the cache, so the queries further down ask only for the fainter stars
// of tiles not yet complete.
constexpr double brightest_colour_limit = 6.0;
constexpr double dense_share = 3.0;
constexpr double expected_share = 2.0;
constexpr double shortfall_margin = 1.5;
constexpr double least_colour_step = 0.5;

/// The first limit for an image of the area (square degrees) and the stars wanted.
double first_colour_limit(double area, std::size_t wanted, double faintest) {
    return limit_for_count(area, expected_share * static_cast<double>(wanted), dense_share,
                           brightest_colour_limit, faintest);
}

/// The limit after a query down to limit that listed found usable stars in the image (with a
/// spectrum, or with a colour index where those count too): limit itself when that is enough or it
/// is the faintest.
double next_colour_limit(double limit, std::size_t found, std::size_t wanted, double faintest) {
    if (found >= wanted || limit >= faintest) {
        return limit;
    }
    if (found == 0) {
        return faintest;
    }
    const double ratio =
        shortfall_margin * static_cast<double>(wanted) / static_cast<double>(found);
    const double here = estimated_sky_sources(limit);
    double next = limit + least_colour_step;
    while (next < faintest && estimated_sky_sources(next) < ratio * here) {
        next += 0.1;
    }
    return std::min(faintest, std::round(next * 10.0) / 10.0);
}

/// Numbers with a fixed count of decimals, in the C locale.
std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string count(std::size_t value) { return integer_text(static_cast<std::int64_t>(value)); }

} // namespace

CalibrationStars gather_calibration_stars(const Image& image, const StarRequest& request,
                                          const StarCatalogue& catalogue,
                                          const ExecutionContext& context) {
    CalibrationStars result;
    const auto refuse = [&](std::string reason) {
        result.refusal = std::move(reason);
        return result;
    };
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const WorldCoordinatesReading reading = read_world_coordinates(image.metadata());
    result.solution = reading.solution;
    if (!reading.note.empty()) {
        context.report_caution("The solution of the image: " + reading.note + ".");
    }
    if (!result.solution) {
        if (!request.solve_first) {
            std::string why = "The image has no astrometric solution";
            if (!reading.problem.empty()) {
                why += " that can be used (" + reading.problem + ")";
            }
            return refuse(why + ". Solve it first: Process > Astrometry > Plate Solve, or turn on "
                                "Solve first.");
        }
        const PlateSolveHint hint = hint_from_metadata(image.metadata());
        if (!hint.centre) {
            return refuse("The image has no astrometric solution, and its header gives no "
                          "position to solve it from. Solve it with Plate Solve, giving the "
                          "position of its centre.");
        }
        context.report_message("Solving the image first.");
        PlateSolveLimits limits;
        limits.cancel = context.cancel;
        limits.thread_limit = context.thread_limit;
        limits.progress = context.messages;
        const PlateSolveResult solve = solve_plate(image, hint, catalogue, limits);
        if (solve.status == PlateSolveStatus::cancelled || context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (!solve.solution) {
            std::string why = solve.message;
            while (!why.empty() && (why.back() == '.' || why.back() == ' ')) {
                why.pop_back();
            }
            return refuse("The image has no astrometric solution, and solving it from its "
                          "header failed: " +
                          why + ". Solve it with Plate Solve, giving its position and scale.");
        }
        result.solved = solve.solution;
        result.solution = solve.solution->coordinates;
    }
    context.report_progress(0.1);

    // The stars of the image with a spectrum (or with colour_index_stars a colour index), the
    // brightest at most most_stars: first those down to a limit at which the field is expected
    // to hold them, then fainter step by step while too few come back (colour_limit_steps); at
    // most the limit of the settings.
    const WorldCoordinates& solution = *result.solution;
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const auto in_image = [&solution, w, h](const CatalogueStar& star) {
        const auto pixel = solution.sky_to_pixel(star.position);
        return pixel && pixel->x >= 0.0 && pixel->x < w && pixel->y >= 0.0 && pixel->y < h;
    };
    ConeQuery query;
    query.centre = solution.field_centre(width, height);
    query.radius = std::clamp(solution.field_radius(width, height), 1e-6, 90.0);
    query.epoch = observation_epoch(image.metadata());
    query.accept = in_image;
    const double scale = solution.pixel_scale() / 3600.0;
    const double area = w * h * scale * scale;
    const std::size_t wanted = request.most_stars;
    double limit = first_colour_limit(area, wanted, request.magnitude_limit);

    QueryControl control;
    control.cancel = context.cancel;
    control.progress = context.messages;
    // The bar: the stars of the field to 0.25, their spectra to 0.4, never going back.
    double shown = 0.1;
    control.figures = [&context, &shown](const CatalogueProgress& figures) {
        double fraction = shown;
        // While files of Gaia DR3 for bulk download are read: the share of their bytes read.
        double bulk = 0.0;
        if (figures.bulk_files > 0 && figures.bulk_file_number > 0 && figures.answer.total &&
            *figures.answer.total > 0) {
            bulk = (static_cast<double>(figures.bulk_file_number - 1) +
                    static_cast<double>(figures.answer.received) /
                        static_cast<double>(*figures.answer.total)) /
                   static_cast<double>(figures.bulk_files);
        }
        if (bulk > 0.0) {
            fraction = (figures.step == CatalogueProgress::Step::spectra ? 0.25 : 0.1) +
                       0.15 * std::min(bulk, 1.0);
        } else if (figures.step == CatalogueProgress::Step::stars && figures.tiles_to_fetch > 0) {
            fraction = 0.1 + 0.15 * static_cast<double>(figures.tiles_fetched) /
                                 static_cast<double>(figures.tiles_to_fetch);
        } else if (figures.step == CatalogueProgress::Step::spectra &&
                   figures.spectra_to_fetch > 0) {
            fraction = 0.25 + 0.15 * static_cast<double>(figures.spectra_fetched) /
                                  static_cast<double>(figures.spectra_to_fetch);
        }
        if (fraction > shown) {
            shown = fraction;
            context.report_progress(fraction);
        }
    };
    const auto ask = [&](const ConeQuery& cone_query) -> std::optional<ConeResult> {
        try {
            return catalogue.query(cone_query, control);
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            result.refusal =
                std::string("The star catalogue cannot give the stars of the field: ") +
                error.what();
            return std::nullopt;
        }
    };
    // With stars without a spectrum, a star counts when it has a spectrum or a colour index.
    const bool colour_index = request.colour_index_stars;
    const auto usable = [colour_index](const CatalogueStar& star) {
        return star.source.has_spectrum || (colour_index && has_colour_index(star.source));
    };
    // With the automatic limit, a catalogue that does not reach it gives the stars it holds
    // (query_as_deep_as_stored); shortfall says why they end where they do.
    std::string shortfall;
    const auto ask_field = [&](const ConeQuery& cone_query) -> std::optional<ConeResult> {
        if (!request.automatic_limit) {
            return ask(cone_query);
        }
        try {
            StoredDepthAnswer answer = query_as_deep_as_stored(catalogue, cone_query, control);
            shortfall = std::move(answer.shortfall);
            return std::move(answer.result);
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            result.refusal =
                std::string("The star catalogue cannot give the stars of the field: ") +
                error.what();
            return std::nullopt;
        }
    };
    std::size_t listed = 0;
    std::vector<CatalogueStar> field_list;
    double depth = limit;
    for (;;) {
        query.magnitude_limit = limit;
        context.report_message("Asking the catalogue for the stars in the image down to G = " +
                               fixed(limit, 1));
        std::optional<ConeResult> field = ask_field(query);
        if (!field) {
            return result;
        }
        depth = std::min(limit, field->complete_through);
        result.field_stars = field->stars.size();
        listed = static_cast<std::size_t>(
            std::count_if(field->stars.begin(), field->stars.end(), usable));
        const double next = next_colour_limit(limit, listed, wanted, request.magnitude_limit);
        const bool cut = field->complete_through < limit - 1e-9;
        field_list = std::move(field->stars);
        // A field cut short by the archive's rows gives no more stars further down, nor does a
        // catalogue that ends above the limit.
        if (next <= limit || cut || !shortfall.empty()) {
            break;
        }
        limit = next;
    }
    result.magnitude_limit = limit;
    result.catalogue_stars = result.field_stars;
    std::string& ended = result.ended;
    if (!shortfall.empty()) {
        // The stars the catalogue holds, down to where it ends.
        while (!shortfall.empty() && (shortfall.back() == '.' || shortfall.back() == ' ')) {
            shortfall.pop_back();
        }
        ended = "The catalogue holds the stars of this field only down to G = " + fixed(depth, 1) +
                ", not down to G = " + fixed(limit, 1) + " as Catalogue stars: Automatic asks. " +
                shortfall + ".";
        result.magnitude_limit = depth;
        query.magnitude_limit = depth;
        query.stored_only = true;
    } else if (depth < limit - 1e-9) {
        // The archive gives a limited number of rows at once, the brightest. As many of them as
        // the fit wants are all it would use; fewer leave some out.
        if (listed < wanted) {
            ended = "The archive gives a limited number of stars at once, and this field has "
                    "more: they came only down to G = " +
                    fixed(depth, 1) + ", not down to G = " + fixed(limit, 1) + ".";
        }
        result.magnitude_limit = depth;
    }

    // The spectra of the brightest of them, those the fit uses.
    ConeQuery spectra = query;
    spectra.spectra = true;
    spectra.max_sources = wanted;
    spectra.accept = [&in_image](const CatalogueStar& star) {
        return star.source.has_spectrum && in_image(star);
    };
    std::optional<ConeResult> answer;
    if (colour_index) {
        // Without the spectra the stars' colour indices still calibrate the image; with no
        // star of the field having one, there is nothing to ask for.
        const bool any_spectrum =
            std::any_of(field_list.begin(), field_list.end(),
                        [](const CatalogueStar& star) { return star.source.has_spectrum; });
        try {
            answer = any_spectrum ? catalogue.query(spectra, control) : ConeResult{};
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            std::string why = error.what();
            while (!why.empty() && (why.back() == '.' || why.back() == ' ')) {
                why.pop_back();
            }
            result.spectra_failed = true;
            result.warnings.push_back(
                "The catalogue could not give the spectra (" + why +
                "), so every star was calibrated through its colour index, which is less exact. "
                "Apply again when the catalogue answers to use the spectra.");
            answer = ConeResult{};
        }
    } else {
        answer = ask(spectra);
        if (!answer) {
            return result;
        }
    }
    const ConeResult& cone = *answer;
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(0.4);

    std::vector<SpectralStar>& stars = result.stars;
    const auto add = [&](const CatalogueStar& star, bool with_spectrum) {
        const auto pixel = solution.sky_to_pixel(star.position);
        if (!pixel) {
            return;
        }
        SpectralStar spectral;
        spectral.position = StarPosition{pixel->x, pixel->y};
        if (with_spectrum) {
            spectral.fluxes.assign(star.spectrum->flux.begin(), star.spectrum->flux.end());
        }
        if (colour_index) {
            spectral.g = static_cast<double>(star.source.g);
            spectral.bp = static_cast<double>(star.source.bp);
            spectral.rp = static_cast<double>(star.source.rp);
        }
        stars.push_back(std::move(spectral));
        result.listed.push_back(CalibrationStar{.source_id = star.source.source_id,
                                                .g = static_cast<double>(star.source.g),
                                                .position = StarPosition{pixel->x, pixel->y},
                                                .spectrum = with_spectrum,
                                                .bp_rp = static_cast<double>(star.source.bp) -
                                                         static_cast<double>(star.source.rp)});
    };
    for (const CatalogueStar& star : cone.stars) {
        if (star.spectrum) {
            add(star, true);
        }
    }
    result.spectrum_stars = stars.size();
    if (colour_index && stars.size() < wanted) {
        // The brightest stars of the field without a spectrum (or whose spectrum did not come)
        // up to most_stars in all.
        std::vector<std::int64_t> taken;
        for (const CalibrationStar& star : result.listed) {
            taken.push_back(star.source_id);
        }
        std::sort(taken.begin(), taken.end());
        for (const CatalogueStar& star : field_list) {
            if (stars.size() >= wanted) {
                break;
            }
            if (has_colour_index(star.source) &&
                !std::binary_search(taken.begin(), taken.end(), star.source.source_id)) {
                add(star, false);
            }
        }
    }
    result.colour_index_stars = stars.size() - result.spectrum_stars;
    const std::size_t fewest = request.fewest_stars;
    if (stars.size() < fewest && !ended.empty()) {
        return refuse(
            "Only " + count(stars.size()) + " of the " + count(result.field_stars) +
            " catalogue stars in the image down to G = " + fixed(result.magnitude_limit, 1) +
            (colour_index ? " have a spectrum or a colour index" : " have a spectrum") +
            ", and the fit needs at least " + count(fewest) + ". " + ended);
    }
    if (!ended.empty()) {
        result.warnings.push_back(
            "The calibration used the stars down to G = " + fixed(result.magnitude_limit, 1) +
            (query.stored_only ? ", where the catalogue ends. " : ". ") + ended);
    }
    if (stars.size() < fewest) {
        if (colour_index) {
            return refuse(
                "Only " + count(stars.size()) + " of the " + count(result.field_stars) +
                " catalogue stars in the image down to G = " + fixed(result.magnitude_limit, 1) +
                " have a spectrum or a colour index, and the fit needs at least " + count(fewest) +
                ". Choose Catalogue stars: Automatic or a fainter magnitude limit, or "
                "lower Fewest stars.");
        }
        return refuse(
            "Only " + count(stars.size()) + " of the " + count(result.field_stars) +
            " catalogue stars in the image down to G = " + fixed(result.magnitude_limit, 1) +
            " have a spectrum, and the fit needs at least " + count(fewest) + ". " +
            (request.too_few_spectra_hint.empty()
                 ? "Choose Catalogue stars: Automatic or a fainter magnitude limit, or lower "
                   "Fewest stars."
                 : std::string(request.too_few_spectra_hint)));
    }
    return result;
}

// --- The parameters the calibrations share ------------------------------------------------------

namespace {

/// The section of the camera's settings.
constexpr const char* camera_group = "Camera";

/// The settings that describe a mono camera, which earlier versions had without the choice of
/// the camera: naming any of them without the camera means a mono camera, as it did then.
std::vector<std::string> mono_settings() {
    return {"sensor",    "filters",      "red_filter",  "green_filter", "blue_filter", "red_centre",
            "red_width", "green_centre", "green_width", "blue_centre",  "blue_width"};
}

} // namespace

std::vector<ParameterDeclaration> calibration_camera_parameters() {
    return {
        ParameterDeclaration{
            .identifier = "camera",
            .label = "Kind of camera",
            .help = "What kind of camera took the image: not known (the ideal bands with a flat "
                    "efficiency, a rough start), a colour camera (one-shot colour, described by "
                    "its sensor), or a mono camera with red, green and blue filters.",
            .kind = ChoiceParameter{.options = {not_known_camera_option(), colour_camera_option(),
                                                mono_camera_option()},
                                    .default_value = camera_not_known,
                                    .implied_by = {ImpliedOption{.option = camera_mono,
                                                                 .by = mono_settings()}}},
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "colour_sensor",
            .label = "Sensor",
            .help = std::string("The colour camera's sensor, by maker and model: one choice for "
                                "the curves of its red, green and blue pixels. ") +
                    colour_sensor_curves_note +
                    " Your own camera's three curves, imported as channels of a colour sensor and "
                    "named NAME_red, NAME_green and NAME_blue, are listed as NAME under Imported. "
                    "Used with Kind of camera: "
                    "Colour camera.",
            .kind = keepable_colour_sensor_choice(),
            .used_when = shown_with("camera", {camera_colour}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "sensor",
            .label = "Sensor",
            .help = "The quantum efficiency of the mono camera's sensor, by maker and model; "
                    "Not known for a flat efficiency. Used with Kind of camera: Mono camera "
                    "with filters.",
            .kind = keepable_curve_choice(CurveList::sensor, "flat_qe"),
            .used_when = shown_with("camera", {camera_mono}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "glass",
            .label = "Protective glass",
            .help = "The window in front of the sensor: clear (anti-reflection coated only, "
                    "the usual window of cooled astronomy cameras), a UV/IR cut window (400 to "
                    "700 nm), or the built-in filter of a camera such as a DSLR, by maker and "
                    "model. Used with Kind of camera: Colour camera and Mono camera with "
                    "filters.",
            .kind = keepable_curve_choice(CurveList::glass, no_filter),
            .used_when = shown_with("camera", {camera_colour, camera_mono}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "front_filter",
            .label = "Filter in front",
            .help = "A filter in front of the whole camera, such as a light pollution, "
                    "dual-band or UV/IR cut filter, by maker and model; None for no such "
                    "filter. It is multiplied into every channel's response.",
            .kind = keepable_curve_choice(CurveList::front_filter, no_filter),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "filters",
            .label = "Filters",
            .help = "How the mono camera's three filters are described: by their curves, or "
                    "as narrowband lines by their centre and width. Used with Kind of camera: "
                    "Mono camera with filters.",
            .kind = ChoiceParameter{.options = {{.identifier = "curves",
                                                 .label = "Filter curves",
                                                 .help = "A curve for each filter: those of a "
                                                         "filter set, or imported ones."},
                                                {.identifier = "narrowband",
                                                 .label = "Narrowband lines",
                                                 .help = "A rectangular band of a centre and "
                                                         "width for each channel, such as "
                                                         "SII, H-alpha and OIII."}},
                                    .default_value = "curves"},
            .used_when = shown_with("camera", {camera_mono}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "red_filter",
            .label = "Red filter",
            .help = "The transmission of the red filter, by maker and model: the red filters "
                    "of filter sets and imported curves, any other filter under Others. "
                    "Used with Filters: Filter curves.",
            .kind = keepable_curve_choice(CurveList::red, "ideal_red"),
            .used_when = shown_with("filters", {"curves"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "green_filter",
            .label = "Green filter",
            .help = "The transmission of the green filter, by maker and model: the green "
                    "filters of filter sets and imported curves, any other filter under Others. "
                    "Used with Filters: Filter curves.",
            .kind = keepable_curve_choice(CurveList::green, "ideal_green"),
            .used_when = shown_with("filters", {"curves"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "blue_filter",
            .label = "Blue filter",
            .help = "The transmission of the blue filter, by maker and model: the blue filters "
                    "of filter sets and imported curves, any other filter under Others. "
                    "Used with Filters: Filter curves.",
            .kind = keepable_curve_choice(CurveList::blue, "ideal_blue"),
            .used_when = shown_with("filters", {"curves"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "red_centre",
            .label = "Red centre",
            .help = "The centre of the red channel's narrowband filter (SII: 672.4 nm). Used "
                    "with Filters: Narrowband lines.",
            .kind = wavelength_parameter(672.4),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "red_width",
            .label = "Red width",
            .help = "The full width of the red channel's narrowband filter. Used with Filters: "
                    "Narrowband lines.",
            .kind = bandwidth_parameter(),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "green_centre",
            .label = "Green centre",
            .help = "The centre of the green channel's narrowband filter (H-alpha: 656.28 nm). "
                    "Used with Filters: Narrowband lines.",
            .kind = wavelength_parameter(656.28),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "green_width",
            .label = "Green width",
            .help = "The full width of the green channel's narrowband filter. Used with "
                    "Filters: Narrowband lines.",
            .kind = bandwidth_parameter(),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "blue_centre",
            .label = "Blue centre",
            .help = "The centre of the blue channel's narrowband filter (OIII: 500.68 nm). Used "
                    "with Filters: Narrowband lines.",
            .kind = wavelength_parameter(500.68),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
        ParameterDeclaration{
            .identifier = "blue_width",
            .label = "Blue width",
            .help = "The full width of the blue channel's narrowband filter. Used with Filters: "
                    "Narrowband lines.",
            .kind = bandwidth_parameter(),
            .used_when = shown_with("filters", {"narrowband"}),
            .group = camera_group},
    };
}

ParameterDeclaration star_limit_parameter() {
    return ParameterDeclaration{
        .identifier = "star_limit",
        .label = "Catalogue stars",
        .help = "Which stars of the field are asked for: automatically the brightest down to "
                "G = 15, where the catalogue's spectra end, or down to a brighter magnitude "
                "limit. Automatically, a catalogue that ends sooner, such as a local catalogue "
                "offline, gives the stars it holds, and a warning says how deep they go.",
        .kind = ChoiceParameter{.options = {{.identifier = "automatic",
                                             .label = "Automatic",
                                             .help = "The brightest stars with a spectrum, "
                                                     "down to G = 15 or as deep as the "
                                                     "catalogue goes, at most Most stars."},
                                            {.identifier = "magnitude",
                                             .label = "Magnitude limit",
                                             .help = "The stars down to the magnitude "
                                                     "limit, at most Most stars."}},
                                .default_value = "automatic"},
        .group = "Stars"};
}

ParameterDeclaration magnitude_limit_parameter() {
    return ParameterDeclaration{
        .identifier = "magnitude_limit",
        .label = "Magnitude limit",
        .help = "The faintest stars asked for, in Gaia's G magnitude. A brighter limit asks "
                "for fewer stars and spectra. Used with Catalogue stars: Magnitude limit.",
        .kind = RealParameter{.default_value = 13.0,
                              .minimum = 6.0,
                              .maximum = 15.0,
                              .step = 0.1,
                              .scale = ControlScale::linear,
                              .unit = "mag",
                              .decimals = 1},
        .used_when = used_with("star_limit", {"magnitude"}),
        .group = "Stars"};
}

ParameterDeclaration solve_first_parameter() {
    return ParameterDeclaration{
        .identifier = "solve_first",
        .label = "Solve first if the image has no solution",
        .help = "On: an image without an astrometric solution is plate solved first, from "
                "the position and scale in its header, and the solution is written into its "
                "header keywords. Off: such an image is refused.",
        .kind = BooleanParameter{.default_value = false},
        .group = "Stars"};
}

ParameterDeclaration saturation_level_parameter() {
    return ParameterDeclaration{
        .identifier = "saturation_level",
        .label = "Saturation level",
        .help = "A star with a sample at or above this level in its aperture counts as "
                "saturated and is left out. 0 recognises saturated stars by their flat top "
                "alone.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = 0.0,
                              .maximum = 1.0,
                              .step = 0.001,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 4},
        .advanced = true};
}

ParameterDeclaration search_radius_parameter() {
    return ParameterDeclaration{
        .identifier = "search_radius",
        .label = "Search radius",
        .help = "How far from where the solution puts a catalogue star the star found in the "
                "image may lie.",
        .kind = RealParameter{.default_value = 3.0,
                              .minimum = 0.5,
                              .maximum = 50.0,
                              .step = 0.5,
                              .scale = ControlScale::logarithmic,
                              .unit = "px",
                              .decimals = 1},
        .advanced = true};
}

ParameterDeclaration aperture_parameter() {
    return ParameterDeclaration{
        .identifier = "aperture",
        .label = "Aperture",
        .help = "The radius of the circle in which a star's light is summed, in FWHMs of the "
                "stars. 2 holds nearly all of it.",
        .kind = RealParameter{.default_value = 2.0,
                              .minimum = 1.0,
                              .maximum = 5.0,
                              .step = 0.1,
                              .scale = ControlScale::linear,
                              .unit = "FWHM",
                              .decimals = 1},
        .advanced = true};
}

CameraResponse chosen_camera(const ParameterSet& parameters) {
    // Each channel's curve, the filter in front, the glass; then the sensor: the order of
    // earlier versions, which had no glass, so that their settings give the same factors.
    const std::string& camera = parameters.choice("camera");
    const std::optional<Curve> front = optional_filter(parameters, "front_filter");
    std::optional<Curve> glass;
    std::array<Curve, 3> channels;
    Curve sensor = *find_curve("flat_qe");
    if (camera == camera_not_known) {
        channels = ideal_bands();
    } else {
        glass = optional_filter(parameters, "glass");
        if (camera == camera_colour) {
            channels = chosen_colour_sensor(parameters, "colour_sensor");
        } else {
            const std::array<const char*, 3> names{"red", "green", "blue"};
            for (std::size_t c = 0; c < 3; ++c) {
                const std::string name = names[c];
                channels[c] = parameters.choice("filters") == "narrowband"
                                  ? narrowband_filter(parameters.real(name + "_centre"),
                                                      parameters.real(name + "_width"))
                                  : chosen_curve(parameters, name + "_filter", CurveKind::filter);
            }
            sensor = chosen_curve(parameters, "sensor", CurveKind::sensor);
        }
    }
    return camera_of(channels, front, glass, std::move(sensor));
}

} // namespace starbench::detail
