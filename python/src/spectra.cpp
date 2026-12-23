// SPDX-License-Identifier: GPL-3.0-or-later

// The spectrophotometric colour calibration from Python: curves over wavelength (listing,
// reading, importing), synthetic photometry, the fit of the colour factors on arrays, the
// photometry of stars at given positions, the whole calibration of an image, and what an image's
// header suggests for the camera (starbench/camera_suggestions.h). The image functions run with
// the GIL released; see module.cpp for the rules on engine calls, progress
// and cancellation. Curve errors are std::invalid_argument and reach Python as ValueError.

#include "binding.h"

#include <starbench/camera_suggestions.h>
#include <starbench/image_io.h>
#include <starbench/spcc_database.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_catalogue.h>
#include <starbench/star_colour.h>
#include <starbench/star_photometry.h>
#include <starbench/synthetic_photometry.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::python {

namespace {

/// Runs an engine call with the GIL released, with progress 0 before.
template <typename Work> void run_engine_call(ProgressBridge& bridge, const Work& work) {
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        work();
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
}

using Array = py::array_t<double, py::array::c_style | py::array::forcecast>;

py::array_t<double> vector_array(const std::vector<double>& values) {
    py::array_t<double> array(static_cast<py::ssize_t>(values.size()));
    auto view = array.mutable_unchecked<1>();
    for (std::size_t i = 0; i < values.size(); ++i) {
        view(static_cast<py::ssize_t>(i)) = values[i];
    }
    return array;
}

std::filesystem::path folder_argument(const py::object& folder) {
    return folder.is_none() ? std::filesystem::path() : folder.cast<std::filesystem::path>();
}

CurveKind kind_argument(const std::string& text) {
    const std::optional<CurveKind> kind = curve_kind_from_identifier(text);
    if (!kind) {
        throw py::value_error("unknown kind '" + text +
                              "' (use 'filter', 'sensor' or 'white_reference')");
    }
    return *kind;
}

py::dict curve_dict(const Curve& curve, bool built_in) {
    std::vector<double> wavelengths;
    std::vector<double> values;
    for (const CurvePoint& point : curve.points()) {
        wavelengths.push_back(point.wavelength);
        values.push_back(point.value);
    }
    py::dict entry;
    entry["identifier"] = curve.identifier();
    entry["name"] = curve.name();
    entry["kind"] = std::string(curve_kind_identifier(curve.kind()));
    entry["source"] = curve.source();
    const std::optional<CurveResponse>& response = curve.info().response;
    entry["response"] = response
                            ? py::object(py::str(std::string(curve_response_identifier(*response))))
                            : py::object(py::none());
    entry["built_in"] = built_in;
    // The description of a collection's curve; None for the built-in and imported ones.
    const std::optional<CollectionEntry>& collected = curve.info().collection;
    const auto text = [&](const std::string CollectionEntry::*member) -> py::object {
        return collected ? py::object(py::str((*collected).*member)) : py::object(py::none());
    };
    entry["collection"] = text(&CollectionEntry::collection);
    entry["file"] = text(&CollectionEntry::file);
    entry["maker"] = text(&CollectionEntry::maker);
    entry["model"] = text(&CollectionEntry::model);
    entry["type"] =
        collected ? py::object(py::str(std::string(collection_curve_type_text(collected->type))))
                  : py::object(py::none());
    entry["channel"] = text(&CollectionEntry::channel);
    entry["quality"] =
        collected ? py::object(py::int_(collected->quality)) : py::object(py::none());
    entry["quality_text"] =
        collected ? py::object(py::str(std::string(curve_quality_text(collected->quality))))
                  : py::object(py::none());
    entry["data_source"] = text(&CollectionEntry::data_source);
    entry["wavelength"] = vector_array(wavelengths);
    entry["value"] = vector_array(values);
    return entry;
}

bool is_builtin(const std::string& identifier) {
    for (const Curve& curve : builtin_curves()) {
        if (curve.identifier() == identifier) {
            return true;
        }
    }
    return false;
}

/// A curve from Python: the identifier of an available curve, a dict as spectral_curves() gives, or
/// a pair (wavelength, value) of array-likes, which makes a curve of the given kind.
Curve curve_argument(const py::handle& object, CurveKind kind, const std::filesystem::path& folder,
                     const char* what) {
    if (py::isinstance<py::str>(object)) {
        const std::string identifier = object.cast<std::string>();
        std::optional<Curve> curve = find_curve(identifier, folder);
        if (!curve) {
            throw py::value_error(std::string(what) + ": there is no curve '" + identifier + "'");
        }
        return std::move(*curve);
    }
    py::object wavelengths;
    py::object values;
    std::string identifier = "array";
    if (py::isinstance<py::dict>(object)) {
        const py::dict entry = py::reinterpret_borrow<py::dict>(object);
        wavelengths = entry["wavelength"];
        values = entry["value"];
        if (entry.contains("identifier")) {
            identifier = entry["identifier"].cast<std::string>();
        }
        if (entry.contains("kind")) {
            kind = kind_argument(entry["kind"].cast<std::string>());
        }
    } else if (py::isinstance<py::tuple>(object) || py::isinstance<py::list>(object)) {
        const py::sequence pair = py::reinterpret_borrow<py::sequence>(object);
        if (pair.size() != 2) {
            throw py::value_error(std::string(what) +
                                  ": a curve is an identifier, a dict or a pair (wavelength, "
                                  "value)");
        }
        wavelengths = pair[0];
        values = pair[1];
    } else {
        throw py::type_error(std::string(what) +
                             ": a curve is an identifier, a dict or a pair (wavelength, value)");
    }
    const Array w = Array::ensure(wavelengths);
    const Array v = Array::ensure(values);
    if (!w || !v || w.ndim() != 1 || v.ndim() != 1 || w.size() != v.size()) {
        throw py::value_error(std::string(what) +
                              ": wavelength and value must be 1-D arrays of the same length");
    }
    std::vector<CurvePoint> points;
    for (py::ssize_t i = 0; i < w.size(); ++i) {
        points.push_back({w.at(i), v.at(i)});
    }
    return Curve(CurveInfo{.identifier = identifier,
                           .name = identifier,
                           .kind = kind,
                           .source = "Given from Python"},
                 std::move(points));
}

/// Channels: a list of channels, each a curve or a list of curves (its filters).
std::vector<ChannelResponse> channels_argument(const py::sequence& channels,
                                               const std::filesystem::path& folder) {
    std::vector<ChannelResponse> result;
    for (std::size_t c = 0; c < channels.size(); ++c) {
        const py::object channel = channels[c];
        ChannelResponse response;
        response.name = "channel " + std::to_string(c + 1);
        if (py::isinstance<py::list>(channel)) {
            for (const py::handle filter : py::reinterpret_borrow<py::list>(channel)) {
                response.filters.push_back(
                    curve_argument(filter, CurveKind::filter, folder, "channels"));
            }
        } else {
            response.filters.push_back(
                curve_argument(channel, CurveKind::filter, folder, "channels"));
        }
        result.push_back(std::move(response));
    }
    return result;
}

Curve sensor_argument(const py::object& sensor, const std::filesystem::path& folder) {
    return sensor.is_none() ? Curve() : curve_argument(sensor, CurveKind::sensor, folder, "sensor");
}

Detector detector_argument(const std::string& text) {
    if (text == "photon_counting") {
        return Detector::photon_counting;
    }
    if (text == "energy_integrating") {
        return Detector::energy_integrating;
    }
    throw py::value_error("unknown detector '" + text +
                          "' (use 'photon_counting' or 'energy_integrating')");
}

SpectrumGrid grid_argument(const py::object& wavelength) {
    const Array w = Array::ensure(wavelength);
    if (!w || w.ndim() != 1) {
        throw py::value_error("wavelength must be a 1-D array");
    }
    return SpectrumGrid(w.data(), w.data() + w.size());
}

/// Rows of a 2-D array (or one row of a 1-D array) with a given number of columns.
std::vector<std::vector<double>> rows_argument(const py::object& object, std::size_t columns,
                                               const char* what) {
    const Array array = Array::ensure(object);
    if (!array || (array.ndim() != 1 && array.ndim() != 2) ||
        static_cast<std::size_t>(array.shape(array.ndim() - 1)) != columns) {
        throw py::value_error(std::string(what) + " must have " + std::to_string(columns) +
                              " values per row");
    }
    const std::size_t rows = array.ndim() == 1 ? 1 : static_cast<std::size_t>(array.shape(0));
    std::vector<std::vector<double>> result(rows);
    for (std::size_t r = 0; r < rows; ++r) {
        result[r].assign(array.data() + r * columns, array.data() + (r + 1) * columns);
    }
    return result;
}

py::dict line_dict(const ColourLine& line) {
    py::dict entry;
    entry["intercept"] = line.intercept;
    entry["slope"] = line.slope;
    entry["intercept_error"] = line.intercept_error;
    entry["slope_error"] = line.slope_error;
    entry["intrinsic_scatter"] = line.intrinsic_scatter;
    entry["scatter"] = line.scatter;
    entry["white_expected"] = line.white_expected;
    entry["white_measured"] = line.white_measured;
    entry["white_error"] = line.white_error;
    entry["expected_lowest"] = line.expected_lowest;
    entry["expected_highest"] = line.expected_highest;
    entry["used"] = line.used;
    entry["rejected"] = line.rejected;
    entry["slope_fixed"] = line.slope_fixed;
    return entry;
}

py::dict fit_dict(const ColourFitResult& fit) {
    py::dict result;
    result["factors"] = py::make_tuple(fit.factors[0], fit.factors[1], fit.factors[2]);
    result["factor_errors"] =
        py::make_tuple(fit.factor_errors[0], fit.factor_errors[1], fit.factor_errors[2]);
    result["lines"] = py::make_tuple(line_dict(fit.lines[0]), line_dict(fit.lines[1]));
    result["used"] = fit.used;
    result["rejected"] = fit.rejected;
    result["unusable"] = fit.unusable;
    result["refusal"] = fit.refusal ? py::object(py::str(*fit.refusal)) : py::object(py::none());
    result["warnings"] = fit.warnings;
    const auto n = static_cast<py::ssize_t>(fit.stars.size());
    py::array_t<bool> usable(n);
    py::array_t<bool> used(std::vector<py::ssize_t>{n, 2});
    std::array<py::array_t<double>, 5> columns;
    for (auto& column : columns) {
        column = py::array_t<double>(std::vector<py::ssize_t>{n, 2});
    }
    for (py::ssize_t i = 0; i < n; ++i) {
        const ColourFitStarResult& star = fit.stars[static_cast<std::size_t>(i)];
        usable.mutable_at(i) = star.usable;
        for (py::ssize_t k = 0; k < 2; ++k) {
            const auto colour = static_cast<std::size_t>(k);
            used.mutable_at(i, k) = star.used[colour];
            columns[0].mutable_at(i, k) = star.expected[colour];
            columns[1].mutable_at(i, k) = star.measured[colour];
            columns[2].mutable_at(i, k) = star.residual[colour];
            columns[3].mutable_at(i, k) = star.sigma[colour];
            columns[4].mutable_at(i, k) = star.weight[colour];
        }
    }
    py::dict stars;
    stars["usable"] = usable;
    stars["expected"] = columns[0];
    stars["measured"] = columns[1];
    stars["residual"] = columns[2];
    stars["sigma"] = columns[3];
    stars["weight"] = columns[4];
    stars["used"] = used;
    result["stars"] = stars;
    return result;
}

ColourFitOptions fit_options(bool free_slope, double rejection, std::size_t fewest_stars,
                             double largest_factor_error, double largest_slope,
                             const std::string& normalisation, const std::string& white_point) {
    ColourFitOptions options;
    options.free_slope = free_slope;
    options.rejection = rejection;
    options.fewest_stars = fewest_stars;
    options.largest_factor_error = largest_factor_error;
    options.largest_slope = largest_slope;
    if (normalisation == "green") {
        options.normalisation = FactorNormalisation::green;
    } else if (normalisation == "largest") {
        options.normalisation = FactorNormalisation::largest;
    } else {
        throw py::value_error("unknown normalisation '" + normalisation +
                              "' (use 'green' or 'largest')");
    }
    if (white_point == "reference") {
        options.white_point = WhitePoint::reference;
    } else if (white_point == "median_star") {
        options.white_point = WhitePoint::median_star;
    } else {
        throw py::value_error("unknown white_point '" + white_point +
                              "' (use 'reference' or 'median_star')");
    }
    return options;
}

std::vector<StarPosition> positions_argument(const py::object& positions) {
    std::vector<StarPosition> result;
    const Array array = Array::ensure(positions);
    if (!array || array.ndim() != 2 || array.shape(1) != 2) {
        throw py::value_error("positions must be an array of shape (n, 2): x, y");
    }
    for (py::ssize_t i = 0; i < array.shape(0); ++i) {
        result.push_back({array.at(i, 0), array.at(i, 1)});
    }
    return result;
}

py::dict photometry_dict(const StarPhotometryResult& result, std::size_t channels) {
    const auto n = static_cast<py::ssize_t>(result.stars.size());
    const auto c = static_cast<py::ssize_t>(channels);
    std::array<py::array_t<double>, 4> per_channel;
    for (auto& array : per_channel) {
        array = py::array_t<double>(std::vector<py::ssize_t>{n, c});
    }
    py::array_t<double> centre(std::vector<py::ssize_t>{n, 2});
    py::array_t<double> fwhm(n);
    std::array<py::array_t<bool>, 5> flags;
    for (auto& flag : flags) {
        flag = py::array_t<bool>(n);
    }
    for (py::ssize_t i = 0; i < n; ++i) {
        const StarPhotometry& star = result.stars[static_cast<std::size_t>(i)];
        centre.mutable_at(i, 0) = star.x;
        centre.mutable_at(i, 1) = star.y;
        fwhm.mutable_at(i) = star.fwhm;
        for (py::ssize_t k = 0; k < c; ++k) {
            const auto channel = static_cast<std::size_t>(k);
            per_channel[0].mutable_at(i, k) = star.flux[channel];
            per_channel[1].mutable_at(i, k) = star.uncertainty[channel];
            per_channel[2].mutable_at(i, k) = star.background[channel];
            per_channel[3].mutable_at(i, k) = star.signal_to_noise[channel];
        }
        flags[0].mutable_at(i) = star.found;
        flags[1].mutable_at(i) = star.saturated;
        flags[2].mutable_at(i) = star.blended;
        flags[3].mutable_at(i) = star.edge;
        flags[4].mutable_at(i) = star.usable();
    }
    py::dict stars;
    stars["position"] = centre;
    stars["fwhm"] = fwhm;
    stars["flux"] = per_channel[0];
    stars["uncertainty"] = per_channel[1];
    stars["background"] = per_channel[2];
    stars["signal_to_noise"] = per_channel[3];
    stars["found"] = flags[0];
    stars["saturated"] = flags[1];
    stars["blended"] = flags[2];
    stars["edge"] = flags[3];
    stars["usable"] = flags[4];
    py::dict entry;
    entry["found"] = result.found;
    entry["fwhm"] = result.fwhm;
    entry["aperture_radius"] = result.aperture_radius;
    entry["annulus_inner"] = result.annulus_inner;
    entry["annulus_outer"] = result.annulus_outer;
    entry["stars"] = stars;
    return entry;
}

StarPhotometryOptions photometry_options(double search_radius, double aperture,
                                         double annulus_inner, double annulus_outer,
                                         double saturation_level, double gain) {
    StarPhotometryOptions options;
    options.search_radius = search_radius;
    options.aperture = aperture;
    options.annulus_inner = annulus_inner;
    options.annulus_outer = annulus_outer;
    options.saturation_level = saturation_level;
    options.gain = gain;
    return options;
}

// --- The functions ----------------------------------------------------------------------------

py::list curves_list(const py::object& folder) {
    std::vector<std::string> problems;
    py::list result;
    const std::size_t builtin = builtin_curves().size();
    const std::vector<Curve> listed = available_curves(folder_argument(folder), &problems);
    for (std::size_t i = 0; i < listed.size(); ++i) {
        result.append(curve_dict(listed[i], i < builtin));
    }
    raise_warnings(problems);
    return result;
}

py::dict curve_entry(const std::string& identifier, const py::object& folder) {
    const std::optional<Curve> curve = find_curve(identifier, folder_argument(folder));
    if (!curve) {
        throw py::key_error("there is no curve '" + identifier + "'");
    }
    return curve_dict(*curve, is_builtin(identifier));
}

CurveImportOptions import_options(const std::string& kind, const std::string& identifier,
                                  const std::string& name, std::size_t column,
                                  const std::optional<std::string>& response) {
    CurveImportOptions options;
    options.kind = kind_argument(kind);
    if (response) {
        options.response = curve_response_from_identifier(*response);
        if (!options.response) {
            throw py::value_error("unknown response '" + *response +
                                  "' (use 'filter' or 'colour_sensor')");
        }
    }
    options.identifier = identifier;
    options.name = name;
    options.column = column;
    return options;
}

py::dict read_curve(const std::filesystem::path& path, const std::string& kind,
                    const std::string& identifier, const std::string& name, std::size_t column,
                    const std::optional<std::string>& response) {
    return curve_dict(
        read_curve_file(path, import_options(kind, identifier, name, column, response)), false);
}

py::dict import_curve(const std::filesystem::path& path, const std::string& kind,
                      const std::string& identifier, const std::string& name, std::size_t column,
                      const std::optional<std::string>& response, bool replace,
                      const py::object& folder) {
    return curve_dict(import_curve_file(path,
                                        import_options(kind, identifier, name, column, response),
                                        replace, folder_argument(folder)),
                      false);
}

py::array_t<double> synthetic_signals(const py::object& wavelength, const py::object& flux,
                                      const py::sequence& channels, const py::object& sensor,
                                      const std::string& detector, const py::object& folder) {
    const std::filesystem::path place = folder_argument(folder);
    SyntheticPhotometry photometry(grid_argument(wavelength), channels_argument(channels, place),
                                   sensor_argument(sensor, place), detector_argument(detector));
    const Array fluxes = Array::ensure(flux);
    if (!fluxes || (fluxes.ndim() != 1 && fluxes.ndim() != 2)) {
        throw py::value_error("flux must be an array of shape (m,) or (n, m)");
    }
    const std::vector<std::vector<double>> rows =
        rows_argument(flux, photometry.grid().size(), "flux");
    const auto n = static_cast<py::ssize_t>(rows.size());
    const auto c = static_cast<py::ssize_t>(photometry.channel_count());
    py::array_t<double> result(std::vector<py::ssize_t>{n, c});
    for (py::ssize_t i = 0; i < n; ++i) {
        const std::vector<double> signals = photometry.signals(rows[static_cast<std::size_t>(i)]);
        for (py::ssize_t k = 0; k < c; ++k) {
            result.mutable_at(i, k) = signals[static_cast<std::size_t>(k)];
        }
    }
    if (fluxes.ndim() == 1) {
        return result.attr("reshape")(c).cast<py::array_t<double>>();
    }
    return result;
}

py::array_t<double> curve_signals(const py::object& spectrum, const py::sequence& channels,
                                  const py::object& sensor, const std::string& detector,
                                  const py::object& folder) {
    const std::filesystem::path place = folder_argument(folder);
    const Curve source = curve_argument(spectrum, CurveKind::white_reference, place, "spectrum");
    const Curve qe = sensor_argument(sensor, place);
    std::vector<double> signals;
    for (const ChannelResponse& channel : channels_argument(channels, place)) {
        signals.push_back(synthetic_signal(source, channel, qe, detector_argument(detector)));
    }
    return vector_array(signals);
}

py::dict fit(const py::object& measured, const py::object& expected, const py::object& white,
             const py::object& uncertainty, bool free_slope, double rejection,
             std::size_t fewest_stars, double largest_factor_error, double largest_slope,
             const std::string& normalisation, const std::string& white_point) {
    const std::vector<std::vector<double>> m = rows_argument(measured, 3, "measured");
    const std::vector<std::vector<double>> e = rows_argument(expected, 3, "expected");
    if (m.size() != e.size()) {
        throw py::value_error("measured and expected must have the same number of rows");
    }
    std::vector<std::vector<double>> u(m.size(), std::vector<double>(3, 0.0));
    if (!uncertainty.is_none()) {
        u = rows_argument(uncertainty, 3, "uncertainty");
        if (u.size() != m.size()) {
            throw py::value_error("uncertainty must have as many rows as measured");
        }
    }
    const std::vector<std::vector<double>> w = rows_argument(white, 3, "white");
    std::vector<ColourFitStar> stars(m.size());
    for (std::size_t i = 0; i < m.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            stars[i].measured[c] = m[i][c];
            stars[i].expected[c] = e[i][c];
            stars[i].uncertainty[c] = u[i][c];
        }
    }
    return fit_dict(
        fit_colour(stars, {w[0][0], w[0][1], w[0][2]},
                   fit_options(free_slope, rejection, fewest_stars, largest_factor_error,
                               largest_slope, normalisation, white_point)));
}

