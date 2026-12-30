// SPDX-License-Identifier: GPL-3.0-or-later

// World coordinates (starbench/world_coordinates.h), the star catalogue
// (starbench/star_catalogue.h) and the plate solver (starbench/plate_solver.h) for Python. Sky
// positions are tuples (ra, dec) in degrees, pixel positions tuples (x, y) in the engine's pixel
// coordinates (the centre of the top-left pixel is (0.5, 0.5)). The package's Python part
// (starbench/_catalogue.py) puts the public functions of the catalogue on these, with the default
// transport made with urllib.
//
// The transport. The engine sends its requests through an HttpTransport; here it is a Python
// callable transport(url, body, content_type) -> (status, content_type, body) with body as
// bytes. A callable that takes the keyword arguments timeout and time_limit (or **kwargs) gets
// the request's limits in seconds as well (None for the transport's own): timeout for the
// connection and for the silence before and within the answer, time_limit for the whole request.
// A callable with a parameter named byte_range fetches parts of files as well (the files of Gaia
// DR3 for bulk download): transport(url, None, None, byte_range=(first, last), timeout=...,
// time_limit=...) -> (status, content_type, body, file_size), file_size the length of the whole
// file from Content-Range or None; through other callables the files are not read.
// A query runs with the GIL released; the transport and the progress callback take the GIL for
// their call. An exception that the transport raises becomes a CatalogueError that names it (a
// TimeoutError a time-out, after which the next service of the chain is asked), except one that
// is not an Exception (KeyboardInterrupt, SystemExit): that one cancels the query and is raised to
// the caller once the engine has stopped, as is any exception of the progress callback. The plate
// solver and the spectrophotometric colour calibration (starbench/catalogue_colour_calibration.h)
// run the same way, with the catalogue they ask.

#include "binding.h"

#include <starbench/annotation.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/field_matching.h>
#include <starbench/flux_scale.h>
#include <starbench/plate_solver.h>
#include <starbench/reference_gradient.h>
#include <starbench/sky_survey.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace starbench::python {

