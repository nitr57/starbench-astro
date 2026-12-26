// SPDX-License-Identifier: GPL-3.0-or-later

// starbench.Image, its samples as numpy views, its metadata (header keywords and ICC profile), and
// loading and saving image files. See module.cpp for the rules on views and locks.

#include "binding.h"

#include <starbench/colour_profile.h>
#include <starbench/data_numbers.h>
#include <starbench/header_keywords.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::python {

PyImage::PyImage(Image image) : storage(std::make_shared<Image>(std::move(image))) {}

ImageLock::ImageLock(PyImage& image) : image_(image) {
    const auto self = std::this_thread::get_id();
    if (!image.mutex_.try_lock()) {
        if (image.holder_.load() == self) {
            throw std::runtime_error(
                "the image is being processed by this thread and cannot be used before that has "
                "finished (a progress callback must not use the image it reports on)");
        }
        const py::gil_scoped_release release;
        image.mutex_.lock();
    }
    image.holder_.store(self);
}

ImageLock::~ImageLock() {
    image_.holder_.store(std::thread::id{});
    image_.mutex_.unlock();
}

namespace {

std::string type_name(const py::handle& object) {
    return py::str(py::type::handle_of(object).attr("__qualname__")).cast<std::string>();
}

} // namespace

PyImage& image_argument(const py::handle& object, const char* function) {
    if (!py::isinstance<PyImage>(object)) {
        throw py::type_error(std::string(function) + " expects a starbench.Image, not " +
                             type_name(object) +
                             "; an image is made from a numpy array with starbench.Image(array)");
    }
    return object.cast<PyImage&>();
}

namespace {

// --- Text -----------------------------------------------------------------------------------
//
// Text in metadata is UTF-8 in the engine. Bytes that are not valid UTF-8 are passed to Python as
// surrogate escapes and back, so that a round trip through Python keeps them unchanged.

py::str text_object(const std::string& text) {
    PyObject* result =
        PyUnicode_DecodeUTF8(text.data(), static_cast<Py_ssize_t>(text.size()), "surrogateescape");
    if (result == nullptr) {
        throw py::error_already_set();
    }
    return py::reinterpret_steal<py::str>(result);
}

std::string text_of(const py::handle& object, const char* what) {
    if (!PyUnicode_Check(object.ptr())) {
        throw py::type_error(std::string(what) + " must be a str, not " + type_name(object));
    }
    const auto bytes = py::reinterpret_steal<py::object>(
        PyUnicode_AsEncodedString(object.ptr(), "utf-8", "surrogateescape"));
    if (!bytes) {
        throw py::error_already_set();
    }
    return std::string(PyBytes_AS_STRING(bytes.ptr()),
                       static_cast<std::size_t>(PyBytes_GET_SIZE(bytes.ptr())));
}

// --- Header keywords --------------------------------------------------------------------------

bool is_numpy_bool(const py::handle& object) {
    const py::handle type = py::type::handle_of(object);
    const std::string module = py::str(type.attr("__module__"));
    const std::string name = py::str(type.attr("__name__"));
    return module == "numpy" && (name == "bool" || name == "bool_");
}

/// A keyword value from Python: None, bool, int (64-bit), float or str; numpy scalars of those
/// kinds as well. Anything else is a TypeError, an int beyond 64 bits a ValueError; nothing is
/// converted silently into another kind.
HeaderValue header_value(const py::handle& value) {
    PyObject* object = value.ptr();
    if (value.is_none()) {
        return std::monostate{};
    }
    if (PyBool_Check(object) || is_numpy_bool(value)) {
        return PyObject_IsTrue(object) == 1;
    }
    if (PyIndex_Check(object)) {
        const auto index = py::reinterpret_steal<py::object>(PyNumber_Index(object));
        if (!index) {
            throw py::error_already_set();
        }
        int overflow = 0;
        const long long number = PyLong_AsLongLongAndOverflow(index.ptr(), &overflow);
        if (overflow != 0) {
            throw py::value_error("a keyword value must fit into 64 bits; " +
                                  py::repr(value).cast<std::string>() + " does not");
        }
        if (number == -1 && PyErr_Occurred() != nullptr) {
            throw py::error_already_set();
        }
        return std::int64_t{number};
    }
    if (PyFloat_Check(object) || (!PyUnicode_Check(object) && !PyComplex_Check(object) &&
                                  Py_TYPE(object)->tp_as_number != nullptr &&
                                  Py_TYPE(object)->tp_as_number->nb_float != nullptr)) {
        const double number = PyFloat_AsDouble(object);
        if (number == -1.0 && PyErr_Occurred() != nullptr) {
            throw py::error_already_set();
        }
        return number;
    }
    if (PyUnicode_Check(object)) {
        return text_of(value, "a keyword value");
    }
    throw py::type_error("a keyword value must be None, a bool, an int, a float or a str, not " +
                         type_name(value));
}

py::object header_value_object(const HeaderValue& value) {
    return std::visit(
        [](const auto& v) -> py::object {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return py::none();
            } else if constexpr (std::is_same_v<T, bool>) {
                return py::bool_(v);
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return py::int_(v);
            } else if constexpr (std::is_same_v<T, double>) {
                return py::float_(v);
            } else {
                return text_object(v);
            }
        },
        value);
}

HeaderKeyword make_keyword(const py::handle& name, const py::handle& value,
                           const py::handle& comment) {
    return HeaderKeyword{.name = text_of(name, "a keyword name"),
                         .value = header_value(value),
                         .comment = text_of(comment, "a keyword comment")};
}