py::dict measure_fluxes(const py::object& source, const py::object& positions, double search_radius,
                        double aperture, double annulus_inner, double annulus_outer,
                        double saturation_level, double gain, long long threads,
                        const ProgressObject& progress) {
    const StarPhotometryOptions options = photometry_options(search_radius, aperture, annulus_inner,
                                                             annulus_outer, saturation_level, gain);
    const std::vector<StarPosition> places = positions_argument(positions);
    const CallOptions call_settings = call_options(threads, progress);
    const Image image = image_value(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    StarPhotometryResult result;
    run_engine_call(bridge, [&] { result = measure_star_fluxes(image, places, options, context); });
    py::dict entry = photometry_dict(result, image.channels());
    bridge.report(1.0);
    return entry;
}

py::dict calibrate(const py::object& source, const py::object& positions,
                   const py::object& wavelength, const py::object& flux,
                   const py::sequence& channels, const py::object& sensor, const py::object& white,
                   const std::string& detector, double search_radius, double aperture,
                   double annulus_inner, double annulus_outer, double saturation_level, double gain,
                   double lowest_signal_to_noise, bool free_slope, double rejection,
                   std::size_t fewest_stars, double largest_factor_error, double largest_slope,
                   const std::string& normalisation, const std::string& white_point,
                   const py::object& folder, long long threads, const ProgressObject& progress) {
    const std::filesystem::path place = folder_argument(folder);
    SpectralColourOptions options;
    options.photometry = photometry_options(search_radius, aperture, annulus_inner, annulus_outer,
                                            saturation_level, gain);
    options.fit = fit_options(free_slope, rejection, fewest_stars, largest_factor_error,
                              largest_slope, normalisation, white_point);
    options.lowest_signal_to_noise = lowest_signal_to_noise;
    if (channels.size() != 3) {
        throw py::value_error("channels must hold three channels: red, green and blue");
    }
    CameraResponse camera;
    std::vector<ChannelResponse> responses = channels_argument(channels, place);
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] = std::move(responses[c]);
    }
    camera.channels[0].name = "red";
    camera.channels[1].name = "green";
    camera.channels[2].name = "blue";
    camera.sensor = sensor_argument(sensor, place);
    camera.detector = detector_argument(detector);
    const Curve white_reference =
        white.is_none() ? Curve()
                        : curve_argument(white, CurveKind::white_reference, place, "white");
    const SpectrumGrid grid = grid_argument(wavelength);
    const std::vector<StarPosition> places = positions_argument(positions);
    const std::vector<std::vector<double>> spectra = rows_argument(flux, grid.size(), "flux");
    if (spectra.size() != places.size()) {
        throw py::value_error("flux must have one row per position");
    }
    std::vector<SpectralStar> stars;
    for (std::size_t i = 0; i < places.size(); ++i) {
        stars.push_back({places[i], spectra[i]});
    }
    const CallOptions call_settings = call_options(threads, progress);
    const Image image = image_value(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    SpectralColourReport report;
    run_engine_call(bridge, [&] {
        report = calibrate_colour_from_spectra(image, grid, stars, camera, white_reference, options,
                                               context);
    });
    py::dict result = fit_dict(report.fit);
    result["photometry"] = photometry_dict(report.photometry, image.channels());
    py::array_t<double> expected(
        std::vector<py::ssize_t>{static_cast<py::ssize_t>(stars.size()), 3});
    py::array_t<long long> fit_index(static_cast<py::ssize_t>(stars.size()));
    for (std::size_t i = 0; i < stars.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            expected.mutable_at(static_cast<py::ssize_t>(i), static_cast<py::ssize_t>(c)) =
                report.expected[i][c];
        }
        fit_index.mutable_at(static_cast<py::ssize_t>(i)) =
            report.fit_index[i] == SIZE_MAX ? -1 : static_cast<long long>(report.fit_index[i]);
    }
    result["expected"] = expected;
    result["left_out"] = report.left_out;
    result["fit_index"] = fit_index;
    result["white_expected"] = py::make_tuple(report.white_expected[0], report.white_expected[1],
                                              report.white_expected[2]);
    result["uncovered_share"] = py::make_tuple(report.uncovered_share[0], report.uncovered_share[1],
                                               report.uncovered_share[2]);
    bridge.report(1.0);
    return result;
}