namespace {

PyObject* catalogue_error_type = nullptr;

py::tuple sky_tuple(const SkyPosition& position) {
    return py::make_tuple(position.ra, position.dec);
}

SkyPosition sky_argument(const std::pair<double, double>& value) {
    if (!std::isfinite(value.first) || !std::isfinite(value.second) ||
        std::abs(value.second) > 90.0) {
        throw py::value_error("a sky position is (ra, dec) in degrees, with dec from -90 to 90");
    }
    return {value.first, value.second};
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

/// A SIP polynomial as a dict {(p, q): coefficient} of its terms that are not 0, and back.
py::dict polynomial_dict(const SipPolynomial& polynomial) {
    py::dict terms;
    for (int p = 0; p <= polynomial.order(); ++p) {
        for (int q = 0; p + q <= polynomial.order(); ++q) {
            if (const double c = polynomial.coefficient(p, q); c != 0.0) {
                terms[py::make_tuple(p, q)] = c;
            }
        }
    }
    return terms;
}

SipPolynomial polynomial_argument(const std::optional<py::dict>& terms, const char* name) {
    if (!terms || terms->empty()) {
        return {};
    }
    int order = 0;
    std::vector<std::tuple<int, int, double>> values;
    for (const auto& [key, value] : *terms) {
        const auto [p, q] = key.cast<std::pair<int, int>>();
        if (p < 0 || q < 0 || p + q > 9) {
            throw py::value_error(std::string(name) +
                                  ": the terms are (p, q) with p, q >= 0 and p + q <= 9");
        }
        order = std::max(order, p + q);
        values.emplace_back(p, q, value.cast<double>());
    }
    SipPolynomial polynomial(order);
    for (const auto& [p, q, value] : values) {
        polynomial.set_coefficient(p, q, value);
    }
    return polynomial;
}

/// The metadata of an image, copied under its lock.
ImageMetadata metadata_of(const py::handle& image, const char* function) {
    PyImage& py_image = image_argument(image, function);
    const ImageLock lock(py_image);
    return py_image.storage->metadata();
}

py::dict pointing_dict(const ApproximatePointing& pointing) {
    py::dict result;
    result["centre"] =
        pointing.centre ? py::object(sky_tuple(*pointing.centre)) : py::object(py::none());
    result["centre_keywords"] = pointing.centre_keywords;
    result["focal_length"] = pointing.focal_length;
    result["pixel_size"] = pointing.pixel_size;
    result["binning"] = pointing.binning;
    result["pixel_scale"] = pointing.pixel_scale;
    result["scale_keywords"] = pointing.scale_keywords;
    result["epoch"] = pointing.epoch;
    return result;
}

// --- The transport -----------------------------------------------------------------------------

/// What a query keeps from Python while it runs without the GIL: the exception to raise once the
/// engine has stopped.
using PythonFailure = TransportFailure;

/// Whether a callable takes the keyword arguments timeout and time_limit, or any keyword
/// argument. Called with the GIL held.
bool takes_limits(const py::object& callable) {
    try {
        const py::module_ inspect = py::module_::import("inspect");
        const py::object parameters = inspect.attr("signature")(callable).attr("parameters");
        const py::object any_keyword = inspect.attr("Parameter").attr("VAR_KEYWORD");
        bool timeout = false;
        bool time_limit = false;
        for (const py::handle parameter : parameters.attr("values")()) {
            if (py::object(parameter.attr("kind")).equal(any_keyword)) {
                return true;
            }
            const auto name = parameter.attr("name").cast<std::string>();
            timeout = timeout || name == "timeout";
            time_limit = time_limit || name == "time_limit";
        }
        return timeout && time_limit;
    } catch (py::error_already_set&) {
        // A callable without a signature that inspect can read gets the three arguments.
        return false;
    }
}

/// Whether a callable has a parameter named byte_range. Called with the GIL held.
bool takes_byte_range(const py::object& callable) {
    try {
        const py::module_ inspect = py::module_::import("inspect");
        const py::object parameters = inspect.attr("signature")(callable).attr("parameters");
        return parameters.contains("byte_range");
    } catch (py::error_already_set&) {
        return false;
    }
}

/// Seconds of a limit for Python; None for none.
py::object limit_seconds(std::chrono::milliseconds limit) {
    if (limit.count() <= 0) {
        return py::none();
    }
    return py::float_(static_cast<double>(limit.count()) / 1000.0);
}

/// The host of a URL, for messages.
std::string host_of(const std::string& url) {
    const auto scheme = url.find("://");
    const std::string rest = scheme == std::string::npos ? url : url.substr(scheme + 3);
    return rest.substr(0, rest.find('/'));
}

class PythonTransport final : public HttpTransport {
  public:
    PythonTransport(py::object callable, std::shared_ptr<PythonFailure> failure, EngineCall& call)
        : callable_(std::move(callable)), failure_(std::move(failure)), call_(call),
          limits_(takes_limits(callable_)), parts_(takes_byte_range(callable_)) {}

    ~PythonTransport() override {
        const py::gil_scoped_acquire gil;
        callable_ = py::object();
    }
    PythonTransport(const PythonTransport&) = delete;
    PythonTransport& operator=(const PythonTransport&) = delete;
    PythonTransport(PythonTransport&&) = delete;
    PythonTransport& operator=(PythonTransport&&) = delete;

    HttpResponse post(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        return send(request, cancel, true);
    }

    /// A GET: the callable gets None for the body and the content type.
    HttpResponse get(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        return send(request, cancel, false);
    }

    HttpResponse send(const HttpRequest& request, const std::atomic<bool>* cancel, bool post) {
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        const py::gil_scoped_acquire gil;
        try {
            const py::object body = post ? py::object(py::bytes(request.body)) : py::none();
            const py::object type = post ? py::object(py::str(request.content_type)) : py::none();
            const py::object answer =
                limits_ ? callable_(request.url, body, type,
                                    py::arg("timeout") = limit_seconds(
                                        std::max(request.connect_limit, request.silence_limit)),
                                    py::arg("time_limit") = limit_seconds(request.time_limit))
                        : callable_(request.url, body, type);
            const auto items = answer.cast<py::tuple>();
            if (items.size() != 3) {
                throw py::type_error("");
            }
            HttpResponse response;
            response.status = items[0].cast<int>();
            response.content_type = items[1].cast<std::string>();
            response.body = items[2].cast<std::string>();
            return response;
        } catch (py::error_already_set& error) {
            if (!error.matches(PyExc_Exception)) {
                // KeyboardInterrupt and its kind stop the query and reach the caller.
                failure_->kept = std::current_exception();
                call_.cancel();
                throw CatalogueCancelled();
            }
            const std::string said = py::str(error.value());
            if (error.matches(PyExc_TimeoutError)) {
                throw CatalogueTimeout("no answer from " + host_of(request.url) + " in time" +
                                       (said.empty() ? std::string() : " (" + said + ")"));
            }
            throw CatalogueError("cannot reach " + host_of(request.url) + ": " + said);
        } catch (const py::cast_error&) {
            throw CatalogueError("the transport must return (status, content_type, body), with "
                                 "body as bytes");
        } catch (const py::type_error&) {
            throw CatalogueError("the transport must return (status, content_type, body), with "
                                 "body as bytes");
        }
    }

    [[nodiscard]] bool fetches_files() const override { return parts_; }

    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
             const std::function<void(const TransferProgress&)>& received) override {
        if (!parts_) {
            return HttpTransport::get_part(request, cancel, received);
        }
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        HttpPartResponse response;
        {
            const py::gil_scoped_acquire gil;
            const std::uint64_t last =
                request.first + std::max<std::uint64_t>(request.length, 1) - 1;
            const py::tuple range = py::make_tuple(request.first, last);
            try {
                const py::object answer =
                    limits_ ? callable_(request.url, py::none(), py::none(),
                                        py::arg("byte_range") = range,
                                        py::arg("timeout") = limit_seconds(
                                            std::max(request.connect_limit, request.silence_limit)),
                                        py::arg("time_limit") = limit_seconds(request.time_limit))
                            : callable_(request.url, py::none(), py::none(),
                                        py::arg("byte_range") = range);
                const auto items = answer.cast<py::tuple>();
                if (items.size() != 3 && items.size() != 4) {
                    throw py::type_error("");
                }
                response.status = items[0].cast<int>();
                response.content_type = items[1].cast<std::string>();
                response.body = items[2].cast<std::string>();
                if (items.size() == 4 && !items[3].is_none()) {
                    response.file_size = items[3].cast<std::uint64_t>();
                }
            } catch (py::error_already_set& error) {
                if (!error.matches(PyExc_Exception)) {
                    failure_->kept = std::current_exception();
                    call_.cancel();
                    throw CatalogueCancelled();
                }
                const std::string said = py::str(error.value());
                if (error.matches(PyExc_TimeoutError)) {
                    throw CatalogueTimeout("no answer from " + host_of(request.url) + " in time" +
                                           (said.empty() ? std::string() : " (" + said + ")"));
                }
                throw CatalogueError("cannot reach " + host_of(request.url) + ": " + said);
            } catch (const py::cast_error&) {
                throw CatalogueError("the transport must return (status, content_type, body, "
                                     "file_size) for a part of a file, with body as bytes");
            } catch (const py::type_error&) {
                throw CatalogueError("the transport must return (status, content_type, body, "
                                     "file_size) for a part of a file, with body as bytes");
            }
        }
        if (received) {
            received({response.body.size(), response.body.size()});
        }
        return response;
    }

  private:
    py::object callable_;
    std::shared_ptr<PythonFailure> failure_;
    EngineCall& call_;
    /// Whether the callable takes the keyword arguments of the limits.
    bool limits_;
    /// Whether it fetches parts of files.
    bool parts_;
};

/// The query's control: the cancel flag of the engine call and the progress messages for a
/// Python callable (or none).
QueryControl query_control(const py::object& progress,
                           const std::shared_ptr<PythonFailure>& failure, EngineCall& call) {
    QueryControl control;
    control.cancel = call.cancel_flag();
    if (!progress.is_none()) {
        // Shared, so that copies of the function made without the GIL do not touch the
        // reference count of the Python object; the last copy goes with the GIL held.
        const auto callback = std::make_shared<py::object>(progress);
        control.progress = [callback, failure, &call](std::string_view message) {
            const py::gil_scoped_acquire gil;
            if (failure->kept) {
                return;
            }
            try {
                (*callback)(std::string(message));
            } catch (py::error_already_set&) {
                failure->kept = std::current_exception();
                call.cancel();
            }
        };
    }
    return control;
}

/// Runs work without the GIL; raises the kept exception of the transport or the callback in place
/// of what the engine threw for it.
template <typename Work> auto run_query(const std::shared_ptr<PythonFailure>& failure, Work work) {
    try {
        const py::gil_scoped_release release;
        return work();
    } catch (const CatalogueError&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
}

std::shared_ptr<HttpTransport> transport_argument(const py::object& transport,
                                                  const std::shared_ptr<PythonFailure>& failure,
                                                  EngineCall& call) {
    if (transport.is_none()) {
        return nullptr;
    }
    if (!PyCallable_Check(transport.ptr())) {
        throw py::type_error("transport must be None or a callable transport(url, body, "
                             "content_type) -> (status, content_type, body)");
    }
    return std::make_shared<PythonTransport>(transport, failure, call);
}

py::dict star_dict(const CatalogueStar& star) {
    py::dict result;
    const CatalogueSource& source = star.source;
    const auto value = [](float number) -> py::object {
        return std::isnan(number) ? py::object(py::none())
                                  : py::object(py::float_(static_cast<double>(number)));
    };
    result["source_id"] = source.source_id;
    result["ra"] = star.position.ra;
    result["dec"] = star.position.dec;
    result["ra_2016"] = source.position.ra;
    result["dec_2016"] = source.position.dec;
    result["parallax"] = value(source.parallax);
    result["pm_ra"] = value(source.pm_ra);
    result["pm_dec"] = value(source.pm_dec);
    result["g"] = value(source.g);
    result["bp"] = value(source.bp);
    result["rp"] = value(source.rp);
    result["has_spectrum"] = source.has_spectrum;
    result["distance"] = star.distance;
    if (star.spectrum) {
        py::array_t<float> flux(static_cast<py::ssize_t>(SampledSpectrum::samples));
        py::array_t<float> error(static_cast<py::ssize_t>(SampledSpectrum::samples));
        std::memcpy(flux.mutable_data(), star.spectrum->flux.data(),
                    sizeof(float) * SampledSpectrum::samples);
        std::memcpy(error.mutable_data(), star.spectrum->flux_error.data(),
                    sizeof(float) * SampledSpectrum::samples);
        result["flux"] = flux;
        result["flux_error"] = error;
    } else {
        result["flux"] = py::none();
        result["flux_error"] = py::none();
    }
    return result;
}

py::dict query(std::pair<double, double> centre, double radius, double limit, long long count,
               std::optional<double> epoch, bool spectra,
               std::optional<std::filesystem::path> local,
               std::optional<std::filesystem::path> cache, const py::object& transport,
               const py::object& progress) {
    if (count < 0) {
        throw py::value_error("count is the most stars to return, 0 for all");
    }
    ConeQuery cone;
    cone.centre = sky_argument(centre);
    cone.radius = radius;
    cone.magnitude_limit = limit;
    cone.max_sources = static_cast<std::size_t>(count);
    cone.epoch = epoch;
    cone.spectra = spectra;
    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings settings;
    settings.local_folder = local.value_or(std::filesystem::path());
    settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    settings.transport = transport_argument(transport, failure, call);
    const QueryControl control = query_control(progress, failure, call);
    const ConeResult result = run_query(failure, [&] {
        auto catalogue = open_star_catalogue(std::move(settings));
        return catalogue->query(cone, control);
    });
    py::list stars;
    for (const CatalogueStar& star : result.stars) {
        stars.append(star_dict(star));
    }
    py::dict answer;
    answer["stars"] = stars;
    answer["complete_through"] = result.complete_through;
    answer["local_tiles"] = result.local_tiles;
    answer["cached_tiles"] = result.cached_tiles;
    answer["fetched_tiles"] = result.fetched_tiles;
    answer["requests"] = result.requests;
    return answer;
}

py::dict build(const std::filesystem::path& folder, std::pair<double, double> centre, double radius,
               double limit, bool spectra, double spectra_limit,
               std::optional<std::filesystem::path> cache, const py::object& transport,
               const py::object& progress) {
    CatalogueBuildRequest request;
    request.centre = sky_argument(centre);
    request.radius = radius;
    request.magnitude_limit = limit;
    request.spectra = spectra;
    request.spectra_limit = spectra_limit;
    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    const std::shared_ptr<HttpTransport> sender = transport_argument(transport, failure, call);
    if (!sender) {
        throw py::type_error("build_local_catalogue needs a transport");
    }
    const QueryControl control = query_control(progress, failure, call);
    const std::filesystem::path cache_folder = cache.value_or(standard_catalogue_cache_folder());
    const CatalogueBuildReport report = run_query(failure, [&] {
        return build_local_catalogue(folder, request, *sender, cache_folder, control);
    });
    py::dict answer;
    answer["tiles"] = report.tiles;
    answer["fetched_tiles"] = report.fetched_tiles;
    answer["kept_tiles"] = report.kept_tiles;
    answer["copied_tiles"] = report.copied_tiles;
    answer["spectra"] = report.spectra;
    answer["requests"] = report.requests;
    answer["complete_through"] = report.complete_through;
    return answer;
}

CatalogueDownloadRequest download_request(bool whole_sky,
                                          std::optional<std::pair<double, double>> centre,
                                          double radius, double limit, bool spectra,
                                          double spectra_limit, long long most_spectra) {
    CatalogueDownloadRequest request;
    request.whole_sky = whole_sky;
    if (!whole_sky) {
        if (!centre) {
            throw py::value_error("a download is of the whole sky (whole_sky=True) or of a region "
                                  "(centre and radius)");
        }
        request.centre = sky_argument(*centre);
        request.radius = radius;
    }
    if (most_spectra < 0) {
        throw py::value_error("most_spectra is the most spectra to download, 0 or more");
    }
    request.magnitude_limit = limit;
    request.spectra = spectra;
    request.spectra_limit = spectra_limit;
    request.most_spectra = static_cast<std::size_t>(most_spectra);
    return request;
}

py::dict plan_download(const std::filesystem::path& folder, bool whole_sky,
                       std::optional<std::pair<double, double>> centre, double radius, double limit,
                       bool spectra, double spectra_limit, long long most_spectra,
                       std::optional<std::filesystem::path> cache) {
    const CatalogueDownloadRequest request =
        download_request(whole_sky, centre, radius, limit, spectra, spectra_limit, most_spectra);
    const CatalogueDownloadPlan plan = [&] {
        const py::gil_scoped_release release;
        return plan_catalogue_download(folder, request, cache.value_or(std::filesystem::path()));
    }();
    py::dict answer;
    answer["tiles"] = plan.tiles;
    answer["stored_tiles"] = plan.stored_tiles;
    answer["cached_tiles"] = plan.cached_tiles;
    answer["missing_tiles"] = plan.missing_tiles;
    answer["requests"] = plan.requests;
    answer["stars"] = plan.region_stars;
    answer["missing_stars"] = plan.missing_stars;
    answer["missing_bytes"] = plan.missing_bytes;
    answer["folder_bytes"] = plan.folder_bytes;
    answer["spectra"] = plan.spectra;
    answer["spectra_through"] = plan.spectra_through;
    answer["stored_spectra"] = plan.stored_spectra;
    answer["missing_spectra"] = plan.missing_spectra;
    answer["spectrum_requests"] = plan.spectrum_requests;
    answer["spectra_bytes"] = plan.spectra_bytes;
    answer["spectra_estimated"] = plan.spectra_estimated;
    answer["spectrum_files"] = plan.spectrum_files;
    answer["spectrum_file_bytes"] = plan.spectrum_file_bytes;
    answer["pause_seconds"] = plan.pause_seconds;
    return answer;
}

py::dict download(const std::filesystem::path& folder, bool whole_sky,
                  std::optional<std::pair<double, double>> centre, double radius, double limit,
                  bool spectra, double spectra_limit, long long most_spectra,
                  std::optional<std::filesystem::path> cache, const py::object& transport,
                  const py::object& progress, const py::object& wait) {
    const CatalogueDownloadRequest request =
        download_request(whole_sky, centre, radius, limit, spectra, spectra_limit, most_spectra);
    if (!wait.is_none() && !PyCallable_Check(wait.ptr())) {
        throw py::type_error("wait must be None or a callable wait(seconds)");
    }
    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    const std::shared_ptr<HttpTransport> sender = transport_argument(transport, failure, call);
    if (!sender) {
        throw py::type_error("download_catalogue needs a transport");
    }
    CatalogueDownloadControl control;
    static_cast<QueryControl&>(control) = query_control(progress, failure, call);
    if (!wait.is_none()) {
        // As the progress callback: shared, and called with the GIL; an exception cancels.
        const auto callback = std::make_shared<py::object>(wait);
        control.wait = [callback, failure, &call](std::chrono::milliseconds pause) {
            const py::gil_scoped_acquire gil;
            if (failure->kept) {
                return;
            }
            try {
                (*callback)(std::chrono::duration<double>(pause).count());
            } catch (py::error_already_set&) {
                failure->kept = std::current_exception();
                call.cancel();
            }
        };
    }
    CatalogueDownloadReport report;
    try {
        report = run_query(failure, [&] {
            return download_catalogue(folder, request, *sender,
                                      cache.value_or(std::filesystem::path()), control);
        });
    } catch (const CatalogueCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    py::dict answer;
    answer["tiles"] = report.tiles;
    answer["stored_tiles"] = report.stored_tiles;
    answer["copied_tiles"] = report.copied_tiles;
    answer["fetched_tiles"] = report.fetched_tiles;
    answer["spectra"] = report.spectra;
    answer["copied_spectra"] = report.copied_spectra;
    answer["requests"] = report.requests;
    answer["bytes"] = report.bytes;
    answer["service_errors"] = report.service_errors;
    answer["complete_through"] = report.complete_through;
    return answer;
}

py::dict coverage(const std::filesystem::path& folder) {
    const CatalogueCoverage coverage = [&] {
        const py::gil_scoped_release release;
        return describe_catalogue(folder);
    }();
    py::dict answer;
    answer["tiles"] = coverage.tiles;
    answer["area"] = coverage.area;
    answer["complete_through"] = coverage.faintest_common;
    answer["deepest"] = coverage.faintest;
    answer["stars"] = coverage.sources;
    answer["spectra"] = coverage.spectra;
    answer["bytes"] = coverage.bytes;
    answer["order"] = coverage.order;
    return answer;
}

// --- The plate solver --------------------------------------------------------------------------

PyObject* plate_solve_error_type = nullptr;

py::dict match_dict(const PlateMatch& match) {
    py::dict result;
    result["x"] = match.image_star.x;
    result["y"] = match.image_star.y;
    result["flux"] = match.image_star.flux;
    result["source_id"] = match.catalogue_star.source.source_id;
    result["ra"] = match.catalogue_star.position.ra;
    result["dec"] = match.catalogue_star.position.dec;
    const float g = match.catalogue_star.source.g;
    result["g"] =
        std::isnan(g) ? py::object(py::none()) : py::object(py::float_(static_cast<double>(g)));
    result["residual_pixels"] = match.residual_pixels;
    result["residual_arcsec"] = match.residual_arcsec;
    return result;
}

[[noreturn]] void raise_plate_solve_error(const PlateSolveResult& result) {
    const py::object error =
        py::reinterpret_borrow<py::object>(plate_solve_error_type)(result.message);
    error.attr("status") = std::string(plate_solve_status_identifier(result.status));
    PyErr_SetObject(plate_solve_error_type, error.ptr());
    throw py::error_already_set();
}

py::dict solve(const py::object& image, std::optional<std::pair<double, double>> centre,
               std::optional<double> scale, std::optional<double> focal_length,
               std::optional<double> pixel_size, double radius, int order,
               std::optional<double> timeout, std::optional<std::filesystem::path> local,
               std::optional<std::filesystem::path> cache, const py::object& transport,
               const py::object& progress, bool apply, long long threads,
               const std::string& blind) {
    static_cast<void>(image_argument(image, "solve"));
    const std::optional<BlindSolveMode> blind_mode = blind_solve_mode_from(blind);
    if (!blind_mode) {
        throw py::value_error("blind is \"when_needed\", \"always\" or \"off\"");
    }
    if (scale && (focal_length || pixel_size)) {
        throw py::value_error("give either scale or focal_length with pixel_size");
    }
    if (focal_length.has_value() != pixel_size.has_value()) {
        throw py::value_error("focal_length and pixel_size go together");
    }
    if (threads < 0) {
        throw py::value_error("threads is the most threads to use, 0 for one per processor core");
    }
    const auto positive = [](double value) { return std::isfinite(value) && value > 0.0; };
    if ((scale && !positive(*scale)) || (focal_length && !positive(*focal_length)) ||
        (pixel_size && !positive(*pixel_size))) {
        throw py::value_error("scale, focal_length and pixel_size take positive numbers");
    }
    if (timeout && !(std::isfinite(*timeout) && *timeout >= 0.0)) {
        throw py::value_error("timeout takes seconds, 0 or None for no limit");
    }
    Image copy = image_value(image);
    PlateSolveHint hint = hint_from_metadata(copy.metadata());
    // An image solved before is solved again around its solution.
    if (const auto earlier = read_world_coordinates(copy.metadata()).solution) {
        hint.centre = earlier->field_centre(copy.width(), copy.height());
        hint.pixel_scale = earlier->pixel_scale();
        hint.scale_factors.clear();
    }
    if (centre) {
        hint.centre = sky_argument(*centre);
    }
    if (scale) {
        hint.pixel_scale = *scale;
        hint.scale_factors.clear();
    } else if (focal_length) {
        hint.pixel_scale = pixel_scale_of(*focal_length, *pixel_size);
        hint.scale_factors.clear();
    }

    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings settings;
    settings.local_folder = local.value_or(std::filesystem::path());
    settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    settings.transport = transport_argument(transport, failure, call);
    const QueryControl control = query_control(progress, failure, call);
    PlateSolveLimits limits;
    limits.search_radius = radius;
    limits.time_budget = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(timeout.value_or(0.0)));
    limits.cancel = control.cancel;
    limits.progress = control.progress;
    limits.thread_limit = static_cast<unsigned>(std::min<long long>(threads, 4096));
    limits.blind = *blind_mode;
    PlateSolveOptions options;
    options.distortion_order = order;
    const PlateSolveResult result = run_query(failure, [&] {
        const auto catalogue = open_star_catalogue(std::move(settings));
        return solve_plate(copy, hint, *catalogue, limits, options);
    });
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    if (!result.solution) {
        raise_plate_solve_error(result);
    }
    const PlateSolution& solution = *result.solution;
    if (apply) {
        PyImage& py_image = image_argument(image, "solve");
        const ImageLock lock(py_image);
        apply_plate_solution(py_image.storage->metadata(), solution);
    }
    py::list matches;
    for (const PlateMatch& match : solution.matches) {
        matches.append(match_dict(match));
    }
    py::dict answer;
    answer["solution"] = solution.coordinates;
    answer["matches"] = matches;
    answer["rms_pixels"] = solution.rms_pixels;
    answer["rms_arcsec"] = solution.rms_arcsec;
    answer["catalogue_depth"] = solution.fit_stars.depth;
    answer["search_depth"] = solution.fit_stars.search_depth;
    answer["catalogue_source"] = plate_fit_source_text(solution.fit_stars);
    answer["order"] = solution.distortion_order;
    answer["pixel_scale"] = solution.pixel_scale;
    answer["rotation"] = solution.rotation;
    answer["mirrored"] = solution.mirrored;
    answer["centre"] = sky_tuple(solution.centre);
    answer["field_width"] = solution.field_width;
    answer["field_height"] = solution.field_height;
    answer["hint_offset"] = std::isfinite(solution.hint_offset)
                                ? py::object(py::float_(solution.hint_offset))
                                : py::object(py::none());
    answer["hint_scale_ratio"] = std::isfinite(solution.hint_scale_ratio)
                                     ? py::object(py::float_(solution.hint_scale_ratio))
                                     : py::object(py::none());
    answer["epoch"] = solution.epoch;
    answer["detected_stars"] = result.detected_stars;
    answer["fields_tried"] = result.fields_tried;
    answer["blind_solver"] =
        result.blind ? py::object(py::str(result.blind->solver)) : py::object(py::none());
    return answer;
}

// --- The spectrophotometric colour calibration -------------------------------------------------

py::dict colour_star_dict(const CatalogueColourCalibration& fit, std::size_t index) {
    const CalibrationStar& star = fit.stars[index];
    const SpectralColourReport& report = fit.report;
    py::dict result;
    result["source_id"] = star.source_id;
    result["g"] = star.g;
    result["x"] = star.position.x;
    result["y"] = star.position.y;
    result["bp_rp"] =
        std::isfinite(star.bp_rp) ? py::object(py::float_(star.bp_rp)) : py::object(py::none());
    // Where its expected colours come from.
    const ExpectedColour from =
        index < report.expected_from.size() ? report.expected_from[index] : ExpectedColour::none;
    result["expected_from"] =
        from == ExpectedColour::spectrum         ? py::object(py::str("spectrum"))
        : from == ExpectedColour::black_body     ? py::object(py::str("black_body"))
        : from == ExpectedColour::field_relation ? py::object(py::str("field_relation"))
                                                 : py::object(py::none());
    const std::string left_out = index < report.left_out.size() ? report.left_out[index] : "";
    result["left_out"] = left_out.empty() ? py::object(py::none()) : py::object(py::str(left_out));
    const std::size_t entry = index < report.fit_index.size() ? report.fit_index[index] : SIZE_MAX;
    py::object expected = py::none();
    py::object measured = py::none();
    bool used = false;
    if (entry < report.fit.stars.size()) {
        const ColourFitStarResult& colour = report.fit.stars[entry];
        expected = py::make_tuple(colour.expected[0], colour.expected[1]);
        measured = py::make_tuple(colour.measured[0], colour.measured[1]);
        used = colour.used[0] && colour.used[1];
    }
    result["expected_colour"] = expected;
    result["measured_colour"] = measured;
    result["used"] = used;
    return result;
}

py::dict calibrate_colour(const py::object& image, const py::dict& values,
                          std::optional<std::filesystem::path> local,
                          std::optional<std::filesystem::path> cache, const py::object& transport,
                          const py::object& progress, bool apply, long long threads,
                          bool duo_narrowband) {
    static_cast<void>(image_argument(image, "calibrate_colour"));
    if (threads < 0) {
        throw py::value_error("threads is the most threads to use, 0 for one per processor core");
    }
    const Process& process =
        *find_process(duo_narrowband ? duo_narrowband_identifier : colour_calibration_identifier);
    const ParameterSet settings = parameter_set(process, values);
    if (const auto problem = process.check(settings)) {
        throw ParameterError(*problem);
    }
    if (settings.choice("factors") != "fit") {
        throw ParameterError("factors",
                             "calibrate_colour fits the factors. Apply other values with "
                             "starbench." +
                                 process.declaration().identifier);
    }
    Image copy = image_value(image);

    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings catalogue_settings;
    catalogue_settings.local_folder = local.value_or(std::filesystem::path());
    catalogue_settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    catalogue_settings.transport = transport_argument(transport, failure, call);
    const QueryControl control = query_control(progress, failure, call);
    ExecutionContext context;
    context.cancel = control.cancel;
    context.messages = control.progress;
    context.thread_limit = static_cast<unsigned>(std::min<long long>(threads, 4096));
    std::optional<CatalogueColourCalibration> fit;
    const bool flux_calibrated = holds_flux_scale(copy.metadata());
    bool flux_scale_removed = false;
    try {
        run_query(failure, [&] {
            const auto catalogue = open_star_catalogue(std::move(catalogue_settings));
            fit = fit_colour_to_catalogue(copy, settings, *catalogue, context);
            if (apply && !fit->refusal) {
                // The given factors need no catalogue; the result is what the history of a
                // document would record.
                if (fit->solved) {
                    apply_plate_solution(copy.metadata(), *fit->solved);
                }
                ExecutionContext without = context;
                without.messages = {};
                process.apply(copy, *fit->parameters, without);
                flux_scale_removed = flux_calibrated && !holds_flux_scale(copy.metadata());
                remember_calibration_settings(copy.metadata(), settings);
            }
            return 0;
        });
    } catch (const ProcessCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    if (fit->refusal) {
        throw ProcessError(process.declaration().label + ": " + *fit->refusal);
    }
    if (apply) {
        PyImage& py_image = image_argument(image, "calibrate_colour");
        const ImageLock lock(py_image);
        Image& stored = *py_image.storage;
        if (stored.width() == copy.width() && stored.height() == copy.height() &&
            stored.channels() == copy.channels()) {
            std::copy(copy.samples().begin(), copy.samples().end(), stored.samples().begin());
            stored.metadata() = std::move(copy.metadata());
        } else {
            py_image.storage = std::make_shared<Image>(std::move(copy));
        }
    }
    // As a UserWarning once the image holds the result, as starbench.apply gives it.
    if (flux_scale_removed) {
        raise_warnings({flux_scale_removed_message(process.declaration().label)});
    }

    const ColourFitResult& result = fit->report.fit;
    py::dict answer;
    answer["factors"] = py::make_tuple(fit->factors[0], fit->factors[1], fit->factors[2]);
    answer["factor_errors"] =
        py::make_tuple(result.factor_errors[0], result.factor_errors[1], result.factor_errors[2]);
    py::dict parameters;
    const auto& declarations = process.declaration().parameters;
    for (const ParameterDeclaration& parameter : declarations) {
        parameters[py::str(parameter.identifier)] =
            parameter_value_object(fit->parameters->value(parameter.identifier));
    }
    answer["parameters"] = parameters;
    answer["stars_used"] = result.used;
    answer["stars_rejected"] = result.rejected;
    answer["spectrum_stars"] = fit->spectrum_stars;
    answer["colour_index_stars"] = fit->colour_index_stars;
    answer["spectrum_stars_used"] = fit->report.spectrum_used;
    answer["colour_index_stars_used"] = fit->report.colour_index_used;
    const ColourIndexReport& index = fit->report.colour_index;
    answer["colour_index_as"] = fit->colour_index_stars == 0 ? py::object(py::none())
                                : index.relation.fitted      ? py::object(py::str("field_relation"))
                                                             : py::object(py::str("black_body"));
    answer["colour_index_uncertainty"] = py::make_tuple(index.uncertainty[0], index.uncertainty[1]);
    answer["unreliable_colour_index"] = index.unreliable;
    answer["field_stars"] = fit->field_stars;
    answer["catalogue_stars"] = fit->catalogue_stars;
    answer["magnitude_limit"] = fit->magnitude_limit;
    answer["scatter"] = py::make_tuple(result.lines[0].scatter, result.lines[1].scatter);
    answer["slopes"] = py::make_tuple(result.lines[0].slope, result.lines[1].slope);
    answer["white_colour"] =
        py::make_tuple(result.lines[0].white_expected, result.lines[1].white_expected);
    py::list warnings;
    for (const std::string& warning : fit->warnings) {
        warnings.append(warning);
    }
    answer["warnings"] = warnings;
    answer["summary"] = colour_calibration_summary(*fit);
    answer["solved"] = fit->solved.has_value();
    py::list stars;
    for (std::size_t i = 0; i < fit->stars.size(); ++i) {
        stars.append(colour_star_dict(*fit, i));
    }
    answer["stars"] = stars;
    return answer;
}

// --- Flux calibration -----------------------------------------------------------------------

/// A tuple of one value per channel of a flux calibration's report.
template <typename Value> py::tuple per_channel(const FluxScaleReport& report, Value value) {
    py::tuple values(report.channels.size());
    for (std::size_t c = 0; c < report.channels.size(); ++c) {
        values[c] = value(report.channels[c]);
    }
    return values;
}

/// A number, or None where it is not a number.
py::object number_or_none(double value) {
    return std::isfinite(value) ? py::object(py::float_(value)) : py::object(py::none());
}

py::dict flux_star_dict(const FluxCalibration& found, std::size_t index) {
    const CalibrationStar& star = found.stars[index];
    py::dict result;
    result["source_id"] = star.source_id;
    result["g"] = star.g;
    result["x"] = star.position.x;
    result["y"] = star.position.y;
    result["bp_rp"] = number_or_none(star.bp_rp);
    py::object expected = py::none();
    py::object measured = py::none();
    py::object from = py::none();
    py::object left_out = py::none();
    bool used = false;
    if (index < found.report.stars.size()) {
        const FluxStar& flux = found.report.stars[index];
        py::tuple expected_values(flux.expected.size());
        py::tuple measured_values(flux.measured.size());
        for (std::size_t c = 0; c < flux.expected.size(); ++c) {
            expected_values[c] = number_or_none(flux.expected[c]);
            measured_values[c] = number_or_none(flux.measured[c]);
        }
        expected = expected_values;
        measured = measured_values;
        from = flux.from == ExpectedColour::spectrum         ? py::object(py::str("spectrum"))
               : flux.from == ExpectedColour::field_relation ? py::object(py::str("field_relation"))
                                                             : py::object(py::none());
        if (!flux.left_out.empty()) {
            left_out = py::str(flux.left_out);
        }
        used = !flux.used.empty() &&
               std::all_of(flux.used.begin(), flux.used.end(), [](bool one) { return one; });
    }
    result["expected_from"] = from;
    result["expected"] = expected;
    result["measured"] = measured;
    result["left_out"] = left_out;
    result["used"] = used;
    return result;
}

py::dict calibrate_flux(const py::object& image, const py::dict& values,
                        std::optional<std::filesystem::path> local,
                        std::optional<std::filesystem::path> cache, const py::object& transport,
                        const py::object& progress, bool apply, long long threads) {
    static_cast<void>(image_argument(image, "calibrate_flux"));
    if (threads < 0) {
        throw py::value_error("threads is the most threads to use, 0 for one per processor core");
    }
    const Process& process = *find_process(flux_calibration_identifier);
    const ParameterSet settings = parameter_set(process, values);
    if (settings.choice("measurement") != "fit") {
        throw ParameterError("measurement", "calibrate_flux measures the scale; record a given "
                                            "one with starbench.flux_calibration");
    }
    if (const auto problem = process.check(settings)) {
        throw ParameterError(*problem);
    }
    Image copy = image_value(image);

    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings catalogue_settings;
    catalogue_settings.local_folder = local.value_or(std::filesystem::path());
    catalogue_settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    catalogue_settings.transport = transport_argument(transport, failure, call);
    const QueryControl control = query_control(progress, failure, call);
    ExecutionContext context;
    context.cancel = control.cancel;
    context.messages = control.progress;
    context.thread_limit = static_cast<unsigned>(std::min<long long>(threads, 4096));
    std::optional<FluxCalibration> found;
    try {
        run_query(failure, [&] {
            const auto catalogue = open_star_catalogue(std::move(catalogue_settings));
            found = fit_flux_to_catalogue(copy, settings, *catalogue, context);
            if (apply && !found->refusal) {
                // The given scale needs no catalogue; the result is what the history of a
                // document would record.
                if (found->solved) {
                    apply_plate_solution(copy.metadata(), *found->solved);
                }
                ExecutionContext without = context;
                without.messages = {};
                process.apply(copy, *found->parameters, without);
            }
            return 0;
        });
    } catch (const ProcessCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    if (found->refusal) {
        throw ProcessError(process.declaration().label + ": " + *found->refusal);
    }
    if (apply) {
        PyImage& py_image = image_argument(image, "calibrate_flux");
        const ImageLock lock(py_image);
        Image& stored = *py_image.storage;
        if (stored.width() == copy.width() && stored.height() == copy.height() &&
            stored.channels() == copy.channels()) {
            std::copy(copy.samples().begin(), copy.samples().end(), stored.samples().begin());
            stored.metadata() = std::move(copy.metadata());
        } else {
            py_image.storage = std::make_shared<Image>(std::move(copy));
        }
    }

    const FluxScaleReport& report = found->report;
    py::dict answer;
    answer["zero_points"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.zero_point; });
    answer["zero_point_errors"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.zero_point_error; });
    answer["factors"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.factor; });
    answer["factor_errors"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.factor_error; });
    answer["pivot_wavelengths"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.pivot_wavelength; });
    py::tuple passbands(found->scale.channels.size());
    for (std::size_t c = 0; c < found->scale.channels.size(); ++c) {
        passbands[c] = found->scale.channels[c].passband;
    }
    answer["passbands"] = passbands;
    answer["pixel_scale"] = found->scale.pixel_scale;
    answer["slopes"] = per_channel(
        report, [](const FluxChannel& channel) { return number_or_none(channel.slope); });
    answer["scatter"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.scatter; });
    answer["aperture_corrections"] =
        per_channel(report, [](const FluxChannel& channel) { return channel.aperture_correction; });
    answer["sky_brightness"] = per_channel(
        report, [](const FluxChannel& channel) { return number_or_none(channel.sky_brightness); });
    py::dict parameters;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        parameters[py::str(parameter.identifier)] =
            parameter_value_object(found->parameters->value(parameter.identifier));
    }
    answer["parameters"] = parameters;
    answer["stars_used"] = report.used;
    answer["stars_rejected"] = report.rejected;
    answer["spectrum_stars"] = found->spectrum_stars;
    answer["colour_index_stars"] = found->colour_index_stars;
    answer["spectrum_stars_used"] = report.spectrum_used;
    answer["colour_index_stars_used"] = report.colour_index_used;
    answer["field_stars"] = found->field_stars;
    answer["catalogue_stars"] = found->catalogue_stars;
    answer["magnitude_limit"] = found->magnitude_limit;
    py::list warnings;
    for (const std::string& warning : found->warnings) {
        warnings.append(warning);
    }
    answer["warnings"] = warnings;
    answer["summary"] = flux_calibration_summary(*found);
    answer["solved"] = found->solved.has_value();
    py::list stars;
    for (std::size_t i = 0; i < found->stars.size(); ++i) {
        stars.append(flux_star_dict(*found, i));
    }
    answer["stars"] = stars;
    return answer;
}