/// A keyword from an item of the list given to Image.keywords: a Keyword, or a tuple or list
/// (name, value) or (name, value, comment).
HeaderKeyword keyword_item(const py::handle& item) {
    if (py::isinstance<HeaderKeyword>(item)) {
        return item.cast<HeaderKeyword>();
    }
    if (PyTuple_Check(item.ptr()) || PyList_Check(item.ptr())) {
        const auto parts = py::reinterpret_borrow<py::sequence>(item);
        if (parts.size() == 2) {
            return make_keyword(parts[0], parts[1], py::str(""));
        }
        if (parts.size() == 3) {
            return make_keyword(parts[0], parts[1], parts[2]);
        }
    }
    throw py::type_error("image keywords must be starbench.Keyword objects or tuples (name, value) "
                         "or (name, value, comment), not " +
                         py::repr(item).cast<std::string>());
}

std::string keyword_repr(const HeaderKeyword& keyword) {
    const py::str text = py::str("Keyword({!r}, {!r}, {!r})")
                             .format(text_object(keyword.name), header_value_object(keyword.value),
                                     text_object(keyword.comment));
    return text.cast<std::string>();
}

// --- Display function -------------------------------------------------------------------------

/// The parameters of a display function by their names in the file, in the file's order.
struct DisplayParameter {
    const char* name;
    double DisplayFunctionChannel::*member;
};

constexpr std::array<DisplayParameter, 5> display_parameters{{
    {"m", &DisplayFunctionChannel::midtones},
    {"s", &DisplayFunctionChannel::shadows},
    {"h", &DisplayFunctionChannel::highlights},
    {"l", &DisplayFunctionChannel::low},
    {"r", &DisplayFunctionChannel::high},
}};

/// The four values of one parameter (red or grey, green, blue, lightness) from a sequence of
/// four real numbers.
void set_parameter(DisplayFunction& function, const DisplayParameter& parameter,
                   const py::handle& values) {
    const auto wrong = [&] {
        return py::type_error(std::string("DisplayFunction: ") + parameter.name +
                              " must be a sequence of four numbers (red or grey, green, blue, "
                              "lightness), not " +
                              py::repr(values).cast<std::string>());
    };
    if (!PySequence_Check(values.ptr()) || PyUnicode_Check(values.ptr()) ||
        PyBytes_Check(values.ptr())) {
        throw wrong();
    }
    const auto sequence = py::reinterpret_borrow<py::sequence>(values);
    if (sequence.size() != function.channels.size()) {
        throw wrong();
    }
    for (std::size_t c = 0; c < function.channels.size(); ++c) {
        const py::object item = sequence[c];
        if (PyBool_Check(item.ptr()) || PyUnicode_Check(item.ptr()) ||
            Py_TYPE(item.ptr())->tp_as_number == nullptr ||
            Py_TYPE(item.ptr())->tp_as_number->nb_float == nullptr) {
            throw wrong();
        }
        const double number = PyFloat_AsDouble(item.ptr());
        if (number == -1.0 && PyErr_Occurred() != nullptr) {
            throw py::error_already_set();
        }
        function.channels[c].*parameter.member = number;
    }
}

DisplayFunction make_display_function(const py::handle& m, const py::handle& s, const py::handle& h,
                                      const py::handle& l, const py::handle& r,
                                      const py::handle& name) {
    DisplayFunction function;
    const std::array<py::handle, 5> values{m, s, h, l, r};
    for (std::size_t i = 0; i < values.size(); ++i) {
        set_parameter(function, display_parameters[i], values[i]);
    }
    function.name = text_of(name, "a display function's name");
    if (!function.valid()) {
        throw py::value_error("DisplayFunction: m, s and h must lie in 0..1 with s not above h, "
                              "l must be at most 0 and r at least 1, all finite");
    }
    return function;
}

py::tuple parameter_tuple(const DisplayFunction& function, const DisplayParameter& parameter) {
    py::tuple values(function.channels.size());
    for (std::size_t c = 0; c < function.channels.size(); ++c) {
        values[c] = py::float_(function.channels[c].*parameter.member);
    }
    return values;
}

std::string display_function_repr(const DisplayFunction& function) {
    std::string text = "DisplayFunction(";
    for (const DisplayParameter& parameter : display_parameters) {
        text += std::string(parameter.name) + "=" +
                py::repr(parameter_tuple(function, parameter)).cast<std::string>() + ", ";
    }
    return text + "name=" + py::repr(text_object(function.name)).cast<std::string>() + ")";
}

// --- Samples ----------------------------------------------------------------------------------

/// A numpy array of float32 over the samples of image, without a copy: shape (channels, height,
/// width), C order. base keeps the memory alive.
py::array_t<float> sample_array(Image& image, const py::handle& base) {
    const auto channels = static_cast<py::ssize_t>(image.channels());
    const auto height = static_cast<py::ssize_t>(image.height());
    const auto width = static_cast<py::ssize_t>(image.width());
    constexpr auto sample_size = static_cast<py::ssize_t>(sizeof(float));
    return py::array_t<float>(
        std::array{channels, height, width},
        std::array{height * width * sample_size, width * sample_size, sample_size},
        image.samples().data(), base);
}

py::array_t<float> samples_view(PyImage& image) {
    const ImageLock lock(image);
    // The capsule owns a copy of the pointer to the storage (module.cpp, "Views"). It takes the
    // copy over only once it exists, so nothing leaks if creating it fails.
    auto owner = std::make_unique<std::shared_ptr<Image>>(image.storage);
    const py::capsule base(owner.get(), [](void* pointer) noexcept {
        delete static_cast<std::shared_ptr<Image>*>(pointer);
    });
    std::shared_ptr<Image>& storage = *owner.release();
    return sample_array(*storage, base);
}