/// What the header of an image or image file suggests for the camera, as a list of dicts.
py::list camera_suggestions(const py::handle& source, const py::object& folder) {
    ImageMetadata metadata;
    std::size_t channels = 0;
    std::string cfa_element;
    if (py::isinstance<PyImage>(source)) {
        PyImage& image = image_argument(source, "camera_suggestions");
        const ImageLock lock(image);
        metadata = image.storage->metadata();
        channels = image.storage->channels();
    } else {
        const auto path = source.cast<std::filesystem::path>();
        const EngineCall call;
        const py::gil_scoped_release release;
        ImageFileInfo info = inspect_image(path);
        metadata = std::move(info.metadata);
        channels = info.channels;
        cfa_element = info.cfa_pattern;
    }
    const std::filesystem::path chosen = folder_argument(folder);
    CameraSuggestions suggestions;
    std::vector<std::string> problems;
    {
        const EngineCall call;
        const py::gil_scoped_release release;
        const std::vector<Curve> known = available_curves(chosen);
        const std::vector<CameraTableEntry> table = camera_table(&problems, chosen);
        suggestions = suggest_camera(metadata, channels, known, table, cfa_element);
    }
    static constexpr std::array<const char*, 4> topics{"camera_kind", "sensor", "front_filter",
                                                       "channel_filters"};
    static constexpr std::array<const char*, 4> states{"suggested", "ambiguous", "unknown",
                                                       "unusable"};
    py::list list;
    for (const CameraSuggestion& finding : suggestions.findings) {
        py::dict settings;
        for (const auto& [identifier, value] : finding.settings) {
            settings[py::str(identifier)] =
                std::visit([](const auto& item) -> py::object { return py::cast(item); }, value);
        }
        py::dict entry;
        entry["topic"] = topics[static_cast<std::size_t>(finding.topic)];
        entry["status"] = states[static_cast<std::size_t>(finding.status)];
        entry["certain"] = finding.certain;
        entry["keywords"] = finding.keywords;
        entry["header_text"] = finding.header_text;
        entry["suggestion"] = finding.suggestion;
        entry["camera"] = finding.matched_camera;
        entry["candidates"] = finding.candidates;
        entry["settings"] = settings;
        entry["text"] = finding.text;
        list.append(entry);
    }
    raise_warnings(problems);
    return list;
}

} // namespace