/// The process reference_gradient_removal against a survey, its cutout from the cache or
/// online; see remove_gradient_by_reference in _catalogue.py.
py::dict remove_gradient_by_survey(const py::object& image, const std::string& survey,
                                   const py::dict& values,
                                   std::optional<std::filesystem::path> cache,
                                   const py::object& transport, const py::object& progress,
                                   bool apply, long long threads) {
    static_cast<void>(image_argument(image, "remove_gradient_by_reference"));
    if (find_sky_survey(survey) == nullptr) {
        std::string names;
        for (const SkySurvey& each : sky_surveys()) {
            names += (names.empty() ? "\"" : ", \"") + std::string(each.identifier) + "\"";
        }
        throw py::value_error("the reference is an image or the name of a survey (" + names +
                              "), and there is no survey \"" + survey + "\"");
    }
    const Process& process = *find_process(reference_gradient_identifier);
    py::dict given;
    for (const auto& [key, value] : values) {
        given[key] = value;
    }
    if (given.contains("reference") || given.contains("model") ||
        given.contains("reference_source")) {
        throw ParameterError("the reference is the second argument (an image, or the name of a "
                             "survey such as \"halpha_survey\"), and the model is fitted against "
                             "it; apply a given model with starbench.reference_gradient_removal "
                             "instead");
    }
    given["reference_source"] = survey;
    const ParameterSet set = parameter_set(process, given);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    Image copy = image_value(image);
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings settings;
    settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    settings.transport = transport_argument(transport, failure, call);
    ExecutionContext context = execution_context(options, call, bridge);
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    context.cautions = [&cautions](std::string_view caution) { cautions.emplace_back(caution); };
    std::optional<ParameterSet> settled;
    try {
        run_query(failure, [&] {
            const auto catalogue = open_star_catalogue(std::move(settings));
            context.catalogue = catalogue.get();
            // Settled as a document's history records it, and applied without the survey.
            settled = process.settle(copy, set, context).parameters;
            if (apply) {
                ExecutionContext quiet = context;
                quiet.catalogue = nullptr;
                quiet.messages = {};
                quiet.cautions = {};
                process.apply(copy, *settled, quiet);
            }
            return 0;
        });
    } catch (const ProcessCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        bridge.rethrow_kept_exception();
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    bridge.rethrow_kept_exception();
    if (apply) {
        PyImage& py_image = image_argument(image, "remove_gradient_by_reference");
        const ImageLock lock(py_image);
        Image& stored = *py_image.storage;
        if (stored.width() == copy.width() && stored.height() == copy.height() &&
            stored.channels() == copy.channels()) {
            std::copy(copy.samples().begin(), copy.samples().end(), stored.samples().begin());
        } else {
            py_image.storage = std::make_shared<Image>(std::move(copy));
        }
    }
    py::dict answer;
    py::dict parameters;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        parameters[py::str(parameter.identifier)] =
            parameter_value_object(settled->value(parameter.identifier));
    }
    answer["parameters"] = parameters;
    answer["messages"] = messages;
    answer["cautions"] = cautions;
    return answer;
}