Image image_from_samples(const py::handle& samples) {
    const py::module_ numpy = py::module_::import("numpy");
    const auto array = numpy.attr("asarray")(samples).cast<py::array>();
    const char kind = array.dtype().kind();
    if (kind != 'f' && kind != 'i' && kind != 'u') {
        const std::string dtype = py::str(array.dtype());
        throw py::type_error("image samples must be real numbers (an array of integer or "
                             "floating-point dtype), not an array of dtype " +
                             dtype);
    }
    std::size_t channels = 1;
    std::size_t height = 0;
    std::size_t width = 0;
    if (array.ndim() == 2) {
        height = static_cast<std::size_t>(array.shape(0));
        width = static_cast<std::size_t>(array.shape(1));
    } else if (array.ndim() == 3) {
        channels = static_cast<std::size_t>(array.shape(0));
        height = static_cast<std::size_t>(array.shape(1));
        width = static_cast<std::size_t>(array.shape(2));
    } else {
        const std::string shape = py::str(py::tuple(array.attr("shape")));
        throw py::value_error("image samples must have the shape (height, width) or (channels, "
                              "height, width), not " +
                              shape);
    }
    if (channels == 0 || height == 0 || width == 0) {
        const std::string shape = py::str(py::tuple(array.attr("shape")));
        throw py::value_error("an image needs at least one channel, row and column; the samples "
                              "have the shape " +
                              shape);
    }
    Image image = Image::uninitialized(width, height, channels);
    // numpy converts and copies in one pass, from any dtype and any strides; a (height, width)
    // array is broadcast to (1, height, width). The target is a view of the new image's buffer;
    // its base only has to be an object, the image outlives the view.
    const py::capsule no_owner(image.samples().data(), [](void* /*pointer*/) noexcept {});
    numpy.attr("copyto")(sample_array(image, no_owner), array, py::arg("casting") = "unsafe");
    return image;
}

std::unique_ptr<PyImage> image_from_array(const py::handle& samples) {
    return std::make_unique<PyImage>(image_from_samples(samples));
}

std::unique_ptr<PyImage> copy_image(PyImage& image) {
    const ImageLock lock(image);
    Image copy;
    {
        const py::gil_scoped_release release;
        copy = *image.storage;
    }
    return std::make_unique<PyImage>(std::move(copy));
}

// --- Files ------------------------------------------------------------------------------------

SampleFormat sample_format_argument(const std::string& name) {
    for (const auto format :
         {SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32, SampleFormat::float32}) {
        if (sample_format_name(format) == name) {
            return format;
        }
    }
    throw py::value_error("unknown sample format '" + name + "'; use 'u8', 'u16', 'u32' or 'f32'");
}

constexpr std::array file_formats{
    std::pair{FileFormat::fits, "fits"},
    std::pair{FileFormat::xisf, "xisf"},
    std::pair{FileFormat::tiff, "tiff"},
};

FileFormat file_format_argument(const std::string& name) {
    for (const auto& [format, format_name] : file_formats) {
        if (name == format_name) {
            return format;
        }
    }
    throw py::value_error("unknown file format '" + name +
                          "'; use 'fits', 'xisf', 'tiff', 'png' or 'jpeg'");
}

// The image of the file that image names: None for the first, an int for its index from 0, a
// str for its id (or an index written as digits).
std::size_t image_index(const std::filesystem::path& path, const py::object& image) {
    if (image.is_none()) {
        return 0;
    }
    if (py::isinstance<py::bool_>(image) ||
        (!py::isinstance<py::int_>(image) && !py::isinstance<py::str>(image))) {
        throw py::type_error("image must be None, an int (the index from 0) or a str (the id), "
                             "not " +
                             std::string(py::str(py::type::of(image).attr("__name__"))));
    }
    std::vector<FileImage> images;
    {
        const py::gil_scoped_release release;
        images = list_images(path);
    }
    const std::string text = py::isinstance<py::int_>(image)
                                 ? std::to_string(image.cast<long long>())
                                 : image.cast<std::string>();
    if (const auto index = find_image(images, text)) {
        return *index;
    }
    throw py::index_error("the file holds " + std::to_string(images.size()) +
                          (images.size() == 1 ? " image" : " images") + " and none is named by " +
                          std::string(py::repr(image)));
}

std::unique_ptr<PyImage> load(const std::filesystem::path& path, bool as_stored,
                              const py::object& image_choice) {
    const EngineCall call;
    Image image;
    DataNumberScaling scaling;
    LoadOptions options;
    options.image = image_index(path, image_choice);
    {
        const py::gil_scoped_release release;
        image = load_image_with_pattern(path, options);
        if (!as_stored) {
            scaling = scale_data_numbers(image);
        }
    }
    if (scaling.scaled()) {
        const std::string notice = data_number_notice(path.filename().string(), scaling) +
                                   " Give as_stored=True to keep them as stored.";
        if (PyErr_WarnEx(PyExc_UserWarning, notice.c_str(), 1) != 0) {
            throw py::error_already_set();
        }
    }
    return std::make_unique<PyImage>(std::move(image));
}

// The export format named by format, or by the extension of path when format is None; none for
// the formats save_image saves.
std::optional<ExportFormat> export_format_argument(const std::filesystem::path& path,
                                                   const std::optional<std::string>& format) {
    if (!format) {
        return export_format_from_extension(path);
    }
    if (*format == "png") {
        return ExportFormat::png;
    }
    if (*format == "jpeg") {
        return ExportFormat::jpeg;
    }
    return std::nullopt;
}