void register_spectra(py::module_& m) {
    m.def("import_temperature_table", &import_temperature_table, py::arg("file"),
          py::call_guard<py::gil_scoped_release>(),
          "Use a local BP-RP, Teff table for this user. Replaces the saved pairs.");
    m.def("reset_temperature_table", &reset_temperature_table,
          py::call_guard<py::gil_scoped_release>(),
          "Remove Starbench's local copy and restore the formula.");
    m.def(
        "temperature_table_status",
        [] {
            std::string problem;
            const auto scale = temperature_scale(&problem);
            py::dict result;
            result["rows"] = scale->size();
            result["problem"] = problem;
            return result;
        },
        "Number of local BP-RP rows (zero for the formula) and any loading problem.");
    m.def(
        "temperature_from_bp_rp",
        [](double colour) { return temperature_from_bp_rp(colour).temperature; }, py::arg("bp_rp"),
        "Colour temperature in kelvin on the current scale.");
    m.def("bp_rp_from_temperature", &bp_rp_from_temperature, py::arg("temperature"),
          "Gaia BP-RP on the current scale for a temperature in kelvin.");
    m.def("spcc_database_installed", &spcc_database_installed,
          "Whether the verified Siril SPCC database is available offline.");
    m.def(
        "download_spcc_database",
        [](bool allow_download) {
            if (!allow_download) {
                throw CurveError("Set allow_download=True to contact gitlab.com for Siril SPCC");
            }
            py::gil_scoped_release release;
            download_spcc_database(*curl_transport(), true);
        },
        py::kw_only(), py::arg("allow_download").noconvert() = false,
        "Download the optional Siril SPCC database from gitlab.com for offline use. "
        "Includes CC BY-NC-SA 4.0 data. Consent applies to this call only.");
    m.def("spectral_curves", &curves_list, py::kw_only(), py::arg("folder") = py::none(),
          "The curves over wavelength for the colour calibration: the built-in ones, then the "
          "curves of cameras, filters and white references of the installed "
          "collections (Starbench and optional Siril SPCC), then the imported ones of "
          "folder (by default the folder of imported curves, see spectral_curve_folder). "
          "Each is a dict: 'identifier', 'name', 'kind' ('filter', 'sensor' or "
          "'white_reference'), 'source', 'built_in', and numpy arrays 'wavelength' (nm) and "
          "'value'. Filters and sensors have fractions from 0 to 1; white references F_lambda "
          "on any scale. A collection's curve also has 'collection' (its name), 'file', "
          "'maker', 'model' (the channels of one colour sensor share it), 'type' ('mono "
          "sensor', 'colour sensor', 'mono filter', 'filter for the whole camera', \"camera's "
          "built-in filter\", 'white reference'), 'channel', 'quality' (1 to 5), "
          "'quality_text' and 'data_source'; these are None for the other curves. 'response' is "
          "'filter' or 'colour_sensor' for an imported curve whose import said whose response it "
          "is, otherwise None.");
    m.def("spectral_curve", &curve_entry, py::arg("identifier"), py::kw_only(),
          py::arg("folder") = py::none(),
          "The available curve of an identifier, as a dict as spectral_curves() gives. Raises "
          "KeyError "
          "if there is none.");
    m.def("read_spectral_curve", &read_curve, py::arg("path"), py::kw_only(), py::arg("kind"),
          py::arg("identifier") = "", py::arg("name") = "", py::arg("column") = 2,
          py::arg("response") = py::none(),
          "Reads a curve from a text file without keeping it: wavelength in column 1, the value "
          "in column (from 2), separated by a comma, semicolon, tab or spaces, with an optional "
          "header line; units as docs/formats/spectral-curves.md says. kind: 'filter', 'sensor' or "
          "'white_reference'. response, for the kind 'filter': 'filter' for the transmission of a "
          "filter, 'colour_sensor' for a channel of a colour sensor, which has the sensor's "
          "efficiency in it. Raises ValueError with the line for a file that cannot be read.");
    m.def("import_spectral_curve", &import_curve, py::arg("path"), py::kw_only(), py::arg("kind"),
          py::arg("identifier") = "", py::arg("name") = "", py::arg("column") = 2,
          py::arg("response") = py::none(), py::arg("replace") = false,
          py::arg("folder") = py::none(),
          "Reads a curve file as read_spectral_curve does and keeps it in folder (by default the "
          "folder "
          "of imported curves), so that spectral_curves() lists it. Returns its dict. Raises "
          "ValueError "
          "for a file that cannot be read, an identifier of a built-in curve or one imported "
          "already (unless replace).");
    m.def("camera_suggestions", &camera_suggestions, py::arg("source"), py::kw_only(),
          py::arg("folder") = py::none(),
          "What the header of an image (a starbench.Image, or the path of an image file) suggests "
          "for the camera of the colour calibration, from the curves and the camera table "
          "(cameras.tsv of Starbench's collection, and the user's own in folder, by default the "
          "folder of imported curves). A list of dicts, one per finding: 'topic' "
          "('camera_kind', 'sensor', 'front_filter', 'channel_filters'), 'status' ('suggested', "
          "'ambiguous', 'unknown', 'unusable'), 'certain' (follows from the data alone, as a "
          "mosaic pattern shows a colour camera), 'keywords' read, 'header_text', 'suggestion', "
          "'camera' (the camera matched), 'candidates' (where ambiguous), 'settings' (a dict of "
          "parameters of spectrophotometric_colour_calibration that take the suggestion; empty "
          "unless suggested) and 'text'. Nothing is applied: give the settings to apply_process "
          "or a ParameterSet.");
    m.def(
        "spectral_curve_folder", [] { return curve_folder(); },
        "The folder of imported curves: the one set with set_spectral_curve_folder, or the folder "
        "'curves' in the user's data folder of Starbench.");
    m.def(
        "set_spectral_curve_folder",
        [](const py::object& folder) { set_curve_folder(folder_argument(folder)); },
        py::arg("folder"), "Sets the folder of imported curves; None restores the default.");
    m.def("synthetic_signals", &synthetic_signals, py::arg("wavelength"), py::arg("flux"),
          py::arg("channels"), py::kw_only(), py::arg("sensor") = py::none(),
          py::arg("detector") = "photon_counting", py::arg("folder") = py::none(),
          "The signals of spectra sampled at wavelength (nm, rising) in channels: flux has shape "
          "(m,) or (n, m), F_lambda on any scale; the result (c,) or (n, c). A channel is a "
          "curve or a list of curves (its filters), a curve an identifier, a dict as curves() "
          "gives or a pair (wavelength, value); sensor a curve or None (a quantum efficiency of "
          "1). Photon counting gives electrons s^-1 m^-2 for F in W m^-2 nm^-1 (the integral of "
          "F T Q lambda / (h c)); energy_integrating W m^-2.");
    m.def("curve_signals", &curve_signals, py::arg("spectrum"), py::arg("channels"), py::kw_only(),
          py::arg("sensor") = py::none(), py::arg("detector") = "photon_counting",
          py::arg("folder") = py::none(),
          "The signals of a spectrum given as a curve (such as a white reference) in channels, "
          "as synthetic_signals.");
    m.def("fit_colour", &fit, py::arg("measured"), py::arg("expected"), py::arg("white"),
          py::kw_only(), py::arg("uncertainty") = py::none(), py::arg("free_slope") = true,
          py::arg("rejection") = 4.685, py::arg("fewest_stars") = 10,
          py::arg("largest_factor_error") = 0.05, py::arg("largest_slope") = 2.0,
          py::arg("normalisation") = "green", py::arg("white_point") = "reference",
          "Fits the colour factors from stars: measured, expected and uncertainty have shape "
          "(n, 3) (red, green, blue; uncertainty None or standard deviations, 0 where "
          "unknown), white the expected signals of the white reference. The lines ln(measured "
          "ratio) = a + b ln(expected ratio) for red and blue over green are fitted robustly "
          "(Tukey's biweight from a repeated-median start) and evaluated at the white "
          "reference. Returns a dict: 'factors' (red, green, blue), 'factor_errors' (relative), "
          "'lines' (two dicts), 'used', 'rejected', 'unusable', 'refusal' (a reason, or None), "
          "'warnings' and 'stars' (arrays per star and colour).");
    m.def("measure_star_fluxes", &measure_fluxes, py::arg("image"), py::arg("positions"),
          py::kw_only(), py::arg("search_radius") = 3.0, py::arg("aperture") = 2.0,
          py::arg("annulus_inner") = 3.0, py::arg("annulus_outer") = 5.0,
          py::arg("saturation_level") = 0.0, py::arg("gain") = 0.0, py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Measures the stars at positions (shape (n, 2): x, y, the centre of the top left "
          "pixel at 0.5, 0.5) in every channel: aperture photometry around the star found "
          "within search_radius pixels, the aperture and the background annulus in median "
          "FWHMs. Returns a dict with 'found', 'fwhm', the radii and 'stars': 'position', "
          "'fwhm', 'flux', 'uncertainty', 'background', 'signal_to_noise' (n, channels), and the "
          "flags 'found', 'saturated', 'blended', 'edge' and 'usable'. Releases the GIL.");
    m.def("calibrate_colour_from_spectra", &calibrate, py::arg("image"), py::arg("positions"),
          py::arg("wavelength"), py::arg("flux"), py::arg("channels"), py::kw_only(),
          py::arg("sensor") = py::none(), py::arg("white") = "black_body_5772",
          py::arg("detector") = "photon_counting", py::arg("search_radius") = 3.0,
          py::arg("aperture") = 2.0, py::arg("annulus_inner") = 3.0, py::arg("annulus_outer") = 5.0,
          py::arg("saturation_level") = 0.0, py::arg("gain") = 0.0,
          py::arg("lowest_signal_to_noise") = 10.0, py::arg("free_slope") = true,
          py::arg("rejection") = 4.685, py::arg("fewest_stars") = 10,
          py::arg("largest_factor_error") = 0.05, py::arg("largest_slope") = 2.0,
          py::arg("normalisation") = "green", py::arg("white_point") = "reference",
          py::arg("folder") = py::none(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          "The colour calibration of an RGB image from stars of known spectra: positions (n, 2), "
          "their spectra flux (n, m) sampled at wavelength (m,), the three channels and the "
          "sensor as for synthetic_signals, and the white reference (a curve, or None with "
          "white_point='median_star'). Returns the dict of fit_colour with 'photometry' (as "
          "measure_star_fluxes), 'expected' (n, 3), 'left_out' (a reason per star or ''), "
          "'fit_index' (row in 'stars', or -1), 'white_expected' and 'uncovered_share'. Apply "
          "the factors with colour_balance (keep_brightness=False), then neutral_background. "
          "Releases the GIL.");
}

} // namespace starbench::python