/// The flux scale an image's header holds, or None.
py::object read_flux_scale_call(const py::object& image) {
    PyImage& py_image = image_argument(image, "read_flux_scale");
    const ImageLock lock(py_image);
    const Image& stored = *py_image.storage;
    const std::optional<FluxScale> scale = read_flux_scale(stored.metadata(), stored.channels());
    if (!scale) {
        return py::none();
    }
    py::dict answer;
    py::tuple zero_points(scale->channels.size());
    py::tuple errors(scale->channels.size());
    py::tuple factors(scale->channels.size());
    py::tuple pivots(scale->channels.size());
    py::tuple passbands(scale->channels.size());
    for (std::size_t c = 0; c < scale->channels.size(); ++c) {
        const FluxChannelScale& channel = scale->channels[c];
        zero_points[c] = channel.zero_point;
        errors[c] = number_or_none(channel.zero_point_error);
        factors[c] = channel.factor();
        pivots[c] = number_or_none(channel.pivot_wavelength);
        passbands[c] = channel.passband;
    }
    answer["zero_points"] = zero_points;
    answer["zero_point_errors"] = errors;
    answer["factors"] = factors;
    answer["pivot_wavelengths"] = pivots;
    answer["passbands"] = passbands;
    answer["pixel_scale"] = number_or_none(scale->pixel_scale);
    answer["catalogue"] = scale->catalogue;
    answer["samples_scaled"] = scale->samples_scaled;
    return answer;
}