// An export to PNG or JPEG (starbench/image_export.h), as File > Export of the program writes it.
void export_to(PyImage& image, const std::filesystem::path& path, ExportFormat format,
               const std::optional<std::string>& samples, const std::optional<int>& quality,
               const std::optional<std::int64_t>& longest_side) {
    ExportOptions options;
    options.format = format;
    if (samples) {
        const SampleFormat chosen = sample_format_argument(*samples);
        if (chosen == SampleFormat::uint16 && format == ExportFormat::png) {
            options.png_bits = 16;
        } else if (chosen != SampleFormat::uint8) {
            throw py::value_error(format == ExportFormat::png
                                      ? "a PNG file holds samples 'u8' or 'u16'"
                                      : "a JPEG file holds samples 'u8'");
        }
    }
    if (quality) {
        if (format != ExportFormat::jpeg) {
            throw py::value_error("quality is for JPEG files only");
        }
        if (*quality < 1 || *quality > 100) {
            throw py::value_error("quality is from 1 to 100, not " + std::to_string(*quality));
        }
        options.jpeg_quality = *quality;
    }
    if (longest_side) {
        if (*longest_side < 1 || static_cast<std::uint64_t>(*longest_side) > largest_export_side) {
            throw py::value_error("longest_side is from 1 to " +
                                  std::to_string(largest_export_side) + " pixels, not " +
                                  std::to_string(*longest_side));
        }
        options.longest_side = static_cast<std::size_t>(*longest_side);
    }
    const EngineCall call;
    ExportResult result;
    // What the integers of the file limited, as a UserWarning once the GIL is held again.
    ExecutionContext context;
    std::vector<std::string> warnings;
    collect_warnings(context, warnings);
    {
        const ImageLock lock(image);
        const py::gil_scoped_release release;
        result = export_image(*image.storage, path, options, context);
    }
    if (result.data_numbers.scaled()) {
        const char* notice = "The image's samples are data numbers (more than half of them above "
                             "1); the export divided them by 65535 to the range 0 to 1.";
        if (PyErr_WarnEx(PyExc_UserWarning, notice, 1) != 0) {
            throw py::error_already_set();
        }
    }
    if (result.foreign_profile) {
        warnings.push_back(export_profile_warning(*result.foreign_profile));
    }
    raise_warnings(warnings);
}

void save(const ImageObject& image_object, const std::filesystem::path& path,
          const std::optional<std::string>& samples, const std::optional<std::string>& format,
          const std::optional<int>& quality, const std::optional<std::int64_t>& longest_side,
          bool checksums) {
    PyImage& image = image_argument(image_object, "save_image");
    check_replaces_one_image(path);
    if (const auto exported = export_format_argument(path, format)) {
        if (checksums) {
            throw py::value_error("checksums is for XISF files only");
        }
        export_to(image, path, *exported, samples, quality, longest_side);
        return;
    }
    if (quality || longest_side) {
        throw py::value_error("quality and longest_side are for PNG and JPEG files only");
    }
    SaveOptions options;
    options.sample_format = sample_format_argument(samples.value_or("f32"));
    if (format) {
        options.format = file_format_argument(*format);
    }
    const auto chosen = options.format ? options.format : format_from_extension(path);
    if (checksums && chosen && *chosen != FileFormat::xisf) {
        throw py::value_error("checksums is for XISF files only");
    }
    options.checksum_xisf = checksums;
    const EngineCall call;
    // What integer samples limited and what the file does not hold (saving_notes), as
    // UserWarnings once the GIL is held again.
    ExecutionContext context;
    std::vector<std::string> warnings;
    collect_warnings(context, warnings);
    std::vector<std::string> notes;
    {
        const ImageLock lock(image);
        const py::gil_scoped_release release;
        notes = saving_notes(*image.storage, path, options);
        save_image(*image.storage, path, options, context);
    }
    warnings.insert(warnings.end(), notes.begin(), notes.end());
    raise_warnings(warnings);
}

py::list read_header(const std::filesystem::path& path, const py::object& image) {
    const EngineCall call;
    ImageFileInfo info;
    const std::size_t index = image_index(path, image);
    {
        const py::gil_scoped_release release;
        info = inspect_image(path, index);
    }
    return keywords_list(info.metadata.keywords);
}

py::object file_written(const std::filesystem::path& path, const py::object& image) {
    const EngineCall call;
    const std::size_t index = image_index(path, image);
    std::string written;
    {
        const py::gil_scoped_release release;
        written = inspect_image_header(path, index).written;
    }
    if (written.empty()) {
        return py::none();
    }
    return text_object(written);
}

py::list images_of(const std::filesystem::path& path) {
    const EngineCall call;
    std::vector<FileImage> images;
    {
        const py::gil_scoped_release release;
        images = list_images(path);
    }
    py::list list;
    for (const FileImage& image : images) {
        py::dict entry;
        entry["index"] = image.index;
        entry["id"] = text_object(image.id);
        entry["width"] = image.width;
        entry["height"] = image.height;
        entry["channels"] = image.channels;
        entry["samples"] =
            image.problem.empty()
                ? py::object(text_object(std::string(sample_format_name(image.sample_format))))
                : py::object(py::none());
        entry["problem"] =
            image.problem.empty() ? py::object(py::none()) : py::object(text_object(image.problem));
        list.append(entry);
    }
    return list;
}

