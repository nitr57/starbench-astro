// SPDX-License-Identifier: GPL-3.0-or-later

// Line and cross profiles as columns of numpy arrays. See module.cpp for locks and the GIL.

#include "../../cli/profile_request.h"
#include "binding.h"

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace starbench::python {

namespace {

std::vector<ProfilePoint> profile_points(const py::handle& points) {
    const auto array = py::array::ensure(points);
    if (!array || array.ndim() != 2 || array.shape(1) != 2 || array.shape(0) < 2 ||
        array.shape(0) > static_cast<py::ssize_t>(profile_points_maximum)) {
        throw ParameterError("points", "give 2 to 1000 pairs of coordinates (x, y)");
    }
    const char kind = array.dtype().kind();
    if (kind != 'f' && kind != 'i' && kind != 'u') {
        throw ParameterError("points", "the coordinates must be real numbers");
    }
    const py::array_t<double, py::array::c_style | py::array::forcecast> numbers(array);
    const auto pairs = numbers.unchecked<2>();
    std::vector<ProfilePoint> path;
    for (py::ssize_t i = 0; i < pairs.shape(0); ++i) {
        path.push_back({pairs(i, 0), pairs(i, 1)});
    }
    return path;
}

py::dict profile_dict(const LineProfile& profile) {
    const auto n = static_cast<py::ssize_t>(profile.samples.size());
    const auto channels = static_cast<py::ssize_t>(profile.samples.front().values.size());
    py::array_t<double> distances(n), x(n), y(n);
    py::array_t<std::size_t> counts(n);
    py::array_t<double> values({n, channels});
    for (py::ssize_t i = 0; i < n; ++i) {
        const auto& sample = profile.samples[static_cast<std::size_t>(i)];
        distances.mutable_at(i) = sample.distance;
        x.mutable_at(i) = sample.point.x;
        y.mutable_at(i) = sample.point.y;
        counts.mutable_at(i) = sample.count;
        std::copy(sample.values.begin(), sample.values.end(), values.mutable_data(i, 0));
    }
    py::dict result;
    result["length"] = profile.length;
    result["spacing"] = profile.spacing;
    result["across"] = profile.across;
    result["distances"] = distances;
    result["x"] = x;
    result["y"] = y;
    result["counts"] = counts;
    result["values"] = values;
    result["cross"] = py::none();
    return result;
}

py::dict measure(const SamplesObject& image, const py::object& points,
                 const ProfileRequest& request) {
    request.check();
    const auto path = profile_points(points);
    const EngineCall call;
    ProfileResult profiles;
    {
        // Read a starbench.Image in place. Only array inputs need conversion to an engine image.
        std::optional<ImageLock> lock;
        std::optional<Image> converted;
        const Image* pixels = nullptr;
        if (py::isinstance<PyImage>(image)) {
            auto& source = image.cast<PyImage&>();
            lock.emplace(source);
            pixels = source.storage.get();
        } else {
            pixels = &converted.emplace(image_value(image));
        }
        const py::gil_scoped_release release;
        profiles = request.read(*pixels, path);
    }
    py::dict result = profile_dict(profiles.along);
    if (profiles.cross) {
        result["cross"] = profile_dict(*profiles.cross);
    }
    return result;
}

} // namespace

void register_line_profile(py::module_& m) {
    // Even an explicit 40 requires cross_at. A private sentinel distinguishes omission.
    const auto omitted = py::module_::import("builtins").attr("object")();
    m.def(
        "line_profile",
        [omitted](const SamplesObject& image, const py::object& points, double width,
                  double spacing, long long most_samples, std::optional<double> cross_at,
                  const py::object& cross_length) {
            ProfileRequest request;
            request.options.width = width;
            request.options.spacing = spacing;
            request.options.most_samples = static_cast<std::size_t>(most_samples);
            request.cross_at = cross_at;
            if (!cross_length.is(omitted)) {
                try {
                    request.cross_length = cross_length.cast<double>();
                } catch (const py::cast_error&) {
                    throw ParameterError("cross_length", "give a length in pixels");
                }
            }
            return measure(image, points, request);
        },
        py::arg("image"), py::arg("points"), py::arg("width") = 1.0, py::arg("spacing") = 1.0,
        py::arg("most_samples") = 500, py::arg("cross_at") = py::none(),
        py::arg_v("cross_length", omitted, "..."),
        "Read an image (starbench.Image or array) along a path of 2 to 1000 (x, y) pairs "
        "or an array of shape (n, 2). The top left pixel centre is (0.5, 0.5). Average over "
        "width pixels (0.01 to 200) across the path every spacing pixels (0.01 to 1000000). "
        "The spacing grows if needed to keep at most most_samples (2 to 10000). At cross_at "
        "pixels along the path (0 to 1000000000, within the path), also read a perpendicular "
        "line of cross_length pixels (0.01 to 1000000, default 40, requires cross_at).\n\n"
        "Return a dict of length, spacing used, points across ('across'), 1-D numpy arrays "
        "distances, x, y and counts, values of shape (samples, channels) with NaN for count "
        "zero, and cross (the same form or None). Raises ParameterError for invalid settings. "
        "Releases the GIL.");
}

} // namespace starbench::python