// --- The anchors of Match Fields ------------------------------------------------------------

py::list catalogue_anchors_call(const py::object& fields_object,
                                std::optional<std::filesystem::path> local,
                                std::optional<std::filesystem::path> cache,
                                const py::object& transport, long long threads) {
    if (threads < 0) {
        throw py::value_error("threads is the most threads to use, 0 for one per processor core");
    }
    std::vector<FieldImage> fields;
    if (py::isinstance<py::dict>(fields_object)) {
        for (const auto& [key, value] : fields_object.cast<py::dict>()) {
            fields.push_back(FieldImage{key.cast<std::string>(),
                                        std::make_shared<const Image>(image_value(value)),
                                        nullptr});
        }
    } else {
        for (const py::handle& value : fields_object.cast<py::sequence>()) {
            fields.push_back(FieldImage{"Field " + std::to_string(fields.size() + 1),
                                        std::make_shared<const Image>(image_value(value)),
                                        nullptr});
        }
    }
    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    CatalogueSettings catalogue_settings;
    catalogue_settings.local_folder = local.value_or(std::filesystem::path());
    catalogue_settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    catalogue_settings.transport = transport_argument(transport, failure, call);
    ExecutionContext context;
    context.cancel = call.cancel_flag();
    context.thread_limit = static_cast<unsigned>(std::min<long long>(threads, 4096));
    CatalogueAnchors anchors;
    try {
        run_query(failure, [&] {
            const auto catalogue = open_star_catalogue(std::move(catalogue_settings));
            anchors = catalogue_anchors(fields, *catalogue, context);
            return 0;
        });
    } catch (const ProcessCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    if (anchors.refusal) {
        throw ProcessError(std::string(match_fields_label) + ": " + *anchors.refusal);
    }
    py::list result;
    for (const FieldAnchor& anchor : anchors.fields) {
        py::dict entry;
        entry["name"] = anchor.name;
        entry["log_ratio"] = anchor.log_ratio;
        entry["error"] = anchor.error;
        entry["stars"] = anchor.stars;
        entry["catalogue_stars"] = anchor.catalogue_stars;
        result.append(entry);
    }
    return result;
}

// --- The object catalogue of Annotation ------------------------------------------------------

py::list file_list(const std::filesystem::path& folder, std::span<const ObjectCatalogueFile> list) {
    const ObjectCatalogueState state = object_catalogue_state(folder, list);
    py::list files;
    for (std::size_t i = 0; i < list.size(); ++i) {
        py::dict file;
        file["name"] = list[i].name;
        file["title"] = list[i].title;
        file["url"] = list[i].url;
        file["bytes"] = list[i].bytes;
        file["sha256"] = list[i].sha256;
        file["licence"] = list[i].licence;
        file["credit"] = list[i].credit;
        file["present"] = static_cast<bool>(state.present[i]);
        files.append(file);
    }
    return files;
}

py::list object_catalogue_file_list(const std::filesystem::path& folder) {
    return file_list(folder, object_catalogue_files());
}

py::list object_catalogue_set_entries(const std::filesystem::path& folder) {
    py::list sets;
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        py::dict entry;
        entry["identifier"] = set.identifier;
        entry["title"] = set.title;
        entry["source"] = set.source;
        entry["credit"] = set.credit;
        entry["objects"] = set.objects;
        entry["files"] = file_list(folder, set.files);
        entry["present"] = object_catalogue_state(folder, set.files).complete();
        sets.append(entry);
    }
    return sets;
}