py::list properties_list(const ImageMetadata& metadata, std::size_t width, std::size_t height,
                         std::size_t channels) {
    py::list list;
    for (const ImageProperty& property : image_properties(metadata, width, height, channels)) {
        py::dict entry;
        entry["identifier"] = text_object(property.identifier);
        entry["type"] = text_object(property.type);
        entry["size"] = text_object(property.size);
        entry["value"] = text_object(property.value);
        entry["description"] = text_object(property.description);
        list.append(entry);
    }
    return list;
}

py::list properties_of(const py::handle& source) {
    if (py::isinstance<PyImage>(source)) {
        PyImage& image = image_argument(source, "image_properties");
        const ImageLock lock(image);
        const Image& stored = *image.storage;
        return properties_list(stored.metadata(), stored.width(), stored.height(),
                               stored.channels());
    }
    const auto path = source.cast<std::filesystem::path>();
    const EngineCall call;
    ImageFileInfo info;
    {
        const py::gil_scoped_release release;
        info = inspect_image(path);
    }
    return properties_list(info.metadata, info.width, info.height, info.channels);
}

py::object colour_profile_of(const ImageObject& image_object) {
    PyImage& image = image_argument(image_object, "colour_profile");
    std::optional<ColourProfile> profile;
    {
        const ImageLock lock(image);
        profile = image_colour_profile(*image.storage);
    }
    if (!profile) {
        return py::none();
    }
    const char* kind = "not_convertible";
    switch (profile->kind) {
    case ColourProfileKind::srgb:
        kind = "srgb";
        break;
    case ColourProfileKind::convertible:
        kind = "convertible";
        break;
    case ColourProfileKind::not_convertible:
        break;
    }
    py::dict result;
    result["kind"] = kind;
    result["name"] = text_object(profile->name);
    result["reason"] = text_object(profile->reason);
    return result;
}

py::list uses_of(const std::string& name) {
    py::list list;
    for (const KeywordUse& use : keyword_uses(name)) {
        list.append(py::make_tuple(text_object(use.reader), text_object(use.purpose)));
    }
    return list;
}

py::tuple available_formats() {
    py::list names;
    for (const auto& [format, name] : file_formats) {
        if (format_available(format)) {
            names.append(name);
        }
    }
    return py::tuple(names);
}

} // namespace

Image image_value(const py::handle& object) {
    if (!py::isinstance<PyImage>(object)) {
        return image_from_samples(object);
    }
    PyImage& image = object.cast<PyImage&>();
    const ImageLock lock(image);
    Image copy;
    {
        const py::gil_scoped_release release;
        copy = *image.storage;
    }
    return copy;
}

py::array_t<float> read_only_samples(std::shared_ptr<const Image> image) {
    // As samples_view, with a pointer to an immutable image; the array is marked read-only, and
    // numpy refuses to make it writable again, since its base (the capsule) has no writable
    // buffer.
    auto owner = std::make_unique<std::shared_ptr<const Image>>(std::move(image));
    const py::capsule base(owner.get(), [](void* pointer) noexcept {
        delete static_cast<std::shared_ptr<const Image>*>(pointer);
    });
    const Image& stored = **owner.release();
    const auto channels = static_cast<py::ssize_t>(stored.channels());
    const auto height = static_cast<py::ssize_t>(stored.height());
    const auto width = static_cast<py::ssize_t>(stored.width());
    constexpr auto sample_size = static_cast<py::ssize_t>(sizeof(float));
    py::array_t<float> array(
        std::array{channels, height, width},
        std::array{height * width * sample_size, width * sample_size, sample_size},
        stored.samples().data(), base);
    array.attr("flags").attr("writeable") = false;
    return array;
}

py::array_t<float> owned_samples(Image image) {
    auto owner =
        std::make_unique<std::shared_ptr<Image>>(std::make_shared<Image>(std::move(image)));
    const py::capsule base(owner.get(), [](void* pointer) noexcept {
        delete static_cast<std::shared_ptr<Image>*>(pointer);
    });
    std::shared_ptr<Image>& storage = *owner.release();
    return sample_array(*storage, base);
}

py::list keywords_list(const std::vector<HeaderKeyword>& keywords) {
    py::list list;
    for (const HeaderKeyword& keyword : keywords) {
        list.append(py::cast(keyword, py::return_value_policy::copy));
    }
    return list;
}

std::vector<HeaderKeyword> keywords_argument(const py::iterable& items) {
    std::vector<HeaderKeyword> keywords;
    for (const py::handle item : items) {
        keywords.push_back(keyword_item(item));
    }
    return keywords;
}

py::bytes icc_profile_bytes(const std::vector<std::byte>& profile) {
    return {reinterpret_cast<const char*>(profile.data()), profile.size()};
}

std::vector<std::byte> icc_profile_argument(const py::handle& value) {
    std::vector<std::byte> profile;
    if (!value.is_none()) {
        const auto bytes = py::reinterpret_steal<py::object>(PyBytes_FromObject(value.ptr()));
        if (!bytes) {
            throw py::error_already_set();
        }
        const auto* data = reinterpret_cast<const std::byte*>(PyBytes_AS_STRING(bytes.ptr()));
        profile.assign(data, data + static_cast<std::size_t>(PyBytes_GET_SIZE(bytes.ptr())));
    }
    return profile;
}

py::object display_function_object(const std::optional<DisplayFunction>& function) {
    if (!function) {
        return py::none();
    }
    return py::cast(*function, py::return_value_policy::copy);
}

std::optional<DisplayFunction> display_function_argument(const py::handle& value) {
    if (value.is_none()) {
        return std::nullopt;
    }
    if (!py::isinstance<DisplayFunction>(value)) {
        throw py::type_error("a display function must be a starbench.DisplayFunction or None, "
                             "not " +
                             type_name(value));
    }
    return value.cast<DisplayFunction>();
}

void register_image(py::module_& m) {
    py::class_<DisplayFunction>(
        m, "DisplayFunction",
        "How an image is meant to be shown on the screen, as an XISF file stores it (the "
        "DisplayFunction element of the XISF 1.0 specification): it never changes the "
        "samples. Each parameter has four values, for red (or the grey of a mono image), "
        "green, blue and lightness: m the midtones balance (0.5 is linear), s and h the "
        "shadows and highlights clipping points, l and r the range expansion. A sample v is "
        "shown as x = (v - s) / (h - s) clipped to 0..1 (x = s when s equals h), "
        "y = (m - 1) x / ((2m - 1) x - m), then (y - l) / (r - l). The lightness applies to a "
        "display of the lightness of a colour image. The defaults are the identity. m, s and h "
        "must lie in 0..1 with s not above h, l must be at most 0 and r at least 1 (ValueError "
        "otherwise). "
        "Display functions are immutable; to change an image's, assign a new one to "
        "Image.display_function.")
        .def(py::init(&make_display_function), py::kw_only(),
             py::arg("m") = py::make_tuple(0.5, 0.5, 0.5, 0.5),
             py::arg("s") = py::make_tuple(0.0, 0.0, 0.0, 0.0),
             py::arg("h") = py::make_tuple(1.0, 1.0, 1.0, 1.0),
             py::arg("l") = py::make_tuple(0.0, 0.0, 0.0, 0.0),
             py::arg("r") = py::make_tuple(1.0, 1.0, 1.0, 1.0), py::arg("name") = py::str(""))
        .def_property_readonly(
            "m", [](const DisplayFunction& f) { return parameter_tuple(f, display_parameters[0]); },
            "Midtones balance of red (or grey), green, blue and lightness.")
        .def_property_readonly(
            "s", [](const DisplayFunction& f) { return parameter_tuple(f, display_parameters[1]); },
            "Shadows clipping points.")
        .def_property_readonly(
            "h", [](const DisplayFunction& f) { return parameter_tuple(f, display_parameters[2]); },
            "Highlights clipping points.")
        .def_property_readonly(
            "l", [](const DisplayFunction& f) { return parameter_tuple(f, display_parameters[3]); },
            "Shadows dynamic range expansion.")
        .def_property_readonly(
            "r", [](const DisplayFunction& f) { return parameter_tuple(f, display_parameters[4]); },
            "Highlights dynamic range expansion.")
        .def_property_readonly(
            "name", [](const DisplayFunction& f) { return text_object(f.name); },
            "The name the file gives it; '' for none.")
        .def_property_readonly(
            "identity", [](const DisplayFunction& f) { return f.identity(); },
            "Whether it shows the samples as they are (the name does not count).")
        .def("__eq__",
             [](const DisplayFunction& function, const py::handle& other) -> py::object {
                 if (!py::isinstance<DisplayFunction>(other)) {
                     return py::reinterpret_borrow<py::object>(Py_NotImplemented);
                 }
                 return py::bool_(function == other.cast<const DisplayFunction&>());
             })
        .def("__repr__", &display_function_repr);

    py::class_<HeaderKeyword>(
        m, "Keyword",
        "One header keyword of an image: name, value and comment, as stored in the file.\n\n"
        "The value is None (no value; always so for COMMENT and HISTORY, whose text is the "
        "comment), a bool, an int (64 bits), a float or a str. Keywords are immutable; to change "
        "an image's keywords, assign a new list to Image.keywords.")
        .def(py::init(&make_keyword), py::arg("name"), py::arg("value") = py::none(),
             py::arg("comment") = py::str(""))
        .def_property_readonly(
            "name", [](const HeaderKeyword& keyword) { return text_object(keyword.name); })
        .def_property_readonly(
            "value",
            [](const HeaderKeyword& keyword) { return header_value_object(keyword.value); })
        .def_property_readonly(
            "comment", [](const HeaderKeyword& keyword) { return text_object(keyword.comment); })
        .def("__eq__",
             [](const HeaderKeyword& keyword, const py::handle& other) -> py::object {
                 if (!py::isinstance<HeaderKeyword>(other)) {
                     return py::reinterpret_borrow<py::object>(Py_NotImplemented);
                 }
                 return py::bool_(keyword == other.cast<const HeaderKeyword&>());
             })
        .def("__repr__", &keyword_repr);

    py::class_<PyImage>(
        m, "Image",
        "An image: 32-bit floating-point samples with header keywords and an ICC profile.\n\n"
        "Image(samples) creates one from an array-like of shape (height, width) or (channels, "
        "height, width) and any integer or floating-point dtype; the values are converted to "
        "float32 and copied. The nominal range of samples is 0 to 1; values outside it and NaN "
        "are kept.\n\n"
        "samples is a writable numpy view of the image's memory, without a copy. Processes are "
        "applied in place; views taken before a process show its result when the image keeps its "
        "size. See the package documentation for the rules.")
        .def(py::init(&image_from_array), py::arg("samples"))
        .def_property_readonly(
            "width",
            [](PyImage& image) {
                const ImageLock lock(image);
                return image.storage->width();
            },
            "Width in pixels.")
        .def_property_readonly(
            "height",
            [](PyImage& image) {
                const ImageLock lock(image);
                return image.storage->height();
            },
            "Height in pixels.")
        .def_property_readonly(
            "channels",
            [](PyImage& image) {
                const ImageLock lock(image);
                return image.storage->channels();
            },
            "Number of channels: 1 for mono, 3 for RGB.")
        .def_property_readonly(
            "shape",
            [](PyImage& image) {
                const ImageLock lock(image);
                const Image& stored = *image.storage;
                return py::make_tuple(stored.channels(), stored.height(), stored.width());
            },
            "(channels, height, width), the shape of samples.")
        .def_property_readonly(
            "samples", &samples_view,
            "The samples as a writable numpy array of float32 with shape (channels, height, "
            "width): channel after channel, each row by row from the top row, each row from left "
            "to right. It is a view of the image's memory, not a copy: writing to it changes the "
            "image, and it stays valid as long as it exists, also after the image is deleted. "
            "When a process changes the image, the views taken before show the result if the "
            "size stays the same; otherwise they keep the samples from before. Each access "
            "returns a new array object over the same memory.")
        .def_property(
            "keywords",
            [](PyImage& image) {
                const ImageLock lock(image);
                return keywords_list(image.storage->metadata().keywords);
            },
            [](PyImage& image, const py::iterable& items) {
                std::vector<HeaderKeyword> keywords = keywords_argument(items);
                const ImageLock lock(image);
                image.storage->metadata().keywords = std::move(keywords);
            },
            "The header keywords in file order, as a new list of Keyword objects. Changing the "
            "list does not change the image; assign a list (of Keyword objects or tuples (name, "
            "value) or (name, value, comment)) to replace them. Keywords that only describe how "
            "a file stores the samples (such as BITPIX or NAXIS1 in FITS) are not kept; writers "
            "generate them.")
        .def_property(
            "icc_profile",
            [](PyImage& image) {
                const ImageLock lock(image);
                return icc_profile_bytes(image.storage->metadata().icc_profile);
            },
            [](PyImage& image, const py::handle& value) {
                std::vector<std::byte> profile = icc_profile_argument(value);
                const ImageLock lock(image);
                image.storage->metadata().icc_profile = std::move(profile);
            },
            "The embedded ICC colour profile as bytes, empty (b'') when the image has none. "
            "Assign bytes (or any bytes-like object) to replace it, None or b'' to remove it.")
        .def_property(
            "display_function",
            [](PyImage& image) {
                const ImageLock lock(image);
                return display_function_object(image.storage->metadata().display_function);
            },
            [](PyImage& image, const py::handle& value) {
                std::optional<DisplayFunction> function = display_function_argument(value);
                const ImageLock lock(image);
                image.storage->metadata().display_function = std::move(function);
            },
            "The display function stored with the image (a DisplayFunction), or None when it "
            "has none. Read from XISF files and written to them as it is (the identity too); "
            "FITS and TIFF files have none. Processes do not change it: after a stretch, assign "
            "None, or the saved file would be shown stretched twice by programs that apply it. "
            "Assign a DisplayFunction to replace it, None to remove it.")
        .def("copy", &copy_image, "An independent copy of the image: samples and metadata.")
        .def("__copy__", &copy_image)
        .def(
            "__deepcopy__",
            [](PyImage& image, const py::handle& /*memo*/) { return copy_image(image); },
            py::arg("memo"))
        .def("__repr__", [](PyImage& image) {
            const ImageLock lock(image);
            const Image& stored = *image.storage;
            std::string text = "<starbench.Image " + std::to_string(stored.width()) + "x" +
                               std::to_string(stored.height()) + ", " +
                               std::to_string(stored.channels()) +
                               (stored.channels() == 1 ? " channel, " : " channels, ") +
                               std::to_string(stored.metadata().keywords.size()) + " keywords";
            if (!stored.metadata().icc_profile.empty()) {
                text += ", ICC profile of " + std::to_string(stored.metadata().icc_profile.size()) +
                        " bytes";
            }
            if (stored.metadata().display_function) {
                text += ", display function";
            }
            return text + ">";
        });

    m.def(
        "load_image", &load, py::arg("path"), py::kw_only(), py::arg("as_stored") = false,
        py::arg("image") = py::none(),
        "Loads an image file: FITS, and XISF and TIFF if this build includes them (see "
        "available_formats). The format is recognised from the content, not from the name. "
        "The raw files of cameras (.dng, .cr2, .cr3, .nef, .arw, .raf and others) load if the "
        "build includes LibRaw: one channel with the mosaic of the sensor, whose pattern is "
        "the keyword BAYERPAT, with the black level kept and 65535 as full scale whatever the "
        "bit depth of the camera; as most of them begin like TIFF files, the extension tells "
        "them from one. They can not be saved. "
        "Integer samples are scaled to 0..1 by the range of their type (8-bit by 255, 16-bit "
        "by 65535, ...); floating-point samples are taken as they are, except samples stored "
        "as data numbers (more than half of them above 1, as some programs write counts of 0 "
        "to 65535): those are divided by 65535 to 0..1, with a UserWarning that says so, and "
        "DATAMIN, DATAMAX and a HISTORY keyword record it. as_stored=True keeps them as the "
        "file has them; the stretches and Curves then refuse the image. Header keywords, the "
        "ICC profile and the display function of an XISF file are kept. The keyword BAYERPAT "
        "of a raw colour frame names the colours of the pixels as loaded, whatever the row "
        "order of the file, also where an XISF file gives the pattern as an element. path is "
        "a str or an os.PathLike. An XISF file, or a raw file with a series of exposures, can hold "
        "several images (list_images): image names the "
        "one to load by its index from 0 (an int) or its id (a str), the first by default; "
        "IndexError for one the file does not hold. A Starbench project (XISF with layers) "
        "loads as its picture, the composite; read_project reads its layers. Raises "
        "ImageIoError.");
    m.def("list_images", &images_of, py::arg("path"),
          "The images of an image file, as a list of dicts with the keys index (from 0), id "
          "(the XISF image id, '' for none), width, height, channels, samples ('u8', 'u16', "
          "'u32', 'f32', 'f64', ...) and problem (why the image cannot be read, or None; then "
          "samples is None). Of a FITS or TIFF file only the first image can be read, and it "
          "alone is listed; an XISF file can hold several. "
          "Raises ImageIoError for a file that cannot be read at all.");
    m.def("save_image", &save, py::arg("image"), py::arg("path"), py::kw_only(),
          py::arg("samples") = py::none(), py::arg("format") = py::none(),
          py::arg("quality") = py::none(), py::arg("longest_side") = py::none(),
          py::arg("checksums") = false,
          "Saves an image. format is 'fits', 'xisf', 'tiff', 'png' or 'jpeg', or None to take "
          "it from the file name extension (.png, .jpg and .jpeg included). samples is the "
          "stored sample format: 'u8', 'u16', 'u32' or 'f32' (the default for FITS, XISF and "
          "TIFF). Integer formats map 0..1 to the full range of the type, rounding to the "
          "nearest value and clamping values outside 0..1; NaN is stored as 0. Where that "
          "clamped samples, a UserWarning says how many lay above 1, below 0, were infinite "
          "or had no value, with the highest and lowest; the file is written all the same. "
          "checksums=True, for XISF files only, adds SHA-256 checksums to the data blocks, so "
          "that damage to the file is noticed when it is read. "
          "The file is written under a temporary name and renamed at the end, so a failed "
          "save leaves an existing file untouched. A UserWarning names what the format does not "
          "hold of the image, such as the header keywords in a TIFF file, with the formats that "
          "do, and what a replaced file held beside its image. An existing file is replaced "
          "without a question, except a Starbench project (save_project replaces one) and a file "
          "that holds several images, or tables beside its image: that raises ImageIoError, as "
          "saving would replace all of them. Raises "
          "ImageIoError.\n\n"
          "PNG and JPEG are exports for sharing, written as File > Export of the program writes "
          "them: 'u8' (the default) or, for PNG, 'u16' samples; quality for JPEG, 1 to 100 "
          "(default 92; chroma at full resolution from 90 up); longest_side resamples the image "
          "so that its longer side has that many pixels. The samples are taken as sRGB and the "
          "file is tagged so; grey for an image of one or two channels, colour from the first "
          "three otherwise. No header keyword goes into the file. The samples are written as "
          "they are: stretch a linear image first (auto_stretch); samples outside 0 to 1 are "
          "clamped with a UserWarning as above. An image in data numbers is divided by 65535 "
          "first, with a UserWarning. An image whose ICC profile is not sRGB is written "
          "unconverted, with a UserWarning that says whether convert_to_srgb can convert it; if "
          "so, apply that first.");
    m.def("file_written", &file_written, py::arg("path"), py::kw_only(),
          py::arg("image") = py::none(),
          "Return the timestamp recorded in FITS DATE or XISF:CreationTime as text, or None "
          "if absent. No time zone conversion is applied. This is the time of writing, distinct "
          "from DATE-OBS. The path and image arguments work as in read_header.");
    m.def("read_header", &read_header, py::arg("path"), py::kw_only(),
          py::arg("image") = py::none(),
          "The header of an image file as a list of Keyword, in the order of the file, read "
          "without the pixels: the FITS keywords of a FITS or XISF file (TIFF files have none). "
          "The records the file writers write themselves (SIMPLE, BITPIX, NAXIS..., BZERO, "
          "BSCALE, ROWORDER, DATE, END) are not part of it. Use file_written(path) for the "
          "file timestamp. To edit a header, apply the process "
          "image_header: starbench.image_header(image, edits=\"set FILTER = 'Ha'\"). path is a "
          "str or an os.PathLike; image names an image of a file of several as load_image "
          "does. Raises ImageIoError.");
    m.def("image_properties", &properties_of, py::arg("source"),
          "The typed properties Starbench holds about an image (a starbench.Image) or an image "
          "file (a path), as a list of dicts with the keys identifier, type (as XISF names "
          "them: UInt32, Float64, Boolean, String, F64Vector, F64Matrix, ByteArray), size "
          "('2' for a vector of two, '2x2' for a matrix, '' for a scalar), value (as text; long "
          "vectors and matrices shortened with '...') and description: the size, the "
          "astrometric solution of the header keywords, the ICC profile and the display "
          "function. XISF properties of a file are not kept when it is read.");
    m.def("colour_profile", &colour_profile_of, py::arg("image"),
          "What the ICC colour profile of an image (Image.icc_profile) says about its colours, "
          "judged by its numbers and not by its name, as a dict with the keys kind, name and "
          "reason; None for an image without a profile or with fewer than three channels. kind "
          "is 'srgb' (Starbench takes the samples of every colour image so), 'convertible' "
          "(another colour space, which starbench.convert_to_srgb converts) or "
          "'not_convertible', with the reason as a sentence. name is the name the profile gives "
          "itself, '' for none.");
    m.def("keyword_uses", &uses_of, py::arg("name"),
          "What Starbench reads a header keyword for, as a list of (reader, purpose) tuples: "
          "the processes and windows that read it by its name; [] for a keyword nothing "
          "reads.");
    m.def("available_formats", &available_formats,
          "The file formats this build reads and writes, as a tuple of 'fits', 'xisf' and "
          "'tiff'. FITS is always included. The raw files of cameras, which are only read, are "
          "not among them.");
}

} // namespace starbench::python