/// The files of the sets named; those of the object catalogue for none.
std::vector<ObjectCatalogueFile> files_of_sets(const std::vector<std::string>& sets) {
    if (sets.empty()) {
        const auto base = object_catalogue_files();
        return {base.begin(), base.end()};
    }
    std::vector<ObjectCatalogueFile> files;
    for (const std::string& identifier : sets) {
        const ObjectCatalogueSet* set = find_object_catalogue_set(identifier);
        if (set == nullptr) {
            throw py::value_error("there is no catalogue set \"" + identifier +
                                  "\"; object_catalogue_sets() lists them");
        }
        files.insert(files.end(), set->files.begin(), set->files.end());
    }
    return files;
}

void download_objects(const std::filesystem::path& folder, const py::object& transport,
                      const py::object& progress, const std::vector<std::string>& sets) {
    const std::vector<ObjectCatalogueFile> files = files_of_sets(sets);
    EngineCall call;
    const auto failure = std::make_shared<PythonFailure>();
    const std::shared_ptr<HttpTransport> sender = transport_argument(transport, failure, call);
    if (!sender) {
        throw py::type_error("download_object_catalogue needs a transport");
    }
    const QueryControl query = query_control(progress, failure, call);
    ObjectCatalogueControl control;
    control.cancel = query.cancel;
    control.messages = query.progress;
    try {
        run_query(failure, [&] {
            download_object_catalogue(folder, *sender, control, files);
            return 0;
        });
    } catch (const CatalogueCancelled&) {
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
}

/// The solution of an image, or ValueError.
WorldCoordinates solution_of(const Image& stored) {
    const WorldCoordinatesReading reading = read_world_coordinates(stored.metadata());
    if (!reading.solution) {
        throw py::value_error("the image has no astrometric solution" +
                              (reading.problem.empty()
                                   ? std::string()
                                   : " that can be used (" + reading.problem + ")") +
                              "; solve it first");
    }
    return *reading.solution;
}

std::string field_constellations(const py::object& image, const std::filesystem::path& folder) {
    PyImage& py_image = image_argument(image, "field_constellations");
    const ImageLock lock(py_image);
    const Image& stored = *py_image.storage;
    return field_constellation_list(folder, solution_of(stored), stored.width(), stored.height());
}

std::string field_constellation_lines(const py::object& image,
                                      const std::filesystem::path& folder) {
    PyImage& py_image = image_argument(image, "field_constellation_lines");
    const ImageLock lock(py_image);
    const Image& stored = *py_image.storage;
    return field_figure_list(folder, solution_of(stored), stored.width(), stored.height());
}

std::string field_objects(const py::object& image, const std::filesystem::path& folder,
                          const std::string& catalogues) {
    const std::vector<std::string> sets = object_catalogue_set_list(catalogues);
    PyImage& py_image = image_argument(image, "field_objects");
    const ImageLock lock(py_image);
    const Image& stored = *py_image.storage;
    const WorldCoordinatesReading reading = read_world_coordinates(stored.metadata());
    if (!reading.solution) {
        throw py::value_error("the image has no astrometric solution" +
                              (reading.problem.empty()
                                   ? std::string()
                                   : " that can be used (" + reading.problem + ")") +
                              "; solve it first");
    }
    const auto catalogue = open_object_catalogue(folder, sets);
    return field_object_list(*catalogue, *reading.solution, stored.width(), stored.height());
}

void translate_catalogue_error(std::exception_ptr exception) {
    try {
        if (exception) {
            std::rethrow_exception(exception);
        }
    } catch (const CatalogueError& error) {
        PyErr_SetString(catalogue_error_type, error.what());
    }
}

} // namespace

std::unique_ptr<StarCatalogue> call_catalogue(const std::optional<std::filesystem::path>& local,
                                              const std::optional<std::filesystem::path>& cache,
                                              const py::object& transport,
                                              const std::shared_ptr<TransportFailure>& failure,
                                              EngineCall& call) {
    CatalogueSettings settings;
    settings.local_folder = local.value_or(std::filesystem::path());
    settings.cache_folder = cache ? *cache : standard_catalogue_cache_folder();
    settings.transport = transport_argument(transport, failure, call);
    return open_star_catalogue(std::move(settings));
}

void register_catalogue(py::module_& m) {
    catalogue_error_type = PyErr_NewExceptionWithDoc(
        "starbench.CatalogueError",
        "The star catalogue could not answer: the stars are neither in the local catalogue nor "
        "in the cache and the archive cannot be asked, or the archive failed or refused; the "
        "message says what to do.",
        PyExc_RuntimeError, nullptr);
    if (catalogue_error_type == nullptr) {
        throw py::error_already_set();
    }
    m.add_object("CatalogueError", py::handle(catalogue_error_type));
    py::register_exception_translator(&translate_catalogue_error);

    py::class_<WorldCoordinates>(
        m, "WorldCoordinates",
        "An astrometric solution: the gnomonic (TAN) projection of FITS world coordinates "
        "(Calabretta & Greisen 2002) with a reference point on the sky, a reference pixel, the "
        "2 x 2 matrix CD in degrees per pixel and optionally SIP distortion polynomials (Shupe et "
        "al. 2005) as dicts {(p, q): coefficient}. Pixel coordinates are the engine's: the "
        "centre of the top-left pixel is (0.5, 0.5); FITS CRPIX is 0.5 more.")
        .def(py::init([](std::pair<double, double> reference, std::pair<double, double> pixel,
                         std::array<double, 4> matrix, std::optional<py::dict> a,
                         std::optional<py::dict> b, std::optional<py::dict> ap,
                         std::optional<py::dict> bp) {
                 WorldCoordinates wcs;
                 wcs.reference = sky_argument(reference);
                 wcs.reference_pixel = {pixel.first, pixel.second};
                 wcs.matrix = matrix;
                 wcs.distortion.a = polynomial_argument(a, "a");
                 wcs.distortion.b = polynomial_argument(b, "b");
                 wcs.distortion.ap = polynomial_argument(ap, "ap");
                 wcs.distortion.bp = polynomial_argument(bp, "bp");
                 if (!wcs.valid()) {
                     throw py::value_error("the matrix must be finite and not singular");
                 }
                 return wcs;
             }),
             py::arg("reference"), py::arg("reference_pixel"), py::arg("matrix"), py::kw_only(),
             py::arg("a") = py::none(), py::arg("b") = py::none(), py::arg("ap") = py::none(),
             py::arg("bp") = py::none())
        .def_static(
            "from_pointing",
            [](std::pair<double, double> centre, std::size_t width, std::size_t height,
               double scale, double rotation, bool mirrored) {
                return WorldCoordinates::from_pointing(sky_argument(centre), width, height, scale,
                                                       rotation, mirrored);
            },
            py::arg("centre"), py::arg("width"), py::arg("height"), py::arg("pixel_scale"),
            py::arg("rotation") = 0.0, py::arg("mirrored") = false,
            "A solution without distortion for an image of width x height pixels centred on "
            "centre, with pixel_scale in arcseconds per pixel and rotation in degrees (the "
            "position angle of the image's up direction, east of north).")
        .def_property_readonly(
            "reference", [](const WorldCoordinates& w) { return sky_tuple(w.reference); },
            "The reference point (CRVAL), (ra, dec) in degrees.")
        .def_property_readonly(
            "reference_pixel",
            [](const WorldCoordinates& w) {
                return py::make_tuple(w.reference_pixel.x, w.reference_pixel.y);
            },
            "The reference pixel in engine coordinates.")
        .def_property_readonly(
            "matrix", [](const WorldCoordinates& w) { return w.matrix; },
            "CD1_1, CD1_2, CD2_1, CD2_2 in degrees per pixel.")
        .def_property_readonly(
            "a", [](const WorldCoordinates& w) { return polynomial_dict(w.distortion.a); },
            "The SIP polynomial A as {(p, q): coefficient}; empty without distortion.")
        .def_property_readonly(
            "b", [](const WorldCoordinates& w) { return polynomial_dict(w.distortion.b); },
            "The SIP polynomial B.")
        .def_property_readonly(
            "ap", [](const WorldCoordinates& w) { return polynomial_dict(w.distortion.ap); },
            "The SIP polynomial AP of the inverse, a starting point only.")
        .def_property_readonly(
            "bp", [](const WorldCoordinates& w) { return polynomial_dict(w.distortion.bp); },
            "The SIP polynomial BP of the inverse.")
        .def(
            "pixel_to_sky",
            [](const WorldCoordinates& w, double x, double y) {
                return sky_tuple(w.pixel_to_sky({x, y}));
            },
            py::arg("x"), py::arg("y"), "The sky position (ra, dec) of a pixel position.")
        .def(
            "sky_to_pixel",
            [](const WorldCoordinates& w, double ra, double dec) -> py::object {
                const auto pixel = w.sky_to_pixel(sky_argument({ra, dec}));
                if (!pixel) {
                    return py::none();
                }
                return py::make_tuple(pixel->x, pixel->y);
            },
            py::arg("ra"), py::arg("dec"),
            "The pixel position (x, y) of a sky position; None for one 90 degrees or more from "
            "the reference.")
        .def_property_readonly("pixel_scale", &WorldCoordinates::pixel_scale,
                               "Arcseconds per pixel at the reference pixel.")
        .def_property_readonly(
            "rotation", &WorldCoordinates::rotation,
            "The position angle of the image's up direction, degrees east of north, 0 to 360.")
        .def_property_readonly("mirrored", &WorldCoordinates::mirrored,
                               "Whether the image shows the sky mirrored (east clockwise from "
                               "north as displayed).")
        .def(
            "field_centre",
            [](const WorldCoordinates& w, std::size_t width, std::size_t height) {
                return sky_tuple(w.field_centre(width, height));
            },
            py::arg("width"), py::arg("height"), "The sky position of the image's centre.")
        .def("field_radius", &WorldCoordinates::field_radius, py::arg("width"), py::arg("height"),
             "The largest distance in degrees from the centre to a corner of the image.")
        .def("__eq__", [](const WorldCoordinates& a, const WorldCoordinates& b) { return a == b; })
        .def("__repr__", [](const WorldCoordinates& w) {
            return "<starbench.WorldCoordinates ra=" + std::to_string(w.reference.ra) +
                   " dec=" + std::to_string(w.reference.dec) +
                   " scale=" + std::to_string(w.pixel_scale()) + ">";
        });

    m.def(
        "read_world_coordinates",
        [](const py::object& image) -> std::optional<WorldCoordinates> {
            const WorldCoordinatesReading reading =
                read_world_coordinates(metadata_of(image, "read_world_coordinates"));
            if (!reading.problem.empty()) {
                throw py::value_error(reading.problem);
            }
            return reading.solution;
        },
        py::arg("image"),
        "The astrometric solution in the header keywords of an image (CTYPE RA---TAN, CRVAL, "
        "CRPIX, CD or PC and CDELT, SIP); None if it has none. ValueError, with the reason, for "
        "keywords that describe a solution this cannot use.");
    m.def(
        "write_world_coordinates",
        [](const py::object& image, const WorldCoordinates& solution) {
            PyImage& py_image = image_argument(image, "write_world_coordinates");
            const ImageLock lock(py_image);
            write_world_coordinates(py_image.storage->metadata(), solution);
        },
        py::arg("image"), py::arg("solution"),
        "Puts a solution into the header keywords of an image, replacing every world coordinate "
        "keyword it had. Saving as FITS or XISF keeps them.");
    m.def(
        "remove_world_coordinates",
        [](const py::object& image) {
            PyImage& py_image = image_argument(image, "remove_world_coordinates");
            const ImageLock lock(py_image);
            remove_world_coordinates(py_image.storage->metadata());
        },
        py::arg("image"), "Removes the world coordinate keywords of an image.");
    m.def(
        "approximate_pointing",
        [](const py::object& image) {
            return pointing_dict(approximate_pointing(metadata_of(image, "approximate_pointing")));
        },
        py::arg("image"),
        "What acquisition keywords say about where an image points, as a dict: centre (ra, dec) "
        "or None (from RA/DEC, OBJCTRA/OBJCTDEC or CRVAL1/CRVAL2), centre_keywords, "
        "focal_length (mm), pixel_size (micrometres, after binning), binning, pixel_scale "
        "(arcseconds per pixel, from FOCALLEN and the pixel size, PIXSCALE or SCALE), "
        "scale_keywords and epoch (Julian year of DATE-OBS or MJD-OBS); None where a keyword is "
        "missing.");
    m.def("parse_sexagesimal", &parse_sexagesimal, py::arg("text"),
          "A sexagesimal value such as '05 35 17.3' or '-05:23:28' as a number of the first "
          "field's unit; None if the text is not one.");

    m.def("_query_catalogue", &query, py::arg("centre"), py::arg("radius"), py::arg("limit"),
          py::arg("count"), py::arg("epoch"), py::arg("spectra"), py::arg("local"),
          py::arg("cache"), py::arg("transport"), py::arg("progress"));
    m.def("_build_local_catalogue", &build, py::arg("folder"), py::arg("centre"), py::arg("radius"),
          py::arg("limit"), py::arg("spectra"), py::arg("spectra_limit"), py::arg("cache"),
          py::arg("transport"), py::arg("progress"));
    m.def("_plan_catalogue_download", &plan_download, py::arg("folder"), py::arg("whole_sky"),
          py::arg("centre"), py::arg("radius"), py::arg("limit"), py::arg("spectra"),
          py::arg("spectra_limit"), py::arg("most_spectra"), py::arg("cache"));
    m.def("_download_catalogue", &download, py::arg("folder"), py::arg("whole_sky"),
          py::arg("centre"), py::arg("radius"), py::arg("limit"), py::arg("spectra"),
          py::arg("spectra_limit"), py::arg("most_spectra"), py::arg("cache"), py::arg("transport"),
          py::arg("progress"), py::arg("wait"));
    m.def("_local_catalogue_folder", [] { return path_text(standard_local_catalogue_folder()); });
    m.def("_catalogue_coverage", &coverage, py::arg("folder"));
    m.def(
        "_clear_catalogue",
        [](const std::filesystem::path& folder) {
            const py::gil_scoped_release release;
            clear_catalogue(folder);
        },
        py::arg("folder"));
    m.def(
        "_catalogue_size",
        [](const std::filesystem::path& folder) {
            const py::gil_scoped_release release;
            return catalogue_size(folder);
        },
        py::arg("folder"));
    plate_solve_error_type = PyErr_NewExceptionWithDoc(
        "starbench.PlateSolveError",
        "The plate solver found no solution. The message says why; the attribute status is "
        "one of no_hint, too_few_stars, no_catalogue, no_match, cancelled and out_of_time.",
        PyExc_RuntimeError, nullptr);
    if (plate_solve_error_type == nullptr) {
        throw py::error_already_set();
    }
    m.add_object("PlateSolveError", py::handle(plate_solve_error_type));
    m.def("_solve", &solve, py::arg("image"), py::arg("centre"), py::arg("scale"),
          py::arg("focal_length"), py::arg("pixel_size"), py::arg("radius"), py::arg("order"),
          py::arg("timeout"), py::arg("local"), py::arg("cache"), py::arg("transport"),
          py::arg("progress"), py::arg("apply"), py::arg("threads"), py::arg("blind"));
    m.def("_calibrate_colour", &calibrate_colour, py::arg("image"), py::arg("parameters"),
          py::arg("local"), py::arg("cache"), py::arg("transport"), py::arg("progress"),
          py::arg("apply"), py::arg("threads"), py::arg("duo_narrowband") = false);
    m.def("_calibrate_flux", &calibrate_flux, py::arg("image"), py::arg("parameters"),
          py::arg("local"), py::arg("cache"), py::arg("transport"), py::arg("progress"),
          py::arg("apply"), py::arg("threads"));
    m.def("_remove_gradient_by_survey", &remove_gradient_by_survey, py::arg("image"),
          py::arg("survey"), py::arg("parameters"), py::arg("cache"), py::arg("transport"),
          py::arg("progress"), py::arg("apply"), py::arg("threads"));
    m.def("_read_flux_scale", &read_flux_scale_call, py::arg("image"));
    m.def("_catalogue_anchors", &catalogue_anchors_call, py::arg("fields"), py::arg("local"),
          py::arg("cache"), py::arg("transport"), py::arg("threads"));
    m.def("_catalogue_cache_folder", [] { return path_text(standard_catalogue_cache_folder()); });
    m.def("_catalogue_user_agent", &catalogue_user_agent);
    m.def("_object_catalogue_folder", [] { return path_text(standard_object_catalogue_folder()); });
    m.def("_object_catalogue_files", &object_catalogue_file_list, py::arg("folder"));
    m.def("_object_catalogue_sets", &object_catalogue_set_entries, py::arg("folder"));
    m.def("_download_object_catalogue", &download_objects, py::arg("folder"), py::arg("transport"),
          py::arg("progress"), py::arg("sets"));
    m.def(
        "_install_object_catalogue_files",
        [](const std::filesystem::path& folder, const std::vector<std::filesystem::path>& files) {
            return install_object_catalogue_files(folder, files);
        },
        py::arg("folder"), py::arg("files"));
    m.def("_field_objects", &field_objects, py::arg("image"), py::arg("folder"),
          py::arg("catalogues"));
    m.def("_field_constellations", &field_constellations, py::arg("image"), py::arg("folder"));
    m.def("_field_constellation_lines", &field_constellation_lines, py::arg("image"),
          py::arg("folder"));
    m.def(
        "_object_catalogue_credit",
        [](const std::string& catalogues) {
            return object_catalogue_credit(object_catalogue_set_list(catalogues));
        },
        py::arg("catalogues"));
}

} // namespace starbench::python
