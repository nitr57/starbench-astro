// SPDX-License-Identifier: GPL-3.0-or-later

// XISF reading by this code (io/xisf_header.h) and writing through libXISF (Dušan Poizl,
// GPL-3.0-or-later, https://gitea.nouspiro.space/nou/libXISF).
//
// Format rules are taken from the XISF Version 1.0 Specification, revision 2 (version 1.02,
// October 2026). Sections used besides those of io/xisf_header.h:
//
//   Definitions    "Channel": the nominal channels of the colour space come first, any further
//                  channels are alpha channels
//   5.2, 7.2       a unit may hold several images, which a decoder reads
//   8.4, 11.1      Property element: id, type, scalar or vector data, comment
//   10.4           byteOrder attribute
//   11.5           Image element: geometry, sampleFormat, bounds, colorSpace, pixelStorage, id
//   11.6           FITSKeyword element: name, value as in a FITS value field, comment
//   11.7           ICCProfile element
//   8.5.6, 11.9    display function and DisplayFunction element: attributes m, s, h, l, r of four
//                  colon-separated numbers (red or grey, green, blue, lightness), optional name;
//                  a child of the Image element, or of the root element named by a Reference
//                  child of the image
//
// Reading. The header is parsed by this code (a strict subset of XML; anything outside it is
// refused) and every data block the header declares is checked before anything is read:
// attachments lie inside the file, compressed sizes add up, declared uncompressed sizes are
// within what the codec can produce from the compressed size, property vectors and matrices fit
// their data, and the geometry of an image matches the size of its data block. A data block of
// a kind that is not supported (a location such as path(...), an unknown codec or checksum
// algorithm) makes only the element it belongs to unavailable (section 7): an image with one
// cannot be read, a property or ICC profile with one is left out, and the rest of the unit is read
// as usual. Data blocks are decoded by io/xisf_header.cpp, compressed ones with any number of
// subblocks. A block with a checksum (10.5) is verified before its data are used, also one read
// where it lies (below): a whole image, the rows of an image and an ICC profile; one that does
// not match fails with an error that names it.
//
// The images of a unit are the Image children of the root element, in file order; index 0, the
// first, is the one read unless another is asked for (LoadOptions::image). Each is read with its
// own FITS keywords (typed as in FITS, in file order, without the keywords that describe FITS
// storage), ICC profile, display function (one that does not follow the specification is left
// out and the image is read without it), properties as their header gives them (ImageFileInfo::
// properties, never decoded from a data block) and id. Thumbnails, the colour filter array (but
// for its pattern, ImageFileInfo::cfa_pattern), bounds, offset and orientation are not kept.
// Floating-point samples are taken as stored, whatever the bounds attribute declares; as they are
// read they are counted against it, and those that cannot be what the file declares are reported
// (ImplausibleSamples, read_xisf). The exposure of an image that names it by a property only is
// given as a keyword (exposure_keyword). An image whose features are not supported (complex
// samples, more dimensions, the CIE L*a*b* colour space) is named by list_xisf with its problem,
// and the others stay readable.
//
// Pixels of a data block that is attached to the file without compression are read where they
// lie: ranges of rows (open_xisf_rows), and the whole image by several threads at once, straight
// into the image where the file holds 32-bit floating point samples as the image does (the usual
// case of stacked masters), so that a large file opens in the time the memory takes to be filled.
// Other data blocks (compressed, or embedded in the header) are decoded whole first.
//
// The image weight property is identified as a per-channel vector in Pleiades Astrophoto,
// PixInsight 1.9.6 Lockhart Released, 2026,
// https://pixinsight.net/dev/index.php?articles/pixinsight-1-9-6-lockhart-released.28/
// Starbench uses F64Vector and accepts F32Vector as well.
//
// Writing produces a monolithic file with one planar image: Gray for one or two
// channels, RGB for three or more; channels beyond the nominal ones (1 for Gray, 3 for RGB) are
// alpha channels by the specification's definition. The display function and channel weights,
// when present, are added to the header as libXISF writes. Attached blocks move behind the
// longer header. The checksums of the data blocks (10.5), when asked for, are added there too;
// the digest of the samples is taken from the bytes on their way to the file and put into the
// header last.

#include "io/xisf_format.h"

#include "external/sha256.h"
#include "frames/acquisition.h"
#include "io/binary_file.h"
#include "io/format.h"
#include "io/header_text.h"
#include "io/sample_conversion.h"
#include "io/xisf_header.h"
#include "process/parallel.h"
#include <starbench/frame_weight.h>

#include <libxisf.h>

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <ios>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <ostream>
#include <span>
#include <streambuf>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

namespace {

// Longest value of a complex property that is accepted.
constexpr std::size_t max_complex_value_size = 256;

// This code needs libXISF 0.2.17 or newer for writing, the release it is tested with. libXISF has
// no version macro; 0.2.17 is the first release whose Variant has a setValue overload for
// const char*.
template <typename Value>
constexpr bool has_c_string_setter =
    requires { static_cast<void (Value::*)(const char*)>(&Value::setValue); };
static_assert(has_c_string_setter<LibXISF::Variant>,
              "libXISF 0.2.17 or newer is required; configure with -DSTARBENCH_FETCH_XISF=ON to "
              "build it from source");

// Runs a libXISF call and converts its exceptions into FormatError. bad_alloc is passed on, so
// that the caller reports a lack of memory as such.
template <typename Function>
decltype(auto) call_library(std::string_view context, Function&& function) {
    try {
        return function();
    } catch (const FormatError&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        throw FormatError(std::string(context) + ": " + error.what());
    }
}

// --- Header checks ----------------------------------------------------------------------------

std::optional<std::uint64_t> property_element_size(std::string_view type, bool matrix) {
    struct TypeSize {
        std::string_view name;
        std::uint64_t size;
    };
    // Type names of the specification (8.4), with the aliases some writers use.
    static constexpr std::array<TypeSize, 16> vectors{{
        {"I8Vector", 1},
        {"UI8Vector", 1},
        {"ByteArray", 1},
        {"I16Vector", 2},
        {"UI16Vector", 2},
        {"I32Vector", 4},
        {"IVector", 4},
        {"UI32Vector", 4},
        {"UIVector", 4},
        {"I64Vector", 8},
        {"UI64Vector", 8},
        {"F32Vector", 4},
        {"F64Vector", 8},
        {"Vector", 8},
        {"C32Vector", 8},
        {"C64Vector", 16},
    }};
    static constexpr std::array<TypeSize, 16> matrices{{
        {"I8Matrix", 1},
        {"UI8Matrix", 1},
        {"ByteMatrix", 1},
        {"I16Matrix", 2},
        {"UI16Matrix", 2},
        {"I32Matrix", 4},
        {"IMatrix", 4},
        {"UI32Matrix", 4},
        {"UIMatrix", 4},
        {"I64Matrix", 8},
        {"UI64Matrix", 8},
        {"F32Matrix", 4},
        {"F64Matrix", 8},
        {"Matrix", 8},
        {"C32Matrix", 8},
        {"C64Matrix", 16},
    }};
    for (const auto& entry : matrix ? matrices : vectors) {
        if (entry.name == type) {
            return entry.size;
        }
    }
    return std::nullopt;
}

// A property whose vector or matrix does not fit its data block, or whose complex value is
// implausibly long, makes the file damaged.
void check_property(const XmlElement& element, std::uint64_t data_size) {
    const std::string* type_attribute = element.attribute("type");
    const std::string_view type =
        type_attribute == nullptr ? std::string_view{} : std::string_view(*type_attribute);
    const auto count_of = [&](std::string_view name) -> std::uint64_t {
        const std::string* text = element.attribute(name);
        if (text == nullptr) {
            return 0;
        }
        const auto value = parse_unsigned(*text);
        if (!value) {
            throw FormatError("invalid " + std::string(name) + " attribute of " +
                              describe(element));
        }
        return *value;
    };
    std::optional<std::uint64_t> elements;
    std::uint64_t element_size = 0;
    if (const auto size = property_element_size(type, false)) {
        element_size = *size;
        elements = count_of("length");
    } else if (const auto matrix_size = property_element_size(type, true)) {
        element_size = *matrix_size;
        const std::uint64_t rows = count_of("rows");
        const std::uint64_t columns = count_of("columns");
        constexpr auto int_max = static_cast<std::uint64_t>(INT_MAX);
        if (rows > int_max || columns > int_max || (rows != 0 && columns > int_max / rows)) {
            throw FormatError("the matrix " + describe(element) + " is too large");
        }
        elements = rows * columns;
    } else if (type == "Complex32" || type == "Complex64" || type == "Complex") {
        const std::string* value = element.attribute("value");
        if (value != nullptr && value->size() > max_complex_value_size) {
            throw FormatError("the value of " + describe(element) + " is too long");
        }
    }
    if (!elements) {
        return;
    }
    if (checked_multiply(*elements, element_size) > data_size) {
        throw FormatError("the data block of " + describe(element) +
                          " is too small for its length");
    }
}

struct StoredFormat {
    std::string_view name;
    std::uint64_t size;
    SampleFormat format;
    bool complex;
};

constexpr std::array<StoredFormat, 8> stored_formats{{
    {"UInt8", 1, SampleFormat::uint8, false},
    {"UInt16", 2, SampleFormat::uint16, false},
    {"UInt32", 4, SampleFormat::uint32, false},
    {"UInt64", 8, SampleFormat::uint64, false},
    {"Float32", 4, SampleFormat::float32, false},
    {"Float64", 8, SampleFormat::float64, false},
    {"Complex32", 8, SampleFormat::float32, true},
    {"Complex64", 16, SampleFormat::float64, true},
}};

// What the header says about an image.
struct ImageLayout {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    SampleFormat sample_format = SampleFormat::float32;
    std::uint64_t sample_size = 0;
    bool interleaved = false;
    std::uint64_t data_size = 0;
    /// Position of the data block in the file when it is attached without compression (10.3,
    /// 10.6), so that its rows can be read where they lie; empty otherwise.
    std::optional<std::uint64_t> attachment_position;
    bool big_endian = false;
};

ImageLayout check_image(const XmlElement& image, const DataBlock& block) {
    ImageLayout layout;
    const std::string* geometry = image.attribute("geometry");
    if (geometry == nullptr) {
        throw FormatError("the image has no geometry attribute");
    }
    const auto dimensions = split(*geometry, ':');
    if (dimensions.size() != 3) {
        if (dimensions.size() > 3) {
            throw FormatError("images with " + std::to_string(dimensions.size() - 1) +
                              " dimensions are not supported (only 2)");
        }
        throw FormatError("invalid image geometry " + shown(*geometry));
    }
    std::array<std::uint64_t, 3> sizes{};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const auto value = parse_unsigned(dimensions[i]);
        if (!value || *value == 0) {
            throw FormatError("invalid image geometry " + shown(*geometry));
        }
        sizes[i] = *value;
    }

    const std::string* format_name = image.attribute("sampleFormat");
    if (format_name == nullptr) {
        throw FormatError("the image has no sampleFormat attribute");
    }
    const auto format = std::find_if(stored_formats.begin(), stored_formats.end(),
                                     [&](const StoredFormat& f) { return f.name == *format_name; });
    if (format == stored_formats.end()) {
        throw FormatError("unknown sample format " + shown(*format_name));
    }
    if (format->complex) {
        throw FormatError("complex samples (" + std::string(format->name) + ") are not supported");
    }

    const std::string* colour_space = image.attribute("colorSpace");
    if (colour_space != nullptr && *colour_space != "Gray" && *colour_space != "RGB") {
        if (*colour_space == "CIELab") {
            throw FormatError("the CIE L*a*b* colour space is not supported");
        }
        throw FormatError("unknown colour space " + shown(*colour_space));
    }
    if (colour_space != nullptr && *colour_space == "RGB" && sizes[2] < 3) {
        throw FormatError("an RGB image needs at least three channels");
    }

    const std::string* storage = image.attribute("pixelStorage");
    if (storage != nullptr && *storage != "Planar" && *storage != "Normal") {
        throw FormatError("unknown pixel storage " + shown(*storage));
    }

    const std::string* byte_order = image.attribute("byteOrder");
    if (byte_order != nullptr && *byte_order != "little" && *byte_order != "big") {
        throw FormatError("unknown byte order " + shown(*byte_order));
    }

    const std::uint64_t needed = checked_multiply(
        checked_multiply(checked_multiply(sizes[0], sizes[1]), sizes[2]), format->size);
    if (needed != block.size) {
        throw FormatError("the image data block holds " + std::to_string(block.size) +
                          " bytes, but the geometry " + *geometry + " in " +
                          std::string(format->name) + " needs " + std::to_string(needed));
    }
    layout.width = to_size(sizes[0]);
    layout.height = to_size(sizes[1]);
    layout.channels = to_size(sizes[2]);
    layout.sample_format = format->format;
    layout.sample_size = format->size;
    layout.interleaved = storage != nullptr && *storage == "Normal";
    layout.data_size = block.size;
    layout.big_endian = byte_order != nullptr && *byte_order == "big";
    if (block.place == BlockPlace::attachment && !block.compression) {
        layout.attachment_position = block.position;
    }
    return layout;
}

// --- Display function -------------------------------------------------------------------------

// The attributes of a DisplayFunction element (11.9.1) with the members they set.
struct DisplayAttribute {
    std::string_view name;
    double DisplayFunctionChannel::*member;
};

constexpr std::array<DisplayAttribute, 5> display_attributes{{
    {"m", &DisplayFunctionChannel::midtones},
    {"s", &DisplayFunctionChannel::shadows},
    {"h", &DisplayFunctionChannel::highlights},
    {"l", &DisplayFunctionChannel::low},
    {"r", &DisplayFunctionChannel::high},
}};

// The display function of a DisplayFunction element: each of the attributes m, s, h, l and r
// holds four numbers separated by colons, for red (or grey), green, blue and lightness; name is
// optional. Nothing if a mandatory attribute is missing, does not hold four numbers, or a value
// lies outside its range.
std::optional<DisplayFunction> parse_display_function(const XmlElement& element) {
    DisplayFunction function;
    for (const DisplayAttribute& attribute : display_attributes) {
        const std::string* text = element.attribute(attribute.name);
        if (text == nullptr) {
            return std::nullopt;
        }
        const auto values = split(*text, ':');
        if (values.size() != function.channels.size()) {
            return std::nullopt;
        }
        for (std::size_t c = 0; c < values.size(); ++c) {
            const auto value = parse_real(trim(values[c]));
            if (!value) {
                return std::nullopt;
            }
            function.channels[c].*attribute.member = *value;
        }
    }
    if (!function.valid()) {
        return std::nullopt;
    }
    if (const std::string* name = element.attribute("name")) {
        function.name = *name;
    }
    return function;
}

// The display function of the image (11.9): its first DisplayFunction child element, or a
// DisplayFunction child of the root element that the image names with a Reference child
// element by its uid. A display function that does not follow the specification is left out
// and the image is read without it, as with other optional metadata that cannot be used: the
// pixels do not depend on it, and an element a reader cannot use leaves the rest of the file
// readable (section 7).
std::optional<DisplayFunction> image_display_function(const std::vector<XmlElement>& elements,
                                                      const XmlElement& image) {
    const XmlElement& root = elements.front();
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        if (element.name == "DisplayFunction") {
            return parse_display_function(element);
        }
        const std::string* reference = element.attribute("ref");
        if (element.name != "Reference" || reference == nullptr) {
            continue;
        }
        for (const std::size_t candidate : root.children) {
            const XmlElement& target = elements[candidate];
            const std::string* uid = target.attribute("uid");
            if (target.name == "DisplayFunction" && uid != nullptr && *uid == *reference) {
                return parse_display_function(target);
            }
        }
    }
    return std::nullopt;
}

// The pattern of the image's ColorFilterArray element (11.5) when it declares one of 2 x 2
// elements, such as "RGGB"; empty otherwise.
std::string image_cfa_pattern(const std::vector<XmlElement>& elements, const XmlElement& image) {
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        if (element.name != "ColorFilterArray") {
            continue;
        }
        const std::string* pattern = element.attribute("pattern");
        const std::string* width = element.attribute("width");
        const std::string* height = element.attribute("height");
        if (pattern != nullptr && width != nullptr && height != nullptr && trim(*width) == "2" &&
            trim(*height) == "2" && pattern->size() == 4) {
            return *pattern;
        }
        return {};
    }
    return {};
}

// A FITSKeyword element of an image (11.6) as its attributes hold it, an attribute that is not
// there as an empty text.
struct StoredKeyword {
    std::string name;
    std::string value;
    std::string comment;
};

std::string text_of(const XmlElement& element, std::string_view name) {
    const std::string* value = element.attribute(name);
    return value == nullptr ? std::string() : *value;
}

std::vector<StoredKeyword> image_keywords(const std::vector<XmlElement>& elements,
                                          const XmlElement& image) {
    std::vector<StoredKeyword> keywords;
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        if (element.name == "FITSKeyword") {
            keywords.push_back(
                {text_of(element, "name"), text_of(element, "value"), text_of(element, "comment")});
        }
    }
    return keywords;
}

// The properties of an image (11.1) as its header gives them: the value attribute, or the
// character data of a String; a value held in a data block is not read.
std::vector<FileProperty> image_properties(const std::vector<XmlElement>& elements,
                                           const XmlElement& image) {
    std::vector<FileProperty> properties;
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        if (element.name != "Property") {
            continue;
        }
        FileProperty property{
            text_of(element, "id"), text_of(element, "type"), {}, text_of(element, "comment")};
        if (const std::string* value = element.attribute("value")) {
            property.value = *value;
        } else if (element.attribute("location") == nullptr && element.text) {
            property.value = *element.text;
        }
        properties.push_back(std::move(property));
    }
    return properties;
}

// The value of the property id of an image as the header writes it, if it is an exposure time
// (exposure_seconds: a finite number at or above 0).
std::optional<std::string> exposure_property(const std::vector<XmlElement>& elements,
                                             const XmlElement& image, std::string_view id) {
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        const std::string* name = element.attribute("id");
        const std::string* value = element.attribute("value");
        if (!value && !element.attribute("location") && element.text &&
            text_of(element, "type") == "String") {
            value = &*element.text;
        }
        if (element.name != "Property" || name == nullptr || value == nullptr || *name != id) {
            continue;
        }
        if (exposure_seconds(*value)) {
            return std::string(trim(*value));
        }
    }
    return std::nullopt;
}

HeaderValue keyword_value(std::string_view text);

// Use the same numeric rule as for the header the reader returns, including quoted numbers.
std::optional<double> stored_number(const StoredKeyword& keyword) {
    ImageMetadata one;
    one.keywords.push_back({std::string(trim(keyword.name)), keyword_value(keyword.value), ""});
    return numeric_keyword(one, one.keywords.front().name);
}

// Whether an image is an integration of several frames: NCOMBINE above 1 where the header gives
// it as a number, else an imageType attribute that names an integrated frame (11.5, table 12:
// MasterBias, MasterDark, MasterFlat, MasterLight).
bool is_integration(const XmlElement& image, const std::vector<StoredKeyword>& keywords) {
    for (const StoredKeyword& keyword : keywords) {
        if (to_upper_ascii(std::string(trim(keyword.name))) == "NCOMBINE") {
            if (const auto frames = stored_number(keyword)) {
                return *frames > 1.0;
            }
        }
    }
    const std::string* type = image.attribute("imageType");
    return type != nullptr && type->starts_with("Master");
}

// The exposure time of an image that a property names and no keyword gives, as a keyword, which
// is where the frames' settings are read from (frames/acquisition.h): masters written by other
// programs carry a property and no keyword. XISF 1.0 (11.5.3.4) defines Instrument:ExposureTime
// as the total effective exposure time; Instrument:FrameExposureTime, which the specification does
// not define, is what other programs write into masters for the exposure of one of their frames
// (their total goes into a property of their own). So:
// - Instrument:FrameExposureTime gives the exposure of one frame, of a single frame and of an
//   integration alike, and wins where both are given: as DIT where the header has a TEXPTIME (a
//   total, beside which EXPTIME and EXPOSURE are the total as well, as an integration writes
//   them: acquisition_settings) and no DIT, else as EXPTIME where no keyword gives the exposure;
// - Instrument:ExposureTime alone gives EXPTIME for a single frame, whose total is its exposure,
//   and TEXPTIME for an integration (is_integration), whose total it is: an integration with a
//   total and no exposure of one frame has none (acquisition_settings);
// each with the comment "from the property " and the property's name, which is how Preprocessing
// tells it from a keyword of the file. Nothing when a keyword gives the exposure already (EXPTIME
// or EXPOSURE, or DIT beside a TEXPTIME, as a usable number: one that is empty, a text or not
// finite gives nothing and hides nothing, as numeric_keyword reads it), for TEXPTIME also when
// the header has one, or no property holds an exposure time (exposure_seconds).
std::optional<StoredKeyword> exposure_keyword(const std::vector<XmlElement>& elements,
                                              const XmlElement& image,
                                              const std::vector<StoredKeyword>& keywords) {
    bool exposure_given = false;
    bool frame_given = false;
    bool total_given = false;
    for (const StoredKeyword& keyword : keywords) {
        const std::string name = to_upper_ascii(std::string(trim(keyword.name)));
        if (!stored_number(keyword)) {
            continue;
        }
        exposure_given = exposure_given || name == "EXPTIME" || name == "EXPOSURE";
        frame_given = frame_given || name == "DIT";
        total_given = total_given || name == "TEXPTIME";
    }
    auto frame = exposure_property(elements, image, "Instrument:FrameExposureTime");
    if (frame && total_given) {
        if (frame_given) {
            return std::nullopt;
        }
        return StoredKeyword{"DIT", std::move(*frame),
                             "from the property Instrument:FrameExposureTime"};
    }
    if (exposure_given) {
        return std::nullopt;
    }
    if (frame) {
        return StoredKeyword{"EXPTIME", std::move(*frame),
                             "from the property Instrument:FrameExposureTime"};
    }
    auto total = exposure_property(elements, image, "Instrument:ExposureTime");
    if (!total) {
        return std::nullopt;
    }
    if (!is_integration(image, keywords)) {
        return StoredKeyword{"EXPTIME", std::move(*total),
                             "from the property Instrument:ExposureTime"};
    }
    if (total_given) {
        return std::nullopt;
    }
    return StoredKeyword{"TEXPTIME", std::move(*total),
                         "from the property Instrument:ExposureTime"};
}

// The header of a unit with its data blocks checked.
struct CheckedUnit {
    XisfHeader header;
    /// Per element: its data block, if it has a location that check_data_block found readable.
    std::vector<std::optional<DataBlock>> blocks;
    /// Per element with an unsupported data block: why (UnsupportedBlock); empty otherwise.
    std::vector<std::string> unavailable;
    /// The Image children of the root element, in file order.
    std::vector<std::size_t> images;
};

// Reads the header of the file and checks every data block and property it declares (see the
// top of this file). Throws FormatError for anything malformed; unsupported data blocks are
// noted in CheckedUnit::unavailable.
CheckedUnit check_unit(InputFile& file) {
    CheckedUnit unit;
    unit.header = read_xisf_header(file);
    const std::vector<XmlElement>& elements = unit.header.elements;
    unit.blocks.resize(elements.size());
    unit.unavailable.resize(elements.size());
    for (std::size_t i = 0; i < elements.size(); ++i) {
        if (elements[i].attribute("location") == nullptr) {
            continue;
        }
        try {
            unit.blocks[i] = check_data_block(unit.header, i);
        } catch (const UnsupportedBlock& unsupported) {
            unit.unavailable[i] = unsupported.what();
        }
    }
    for (std::size_t i = 0; i < elements.size(); ++i) {
        if (elements[i].name == "Property" && unit.unavailable[i].empty()) {
            check_property(elements[i], unit.blocks[i] ? unit.blocks[i]->size : 0);
        }
    }
    for (const std::size_t child : elements.front().children) {
        if (elements[child].name == "Image") {
            unit.images.push_back(child);
        }
    }
    if (unit.images.empty()) {
        throw FormatError("the file contains no image");
    }
    return unit;
}

// One image of a unit, checked.
struct CheckedImage {
    std::size_t index = 0;
    std::size_t count = 0;
    std::string id;
    ImageLayout layout;
    DataBlock pixels;
    std::optional<DisplayFunction> display_function;
    std::string cfa_pattern;
    /// The FITS keywords of the image, read from the header.
    std::vector<StoredKeyword> keywords;
    /// The exposure time as a keyword where only a property names it (exposure_keyword).
    std::optional<StoredKeyword> exposure;
    std::vector<FileProperty> properties;
    /// The data block of its ICC profile; none without one, or with one that is unavailable.
    std::optional<DataBlock> icc_profile;
    std::optional<DataBlock> weights;
    /// The bounds attribute (11.5) as two numbers, lower below upper; nothing without one or
    /// with one that cannot be read.
    std::optional<std::pair<double, double>> bounds;
    /// What the file holds beside the image and its metadata.
    std::vector<LeftOut> left_out;
};

// The bounds attribute of an image (11.5): "lower:upper", two numbers with lower below upper.
std::optional<std::pair<double, double>> image_bounds(const XmlElement& image) {
    const std::string* bounds = image.attribute("bounds");
    if (bounds == nullptr) {
        return std::nullopt;
    }
    const auto parts = split(*bounds, ':');
    if (parts.size() != 2) {
        return std::nullopt;
    }
    const auto lower = parse_real(trim(parts[0]));
    const auto upper = parse_real(trim(parts[1]));
    if (!lower || !upper || !(*lower < *upper) || !std::isfinite(*upper - *lower)) {
        return std::nullopt;
    }
    return std::pair{*lower, *upper};
}

// What the unit holds that neither the image nor its metadata carry (ImageFileInfo::left_out).
// weight is the property the weights were read from, if any.
std::vector<LeftOut> left_out_of(const CheckedUnit& unit, const XmlElement& image,
                                 const CheckedImage& checked, std::optional<std::size_t> weight) {
    const std::vector<XmlElement>& elements = unit.header.elements;
    std::size_t properties = 0;
    std::size_t previews = 0;
    bool resolution = false;
    for (const std::size_t child : image.children) {
        const XmlElement& element = elements[child];
        if (element.name == "Property") {
            // The exposure keyword names the property it was read from (exposure_keyword).
            const bool read =
                child == weight ||
                (checked.exposure &&
                 checked.exposure->comment == "from the property " + text_of(element, "id"));
            properties += read ? 0 : 1;
        } else if (element.name == "Thumbnail") {
            ++previews;
        } else if (element.name == "Resolution") {
            resolution = true;
        }
    }
    const std::string orientation(trim(text_of(image, "orientation")));
    const bool project = find_project_element(unit.header).has_value();
    std::vector<LeftOut> parts;
    const auto add = [&parts](LeftOutKind kind, std::size_t count) {
        if (count > 0) {
            parts.push_back({kind, count});
        }
    };
    add(LeftOutKind::images, unit.images.size() - 1);
    add(LeftOutKind::layers, project ? 1 : 0);
    add(LeftOutKind::previews, previews);
    add(LeftOutKind::properties, properties);
    // Starbench names the composite of a project itself.
    add(LeftOutKind::id, checked.id.empty() || project ? 0 : 1);
    add(LeftOutKind::resolution, resolution ? 1 : 0);
    add(LeftOutKind::orientation, orientation.empty() || orientation == "0" ? 0 : 1);
    add(LeftOutKind::bounds,
        checked.bounds.value_or(std::pair{0.0, 1.0}) == std::pair{0.0, 1.0} ? 0 : 1);
    return parts;
}

std::string image_count_text(std::size_t count) {
    return count == 1 ? "1 image" : std::to_string(count) + " images";
}

// The image at index of the unit. Throws FormatError if there is no such image or it cannot be
// read (its message says why).
CheckedImage check_image_at(const CheckedUnit& unit, std::size_t index) {
    if (index >= unit.images.size()) {
        throw FormatError("the file holds " + image_count_text(unit.images.size()) +
                          "; there is no image " + std::to_string(index));
    }
    const std::vector<XmlElement>& elements = unit.header.elements;
    const std::size_t element = unit.images[index];
    const XmlElement& image = elements[element];
    if (!unit.unavailable[element].empty()) {
        throw FormatError(unit.unavailable[element]);
    }
    if (!unit.blocks[element]) {
        throw FormatError("the image has no data block");
    }
    CheckedImage checked;
    checked.index = index;
    checked.count = unit.images.size();
    checked.id = text_of(image, "id");
    checked.pixels = *unit.blocks[element];
    checked.layout = check_image(image, checked.pixels);
    checked.display_function = image_display_function(elements, image);
    checked.cfa_pattern = image_cfa_pattern(elements, image);
    checked.keywords = image_keywords(elements, image);
    checked.exposure = exposure_keyword(elements, image, checked.keywords);
    checked.properties = image_properties(elements, image);
    checked.bounds = image_bounds(image);
    bool found_profile = false;
    std::optional<std::size_t> weight;
    for (const std::size_t child : image.children) {
        const auto& property = elements[child];
        if (property.name == "Property" && text_of(property, "id") == "PCL:ImageWeight" &&
            unit.blocks[child] && checked.layout.channels <= 100) {
            const auto type = text_of(property, "type");
            const auto order = text_of(property, "byteOrder");
            const std::size_t bytes =
                type == "F32Vector" ? 4U : (type == "F64Vector" || type == "Vector" ? 8U : 0U);
            const auto& block = *unit.blocks[child];
            if (bytes && block.size == bytes * checked.layout.channels &&
                block.stored_size <= 65536 &&
                text_of(property, "length") == std::to_string(checked.layout.channels) &&
                (order.empty() || order == "little" || order == "big")) {
                checked.weights = block;
                weight = child;
            }
        }
        if (elements[child].name == "ICCProfile" && !found_profile) {
            found_profile = true;
            // The first one counts; an unavailable one leaves the image without a profile.
            checked.icc_profile = unit.blocks[child];
        }
    }
    checked.left_out = left_out_of(unit, image, checked, weight);
    return checked;
}

// --- Reading ----------------------------------------------------------------------------------

// FITS keywords as XISF stores them (11.6): the value attribute holds the text of a FITS value
// field without comment; COMMENT and HISTORY have an empty value and their text in the comment.
HeaderValue keyword_value(std::string_view text) {
    const std::string_view value = trim(text);
    if (value.empty()) {
        return std::monostate{};
    }
    if (value.front() == '\'') {
        return parse_value_field(value).value;
    }
    if (value == "T") {
        return true;
    }
    if (value == "F") {
        return false;
    }
    if (const auto integer = parse_integer(value)) {
        return *integer;
    }
    if (const auto real = parse_real(value)) {
        return *real;
    }
    return std::string(value);
}

// The keywords as an image holds them: the structural keywords left out, commentary text from
// the comment or else the value.
std::vector<HeaderKeyword> metadata_keywords(const std::vector<StoredKeyword>& stored) {
    std::vector<HeaderKeyword> keywords;
    for (const StoredKeyword& keyword : stored) {
        const std::string name(trim(keyword.name));
        if (is_structural_name(to_upper_ascii(name))) {
            continue;
        }
        if (is_commentary_name(name)) {
            keywords.push_back(
                {name, std::monostate{},
                 keyword.comment.empty() ? std::string(trim(keyword.value)) : keyword.comment});
        } else {
            keywords.push_back({name, keyword_value(keyword.value), keyword.comment});
        }
    }
    return keywords;
}

// The metadata of a checked image; the ICC profile is read from the file when with_profile.
ImageMetadata metadata_of(InputFile& file, const CheckedUnit& unit, const CheckedImage& checked,
                          bool with_profile) {
    ImageMetadata metadata;
    metadata.keywords = metadata_keywords(checked.keywords);
    if (checked.exposure) {
        for (HeaderKeyword& keyword : metadata_keywords({*checked.exposure})) {
            metadata.keywords.push_back(std::move(keyword));
        }
    }
    if (with_profile && checked.weights) {
        const auto& block = *checked.weights;
        const auto data = read_data_block(file, unit.header, block);
        const bool big = text_of(unit.header.elements[block.element], "byteOrder") == "big";
        const std::size_t bytes = data.size() / checked.layout.channels;
        std::vector<double> weights;
        for (std::size_t offset = 0; offset < data.size(); offset += bytes) {
            std::uint64_t bits = 0;
            for (std::size_t k = 0; k < bytes; ++k) {
                bits = (bits << 8) |
                       std::to_integer<unsigned>(data[offset + (big ? k : bytes - 1 - k)]);
            }
            const double weight = bytes == 4
                                      ? std::bit_cast<float>(static_cast<std::uint32_t>(bits))
                                      : std::bit_cast<double>(bits);
            if (!std::isfinite(weight) || weight < 0) {
                break;
            }
            weights.push_back(weight);
        }
        if (weights.size() == checked.layout.channels) {
            set_image_weights(metadata, weights);
        }
    }
    if (with_profile && checked.icc_profile) {
        metadata.icc_profile = read_data_block(file, unit.header, *checked.icc_profile);
    }
    metadata.display_function = checked.display_function;
    return metadata;
}

// When the unit was written: the value of the property XISF:CreationTime of the Metadata
// element of the root (XISF 1.0, 11.2), as the file gives it; empty without the property.
std::string creation_time(const XisfHeader& header) {
    const std::vector<XmlElement>& elements = header.elements;
    if (elements.empty()) {
        return {};
    }
    for (const std::size_t child : elements.front().children) {
        if (elements[child].name != "Metadata") {
            continue;
        }
        for (const std::size_t item : elements[child].children) {
            const XmlElement& property = elements[item];
            if (property.name != "Property" || text_of(property, "id") != "XISF:CreationTime") {
                continue;
            }
            // A TimePoint has its value in the attribute; a String, as some writers give it, in
            // the element's text.
            if (const std::string* value = property.attribute("value")) {
                return std::string(trim(*value));
            }
            return property.text ? std::string(trim(*property.text)) : std::string();
        }
    }
    return {};
}

ImageFileInfo info_of(const CheckedUnit& unit, const CheckedImage& checked,
                      ImageMetadata metadata) {
    ImageFileInfo info;
    info.format = FileFormat::xisf;
    info.width = checked.layout.width;
    info.height = checked.layout.height;
    info.channels = checked.layout.channels;
    info.sample_format = checked.layout.sample_format;
    info.xisf_compressed = checked.pixels.compression.has_value();
    info.xisf_checksums = checked.pixels.checksum.has_value();
    info.metadata = std::move(metadata);
    info.row_order = RowOrder::top_down;
    info.cfa_pattern = checked.cfa_pattern;
    info.image_index = checked.index;
    info.image_count = checked.count;
    info.image_id = checked.id;
    info.properties = checked.properties;
    info.project = find_project_element(unit.header).has_value();
    info.written = creation_time(unit.header);
    info.left_out = checked.left_out;
    return info;
}

template <typename Stored> Stored load_sample(const std::byte* bytes) noexcept {
    Stored value{};
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

// The value of a stored sample: integers divided by their full range, also 64-bit ones by
// 2^64 - 1 (see docs/architecture.md, section "Images"), floating point as stored. Whole images
// and ranges of rows are converted by these functions alike.
float sample_value(std::uint8_t value) noexcept { return normalize<std::uint8_t>(value); }
float sample_value(std::uint16_t value) noexcept { return normalize<std::uint16_t>(value); }
float sample_value(std::uint32_t value) noexcept { return normalize<std::uint32_t>(value); }
float sample_value(std::uint64_t value) noexcept {
    return static_cast<float>(static_cast<double>(value) / 18446744073709551615.0);
}
float sample_value(float value) noexcept { return value; }
float sample_value(double value) noexcept { return static_cast<float>(value); }

// A sample as stored in the file, in the file's byte order (10.4).
template <typename Stored> Stored load_ordered(const std::byte* bytes, bool big_endian) noexcept {
    std::array<std::byte, sizeof(Stored)> ordered{};
    std::memcpy(ordered.data(), bytes, sizeof(Stored));
    if (big_endian != (std::endian::native == std::endian::big)) {
        std::reverse(ordered.begin(), ordered.end());
    }
    return load_sample<Stored>(ordered.data());
}

// Converts count samples that follow each other with the given distance in samples, stored as
// Stored in the file's byte order, into target.
template <typename Stored>
void convert_stored(const std::byte* data, std::size_t step, bool big_endian,
                    std::span<float> target) {
    for (std::size_t i = 0; i < target.size(); ++i) {
        target[i] =
            sample_value(load_ordered<Stored>(data + i * step * sizeof(Stored), big_endian));
    }
}

void convert_stored(SampleFormat format, const std::byte* data, std::size_t step, bool big_endian,
                    std::span<float> target) {
    switch (format) {
    case SampleFormat::uint8:
        convert_stored<std::uint8_t>(data, step, big_endian, target);
        break;
    case SampleFormat::uint16:
        convert_stored<std::uint16_t>(data, step, big_endian, target);
        break;
    case SampleFormat::uint32:
        convert_stored<std::uint32_t>(data, step, big_endian, target);
        break;
    case SampleFormat::uint64:
        convert_stored<std::uint64_t>(data, step, big_endian, target);
        break;
    case SampleFormat::float32:
        convert_stored<float>(data, step, big_endian, target);
        break;
    case SampleFormat::float64:
        convert_stored<double>(data, step, big_endian, target);
        break;
    default:
        throw FormatError("unsupported sample format");
    }
}

// The floating-point samples of an image that cannot be what the file declares
// (ImplausibleSamples), counted block by block as the blocks are read, while their samples are
// still in the cache, each at the precision the file stores it: Float32 samples as they are read,
// Float64 samples before they are narrowed (count_stored), so that one just beyond the threshold
// counts although the image's float could not tell it from the threshold. Infinite samples count
// whatever the thresholds, which may lie beyond the largest finite number (a sample cannot exceed
// them then).
class SampleTally {
  public:
    // What one thread counted.
    struct Counts {
        std::size_t implausible = 0;
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -std::numeric_limits<double>::infinity();
    };

    // For an image with the bounds lower to upper.
    SampleTally(double lower, double upper)
        : lower_(lower), upper_(upper), below_(lower - implausible_sample_widths * (upper - lower)),
          above_(upper + implausible_sample_widths * (upper - lower)),
          float_below_(lowest_float_at_or_above(below_)),
          float_above_(highest_float_at_or_below(above_)) {}

    // Counts the rows begin to end of every channel of samples, which holds the channels of an
    // image of layout one after the other, as Float32 samples. Safe to call from several threads
    // at once.
    void count(std::span<const float> samples, const ImageLayout& layout, std::size_t begin,
               std::size_t end) {
        std::size_t implausible = 0;
        // A float lies below below_ exactly where it lies below float_below_, the lowest float
        // at or above it, and above above_ exactly where above float_above_.
        const float below = float_below_;
        const float above = float_above_;
        const float infinity = std::numeric_limits<float>::infinity();
        float lowest = infinity;
        float highest = -infinity;
        for (std::size_t channel = 0; channel < layout.channels; ++channel) {
            const std::span<const float> rows = samples.subspan(
                (channel * layout.height + begin) * layout.width, (end - begin) * layout.width);
            // Without branches, so that the compiler can take several samples at once: a sample
            // without a value is neither below nor above, nor infinite, nor lower or higher than
            // another.
            for (const float sample : rows) {
                implausible += static_cast<std::size_t>((sample < below) | (sample > above) |
                                                        (std::abs(sample) == infinity));
                lowest = sample < lowest ? sample : lowest;
                highest = sample > highest ? sample : highest;
            }
        }
        add(Counts{implausible, lowest, highest});
    }

    // Counts count Float64 samples as the file stores them, in its byte order, step samples
    // apart from data on, into counts.
    void count_stored(const std::byte* data, std::size_t step, bool big_endian, std::size_t count,
                      Counts& counts) const {
        const double below = below_;
        const double above = above_;
        const double infinity = std::numeric_limits<double>::infinity();
        std::size_t implausible = 0;
        double lowest = counts.lowest;
        double highest = counts.highest;
        for (std::size_t i = 0; i < count; ++i) {
            const auto sample = load_ordered<double>(data + i * step * sizeof(double), big_endian);
            implausible += static_cast<std::size_t>((sample < below) | (sample > above) |
                                                    (std::abs(sample) == infinity));
            lowest = sample < lowest ? sample : lowest;
            highest = sample > highest ? sample : highest;
        }
        counts.implausible += implausible;
        counts.lowest = lowest;
        counts.highest = highest;
    }

    // Adds what a thread counted. Safe to call from several threads at once.
    void add(const Counts& counts) {
        const std::lock_guard lock(mutex_);
        implausible_ += counts.implausible;
        lowest_ = std::min(lowest_, counts.lowest);
        highest_ = std::max(highest_, counts.highest);
    }

    // What was counted in an image of total samples; nothing where no sample counts.
    [[nodiscard]] std::optional<ImplausibleSamples> result(std::size_t total) const {
        if (implausible_ == 0) {
            return std::nullopt;
        }
        return ImplausibleSamples{implausible_, total, lowest_, highest_, lower_, upper_};
    }

  private:
    // The highest float at or below value (minus infinity below the lowest finite float).
    static float highest_float_at_or_below(double value) {
        constexpr auto largest = static_cast<double>(std::numeric_limits<float>::max());
        if (value >= largest) {
            return std::isinf(value) ? std::numeric_limits<float>::infinity()
                                     : std::numeric_limits<float>::max();
        }
        if (value < -largest) {
            return -std::numeric_limits<float>::infinity();
        }
        auto narrowed = static_cast<float>(value);
        if (static_cast<double>(narrowed) > value) {
            narrowed = std::nextafter(narrowed, -std::numeric_limits<float>::infinity());
        }
        return narrowed;
    }

    // The lowest float at or above value (infinity above the highest finite float).
    static float lowest_float_at_or_above(double value) {
        return -highest_float_at_or_below(-value);
    }

    double lower_;
    double upper_;
    double below_;
    double above_;
    float float_below_;
    float float_above_;
    std::mutex mutex_;
    std::size_t implausible_ = 0;
    double lowest_ = std::numeric_limits<double>::infinity();
    double highest_ = -std::numeric_limits<double>::infinity();
};

// Samples converted per read in convert_rows.
constexpr std::size_t chunk_samples = std::size_t{1} << 20;

// Converts rows of a block that rows reads: rows(first file row, row count, bytes) reads that
// many rows of the file's storage (rows of one channel for planar data, of all channels for
// interleaved data; for planar data the file row of channel c, row r is c * height + r) into the
// bytes. out holds the channels one after the other, each of plane_rows rows; the rows read go to
// the rows from target_row on of each channel. Planar data hold the channels one after the other,
// each row by row; normal (interleaved) data hold the channels of each pixel together, pixel by
// pixel and row by row (11.5, pixelStorage). Images are stored top row first. Samples that lie in
// the storage as the image holds them (32-bit floating point in the byte order of this computer,
// one channel after the other) are read straight into out; others pass through a buffer of
// chunk_samples samples and are converted. Where tally is given and the samples are Float64,
// they are counted in it as stored, before they are narrowed.
template <typename ReadRows>
void convert_rows(const ImageLayout& layout, std::size_t first_row, std::size_t row_count,
                  std::span<float> out, std::size_t plane_rows, std::size_t target_row,
                  const ReadRows& rows, SampleTally* tally = nullptr) {
    const std::size_t width = layout.width;
    const std::size_t height = layout.height;
    const std::size_t channels = layout.channels;
    const auto sample_size = static_cast<std::size_t>(layout.sample_size);
    // With one channel the two ways of storing are the same.
    const bool interleaved = layout.interleaved && channels > 1;
    // Samples of one row in the file: of one channel (planar) or of all (interleaved).
    const std::size_t row_samples = interleaved ? width * channels : width;
    const std::size_t row_bytes = row_samples * sample_size;
    const std::size_t planes = interleaved ? 1 : channels;
    const bool as_held = layout.sample_format == SampleFormat::float32 && !interleaved &&
                         layout.big_endian == (std::endian::native == std::endian::big);
    if (as_held) {
        for (std::size_t plane = 0; plane < planes; ++plane) {
            const std::uint64_t row = static_cast<std::uint64_t>(plane) * height + first_row;
            const auto target =
                out.subspan((plane * plane_rows + target_row) * width, row_count * width);
            rows(row, row_count, std::as_writable_bytes(target));
        }
        return;
    }
    const std::size_t rows_per_chunk = std::max<std::size_t>(1, chunk_samples / row_samples);
    std::vector<std::byte> buffer(std::min(row_count, rows_per_chunk) * row_bytes);
    SampleTally* const stored_tally =
        layout.sample_format == SampleFormat::float64 ? tally : nullptr;
    SampleTally::Counts counts;
    for (std::size_t plane = 0; plane < planes; ++plane) {
        for (std::size_t done = 0; done < row_count;) {
            const std::size_t count = std::min(rows_per_chunk, row_count - done);
            const std::uint64_t row = static_cast<std::uint64_t>(plane) * height + first_row + done;
            const auto bytes = std::span<std::byte>(buffer).first(count * row_bytes);
            rows(row, count, bytes);
            for (std::size_t r = 0; r < count; ++r) {
                const std::byte* source = bytes.data() + r * row_bytes;
                for (std::size_t c = interleaved ? 0 : plane;
                     c < (interleaved ? channels : plane + 1); ++c) {
                    const auto target =
                        out.subspan((c * plane_rows + target_row + done + r) * width, width);
                    const std::size_t step = interleaved ? channels : 1;
                    const std::size_t first = interleaved ? c : 0;
                    convert_stored(layout.sample_format, source + first * sample_size, step,
                                   layout.big_endian, target);
                    if (stored_tally != nullptr) {
                        stored_tally->count_stored(source + first * sample_size, step,
                                                   layout.big_endian, width, counts);
                    }
                }
            }
            done += count;
        }
    }
    if (stored_tally != nullptr) {
        stored_tally->add(counts);
    }
}

// Reads the rows [first_row, first_row + row_count) of an attached data block without
// compression from where they lie in the file (see convert_rows for out).
void read_attached_rows(InputFile& file, const ImageLayout& layout, std::size_t first_row,
                        std::size_t row_count, std::span<float> out, std::size_t plane_rows,
                        std::size_t target_row, SampleTally* tally = nullptr) {
    const std::uint64_t position = *layout.attachment_position;
    const std::uint64_t row_bytes =
        static_cast<std::uint64_t>(layout.interleaved && layout.channels > 1
                                       ? layout.width * layout.channels
                                       : layout.width) *
        layout.sample_size;
    convert_rows(
        layout, first_row, row_count, out, plane_rows, target_row,
        [&](std::uint64_t row, std::size_t /*count*/, std::span<std::byte> bytes) {
            file.read_at(position + row * row_bytes, bytes);
        },
        tally);
}

// Row access (RowAccess) to an attached data block without compression.
class XisfRows final : public RowAccess {
  public:
    XisfRows(std::filesystem::path path, std::uint64_t file_size, const ImageLayout& layout)
        : path_(std::move(path)), file_size_(file_size), layout_(layout) {}

    void read(std::size_t first_row, std::size_t row_count, std::span<float> out) const override {
        InputFile file(path_);
        if (file.size() != file_size_) {
            throw FormatError("the file changed since it was opened");
        }
        read_attached_rows(file, layout_, first_row, row_count, out, row_count, 0);
    }

  private:
    std::filesystem::path path_;
    std::uint64_t file_size_;
    ImageLayout layout_;
};

// What one thread reads or converts at a time when a whole image is loaded, in bytes of the
// file.
constexpr std::uint64_t load_block_bytes = std::uint64_t{4} << 20;

std::size_t rows_per_load_block(const ImageLayout& layout) {
    const std::uint64_t row_bytes =
        static_cast<std::uint64_t>(layout.width) * layout.channels * layout.sample_size;
    return static_cast<std::size_t>(std::max<std::uint64_t>(1, load_block_bytes / row_bytes));
}

// The image of an attached data block without compression, read from where the block lies in
// the file by several threads at once, each through a file handle of its own. The samples go
// straight into the image, or through small buffers where they must be converted, so that no
// second copy of the data is held.
// Where tally is given, the samples are counted in it as they are read.
Image read_attached(const std::filesystem::path& path, std::uint64_t file_size,
                    const ImageLayout& layout, SampleTally* tally,
                    const ExecutionContext& progress) {
    Image image = Image::uninitialized(layout.width, layout.height, layout.channels);
    ExecutionContext context = progress;
    context.thread_limit = reading_threads();
    const std::span<float> samples = image.samples();
    parallel_for(layout.height, rows_per_load_block(layout), context,
                 [&](std::size_t begin, std::size_t end) {
                     InputFile file(path);
                     if (file.size() != file_size) {
                         throw FormatError("the file changed while it was being read");
                     }
                     read_attached_rows(file, layout, begin, end - begin, samples, layout.height,
                                        begin, tally);
                     if (tally != nullptr && layout.sample_format == SampleFormat::float32) {
                         tally->count(samples, layout, begin, end);
                     }
                 });
    return image;
}

// The image of a decoded data block (read_data_block), converted by several threads at once.
// Peak memory: the decoded bytes plus the image.
Image convert_decoded(std::span<const std::byte> data, const ImageLayout& layout,
                      SampleTally* tally, const ExecutionContext& progress) {
    Image image = Image::uninitialized(layout.width, layout.height, layout.channels);
    const bool interleaved = layout.interleaved && layout.channels > 1;
    const std::size_t row_bytes = (interleaved ? layout.width * layout.channels : layout.width) *
                                  static_cast<std::size_t>(layout.sample_size);
    ExecutionContext context = progress;
    context.thread_limit = reading_threads();
    const std::span<float> samples = image.samples();
    parallel_for(layout.height, rows_per_load_block(layout), context,
                 [&](std::size_t begin, std::size_t end) {
                     convert_rows(
                         layout, begin, end - begin, samples, layout.height, begin,
                         [&](std::uint64_t row, std::size_t count, std::span<std::byte> bytes) {
                             std::memcpy(bytes.data(), data.data() + to_size(row) * row_bytes,
                                         count * row_bytes);
                         },
                         tally);
                     if (tally != nullptr && layout.sample_format == SampleFormat::float32) {
                         tally->count(samples, layout, begin, end);
                     }
                 });
    return image;
}

// --- Writing ----------------------------------------------------------------------------------

std::optional<LibXISF::FITSKeyword> fits_keyword(const HeaderKeyword& keyword) {
    if (trim(keyword.name).empty()) {
        return LibXISF::FITSKeyword{"", "", sanitize_text(keyword.comment)};
    }
    const auto name = valid_name(keyword.name);
    if (!name || is_structural_name(*name)) {
        return std::nullopt; // invalid or reserved for the writer: skipped, as in FITS
    }
    if (is_commentary_name(*name)) {
        const auto* text = std::get_if<std::string>(&keyword.value);
        return LibXISF::FITSKeyword{
            *name, "",
            sanitize_text(keyword.comment.empty() && text != nullptr ? *text : keyword.comment)};
    }
    const std::string value = std::visit(
        [](const auto& v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return "";
            } else if constexpr (std::is_same_v<T, bool>) {
                return v ? "T" : "F";
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return std::to_string(v);
            } else if constexpr (std::is_same_v<T, double>) {
                // Infinity and NaN have no representation in a header: undefined value.
                return std::isfinite(v) ? format_real(v) : "";
            } else {
                return quoted_string(v);
            }
        },
        keyword.value);
    return LibXISF::FITSKeyword{*name, value, sanitize_text(keyword.comment)};
}

/// Converts the samples for the file, counting in limited those the integers limit.
template <typename Stored>
void encode_integers(std::span<const float> source, std::byte* target, SampleRangeCount& limited) {
    for (std::size_t i = 0; i < source.size(); ++i) {
        const Stored value = quantize_counted<Stored>(source[i], limited);
        std::memcpy(target + i * sizeof(Stored), &value, sizeof(Stored));
    }
}

// A short inline vector, in little endian byte order even on a big endian host.
std::string weight_element(const Image& image, bool checksum) {
    const auto weights = image_weights(image.metadata(), image.channels(), false);
    if (weights.empty()) {
        return {};
    }
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    std::string stored;
    unsigned bits = 0;
    unsigned count = 0;
    for (double weight : weights) {
        auto word = std::bit_cast<std::uint64_t>(weight);
        for (unsigned i = 0; i < 8; ++i) {
            bits = (bits << 8) | static_cast<unsigned>(word & 255U);
            stored += static_cast<char>(word & 255U);
            word >>= 8;
            count += 8;
            while (count >= 6) {
                count -= 6;
                encoded += alphabet[(bits >> count) & 63U];
            }
        }
    }
    if (count) {
        encoded += alphabet[(bits << (6 - count)) & 63U];
    }
    while (encoded.size() % 4) {
        encoded += '=';
    }
    return R"(<Property id="PCL:ImageWeight" type="F64Vector" length=")" +
           std::to_string(weights.size()) + R"(" location="inline:base64")" +
           (checksum ? checksum_attribute(sha256_hex(stored)) : "") + '>' + encoded + "</Property>";
}

// The DisplayFunction element of a display function (11.9), with each value in its shortest
// text that reads back as the same double, so that a written function is read back exactly.
std::string display_function_element(const DisplayFunction& function) {
    std::string element = "<DisplayFunction";
    for (const DisplayAttribute& attribute : display_attributes) {
        element += ' ';
        element += attribute.name;
        element += "=\"";
        for (std::size_t c = 0; c < function.channels.size(); ++c) {
            if (c != 0) {
                element += ':';
            }
            element += shortest_real_text(function.channels[c].*attribute.member);
        }
        element += '"';
    }
    if (!function.name.empty()) {
        element += " name=\"" + xml_escaped(function.name) + '"';
    }
    return element + "/>";
}

// Where the start tag of the first Image element of an XML header ends (the position after its
// '>'), and whether the element is empty ("/>"). Comments and processing instructions are
// skipped; the header is libXISF's output, which the reader checks again after writing.
std::pair<std::size_t, bool> image_start_tag_end(std::string_view xml) {
    std::size_t pos = 0;
    while ((pos = xml.find('<', pos)) != std::string_view::npos) {
        const std::string_view rest = xml.substr(pos);
        if (rest.starts_with("<!--")) {
            pos = xml.find("-->", pos);
        } else if (rest.starts_with("<?")) {
            pos = xml.find("?>", pos);
        } else if (rest.starts_with("<Image") && rest.size() > 6 &&
                   (rest[6] == ' ' || rest[6] == '>' || rest[6] == '/')) {
            char quote = '\0';
            for (std::size_t i = pos + 6; i < xml.size(); ++i) {
                if (quote != '\0') {
                    quote = xml[i] == quote ? '\0' : quote;
                } else if (xml[i] == '"' || xml[i] == '\'') {
                    quote = xml[i];
                } else if (xml[i] == '>') {
                    return {i + 1, xml[i - 1] == '/'};
                }
            }
            break;
        } else {
            ++pos;
            continue;
        }
        if (pos == std::string_view::npos) {
            break;
        }
    }
    throw FormatError("libXISF wrote a header without an Image element");
}

// The XML text with every attached block's position (location="attachment:<position>:<size>",
// 10.3) moved by shift bytes.
std::string with_attachments_moved(std::string_view xml, std::uint64_t shift) {
    std::string moved;
    std::size_t pos = 0;
    while (true) {
        const auto found = xml.find("location=", pos);
        if (found == std::string_view::npos) {
            moved += xml.substr(pos);
            return moved;
        }
        const std::size_t value = found + 10; // after the opening quote
        const std::string_view prefix = "attachment:";
        if (value >= xml.size()) {
            moved += xml.substr(pos);
            return moved;
        }
        if (xml.substr(value, prefix.size()) != prefix) {
            moved += xml.substr(pos, value - pos);
            pos = value;
            continue;
        }
        const std::size_t digits = value + prefix.size();
        const auto end = xml.find(':', digits);
        const auto position = end == std::string_view::npos
                                  ? std::nullopt
                                  : parse_unsigned(xml.substr(digits, end - digits));
        if (!position) {
            throw FormatError("libXISF wrote an attachment location that cannot be read");
        }
        moved += xml.substr(pos, digits - pos);
        moved += std::to_string(checked_add(*position, shift));
        pos = end;
    }
}

/// What is added to the header libXISF writes; empty for nothing.
struct HeaderAdditions {
    /// Elements that become the first children of the image.
    std::string elements;
    /// The checksum attributes of the image and of its ICC profile (checksum_attribute).
    std::string image_checksum;
    std::string profile_checksum;

    [[nodiscard]] bool empty() const noexcept {
        return elements.empty() && image_checksum.empty() && profile_checksum.empty();
    }
};

// The XML header (as libXISF wrote it; it may end in padding after the XML) with the additions,
// and every attached block moved by as many bytes as the header grows. The positions are part of
// the header, so the growth is found by repeating until it is stable: it only grows with the
// shift, and only by whole digits.
std::string header_with_additions(std::string_view header, const HeaderAdditions& additions) {
    std::string xml(header.substr(0, header.find('\0')));
    const std::string_view padding = header.substr(xml.size());
    const auto [tag_end, empty] = image_start_tag_end(xml);
    if (!additions.profile_checksum.empty()) {
        // libXISF escapes "<" in texts and values, so this is the element.
        constexpr std::string_view profile = "<ICCProfile";
        const auto found = xml.find(profile, tag_end);
        if (found == std::string::npos) {
            throw FormatError("libXISF wrote a header without the ICC profile");
        }
        xml.insert(found + profile.size(), additions.profile_checksum);
    }
    const std::string start = xml.substr(0, tag_end - (empty ? 2 : 1)) + additions.image_checksum;
    const std::string rest = xml.substr(tag_end);
    std::uint64_t shift = additions.elements.size();
    while (true) {
        std::string text;
        if (empty) {
            // "<Image .../>" becomes "<Image ...>elements</Image>".
            text = start + '>' + additions.elements + "</Image>" + rest;
        } else {
            text = start + '>' + additions.elements + rest;
        }
        text = with_attachments_moved(text, shift);
        text += padding;
        const std::uint64_t grown = text.size() - header.size();
        if (grown == shift) {
            return text;
        }
        shift = grown;
    }
}

// Passes libXISF's output on to a file in chunks, optionally adding to its header
// (header_with_additions): the preamble and the header are held until they are complete, then
// written changed, and everything after them goes straight to the file. With a checksum of the
// image, the bytes of its block are hashed as they pass; finish puts the digest in place of the
// one the header was given (unknown_digest). libXISF writes a file
// front to back; asking for the position is answered, any other seek fails, and so does the
// save then.
class XisfOutput final : public std::streambuf {
  public:
    XisfOutput(std::ostream& target, HeaderAdditions additions, std::size_t pixel_bytes,
               const ExecutionContext& context)
        : target_(target), additions_(std::move(additions)), pixel_bytes_(pixel_bytes),
          context_(context), passing_(additions_.empty()) {}

    // Whether the whole header came and was written.
    [[nodiscard]] bool complete() const noexcept { return passing_; }

    // Writes the checksum of the image, if one was asked for, once everything else is written.
    void finish() {
        if (additions_.image_checksum.empty()) {
            return;
        }
        if (block_left_ != 0) {
            throw FormatError("libXISF wrote fewer samples than its header says");
        }
        target_.seekp(static_cast<std::streamoff>(checksum_position_), std::ios::beg);
        target_ << checksum_attribute(digest_.hex_digest());
    }

  protected:
    int_type overflow(int_type c) override {
        if (traits_type::eq_int_type(c, traits_type::eof())) {
            return traits_type::not_eof(c);
        }
        const char character = traits_type::to_char_type(c);
        return put(&character, 1) ? c : traits_type::eof();
    }

    std::streamsize xsputn(const char* text, std::streamsize count) override {
        return put(text, static_cast<std::size_t>(count)) ? count : 0;
    }

    pos_type seekoff(off_type offset, std::ios_base::seekdir direction,
                     std::ios_base::openmode which) override {
        if (offset == 0 && direction == std::ios_base::cur && (which & std::ios_base::out) != 0) {
            return pos_type(static_cast<off_type>(received_));
        }
        return pos_type(off_type(-1));
    }

    pos_type seekpos(pos_type /*position*/, std::ios_base::openmode /*which*/) override {
        return pos_type(off_type(-1));
    }

    int sync() override { return target_.flush() ? 0 : -1; }

  private:
    bool put(const char* text, std::size_t count) {
        received_ += count;
        if (passing_) {
            // The library can hand us the entire image in one write. Count its uncompressed
            // bytes, allowing for the small header and padding in the stream.
            constexpr std::size_t chunk = std::size_t{4} << 20U;
            while (count != 0) {
                const auto size = std::min(count, chunk);
                if (!target_.write(text, static_cast<std::streamsize>(size))) {
                    return false;
                }
                hash({text, size});
                count -= size;
                text += size;
                written_ += size;
                context_.report_progress(static_cast<double>(std::min(written_, pixel_bytes_)) /
                                         static_cast<double>(pixel_bytes_));
            }
            return true;
        }
        head_.append(text, count);
        if (head_.size() < xisf_preamble_size) {
            return true;
        }
        std::uint64_t header_size = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            header_size |= static_cast<std::uint64_t>(static_cast<unsigned char>(head_[8 + i]))
                           << (8U * i);
        }
        if (head_.size() < xisf_preamble_size + header_size) {
            return true;
        }
        std::string header;
        try {
            header = header_with_additions(
                std::string_view(head_).substr(xisf_preamble_size, header_size), additions_);
            if (!additions_.image_checksum.empty()) {
                find_image_block(header);
            }
        } catch (const FormatError&) {
            return false;
        }
        if (header.size() > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        std::string preamble = head_.substr(0, xisf_preamble_size);
        for (std::size_t i = 0; i < 4; ++i) {
            preamble[8 + i] = static_cast<char>((header.size() >> (8U * i)) & 0xFFU);
        }
        passing_ = true;
        target_ << preamble << header;
        target_.write(
            head_.data() + xisf_preamble_size + header_size,
            static_cast<std::streamsize>(head_.size() - xisf_preamble_size - header_size));
        hash(std::string_view(head_).substr(xisf_preamble_size + header_size));
        head_.clear();
        return static_cast<bool>(target_);
    }

    // Where the changed header has the checksum of the image, and how far its block lies behind
    // the header.
    void find_image_block(std::string_view header) {
        const auto tag_end = image_start_tag_end(header).first;
        constexpr std::string_view location = " location=\"attachment:";
        const auto found = header.substr(0, tag_end).rfind(location);
        const auto checksum = header.substr(0, tag_end).rfind(additions_.image_checksum);
        if (found == std::string_view::npos || checksum == std::string_view::npos) {
            throw FormatError("libXISF wrote an image without an attached block");
        }
        const std::string_view value = header.substr(found + location.size());
        const auto parts = split(value.substr(0, value.find('"')), ':');
        const auto position = parts.size() == 2 ? parse_unsigned(parts[0]) : std::nullopt;
        const auto size = parts.size() == 2 ? parse_unsigned(parts[1]) : std::nullopt;
        const std::uint64_t header_end = xisf_preamble_size + header.size();
        if (!position || !size || *position < header_end) {
            throw FormatError("libXISF wrote an attachment location that cannot be read");
        }
        checksum_position_ = xisf_preamble_size + checksum;
        gap_left_ = *position - header_end;
        block_left_ = *size;
    }

    // Takes the bytes of the image's block among those written behind the header.
    void hash(std::string_view bytes) {
        const auto skipped = std::min<std::uint64_t>(gap_left_, bytes.size());
        gap_left_ -= skipped;
        bytes.remove_prefix(static_cast<std::size_t>(skipped));
        bytes = bytes.substr(
            0, static_cast<std::size_t>(std::min<std::uint64_t>(block_left_, bytes.size())));
        block_left_ -= bytes.size();
        digest_.add(bytes);
    }

    std::ostream& target_;
    HeaderAdditions additions_;
    std::string head_;
    std::uint64_t received_ = 0;
    std::size_t written_ = 0;
    std::size_t pixel_bytes_;
    const ExecutionContext& context_;
    bool passing_;
    Sha256 digest_;
    std::uint64_t checksum_position_ = 0;
    /// The bytes still to come before the image's block and of it.
    std::uint64_t gap_left_ = 0;
    std::uint64_t block_left_ = 0;
};
} // namespace

// --- Format functions -------------------------------------------------------------------------

ImageFileInfo inspect_xisf(const std::filesystem::path& path, std::size_t image) {
    InputFile file(path);
    const CheckedUnit unit = check_unit(file);
    const CheckedImage checked = check_image_at(unit, image);
    return info_of(unit, checked, metadata_of(file, unit, checked, true));
}

// The header alone: no data block is read, the ICC profile neither.
ImageFileInfo inspect_xisf_header(const std::filesystem::path& path, std::size_t image) {
    InputFile file(path);
    const CheckedUnit unit = check_unit(file);
    const CheckedImage checked = check_image_at(unit, image);
    return info_of(unit, checked, metadata_of(file, unit, checked, false));
}

std::vector<FileImage> list_xisf(const std::filesystem::path& path) {
    InputFile file(path);
    const CheckedUnit unit = check_unit(file);
    std::vector<FileImage> images;
    for (std::size_t index = 0; index < unit.images.size(); ++index) {
        FileImage entry;
        entry.index = index;
        entry.id = text_of(unit.header.elements[unit.images[index]], "id");
        try {
            const CheckedImage checked = check_image_at(unit, index);
            entry.width = checked.layout.width;
            entry.height = checked.layout.height;
            entry.channels = checked.layout.channels;
            entry.sample_format = checked.layout.sample_format;
        } catch (const FormatError& error) {
            entry.problem = error.what();
        }
        images.push_back(std::move(entry));
    }
    return images;
}

// XISF images are stored top row first (the pixel origin is the top left corner), so the row
// order option, which concerns FITS files without ROWORDER, does not apply.
// Floating-point samples are counted against the bounds as they are read (SampleTally); without
// bounds that can be read, against 0 to 1, as readers commonly take such samples.
Image read_xisf(const std::filesystem::path& path, const LoadOptions& options,
                std::optional<ImplausibleSamples>& implausible, const ExecutionContext& context) {
    InputFile file(path);
    const CheckedUnit unit = check_unit(file);
    const CheckedImage checked = check_image_at(unit, options.image);
    // A checksum of an attached block is a pass over the file of its own before the samples.
    const bool verified = checked.layout.attachment_position && checked.pixels.checksum;
    if (checked.layout.attachment_position) {
        verify_attached_block(file, checked.pixels, context.part(0.0, verified ? 0.4 : 0.0));
    }
    const ExecutionContext reading = context.part(verified ? 0.4 : 0.0, 1.0);
    const ImageLayout& layout = checked.layout;
    std::optional<SampleTally> tally;
    if (layout.sample_format == SampleFormat::float32 ||
        layout.sample_format == SampleFormat::float64) {
        const auto [lower, upper] = checked.bounds.value_or(std::pair{0.0, 1.0});
        tally.emplace(lower, upper);
    }
    SampleTally* const counting = tally ? &*tally : nullptr;
    Image image =
        layout.attachment_position
            ? read_attached(path, unit.header.file_size, layout, counting, reading)
            : convert_decoded(read_data_block(file, unit.header, checked.pixels,
                                              EqualSubblocks::tried, reading.part(0.0, 0.8)),
                              layout, counting, reading.part(0.8, 1.0));
    image.metadata() = metadata_of(file, unit, checked, true);
    if (tally) {
        implausible = tally->result(image.samples().size());
    }
    return image;
}

std::vector<std::string_view> xisf_compressions() {
    return {codec_name(Codec::zlib), codec_name(Codec::lz4), codec_name(Codec::lz4hc),
            codec_name(Codec::zstd)};
}

std::unique_ptr<RowAccess> open_xisf_rows(const std::filesystem::path& path,
                                          const LoadOptions& options) {
    InputFile file(path);
    const CheckedUnit unit = check_unit(file);
    const CheckedImage checked = check_image_at(unit, options.image);
    if (!checked.layout.attachment_position) {
        return nullptr;
    }
    // The whole block once, before any row of it is handed out.
    verify_attached_block(file, checked.pixels);
    return std::make_unique<XisfRows>(path, unit.header.file_size, checked.layout);
}

ImageMetadata snapshot_metadata(const XisfHeader& header, const XmlElement& image) {
    ImageMetadata metadata;
    metadata.keywords = metadata_keywords(image_keywords(header.elements, image));
    metadata.display_function = image_display_function(header.elements, image);
    return metadata;
}

std::string xisf_metadata_elements(const ImageMetadata& metadata) {
    std::string elements;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (const auto converted = fits_keyword(keyword)) {
            elements += "<FITSKeyword name=\"" + xml_escaped(converted->name) + "\" value=\"" +
                        xml_escaped(converted->value) + "\" comment=\"" +
                        xml_escaped(converted->comment) + "\"/>";
        }
    }
    if (const auto& function = metadata.display_function) {
        if (!function->valid()) {
            throw FormatError("the display function cannot be written: a parameter lies "
                              "outside its range");
        }
        elements += display_function_element(*function);
    }
    return elements;
}

// The image type of the file (XISF 1.0, 11.5.4) from the keyword IMAGETYP, so that a master
// says in both places what it is; a light where the keyword is missing or names nothing known.
LibXISF::Image::Type image_type_of(const ImageMetadata& metadata) {
    std::string text;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        const auto* value = std::get_if<std::string>(&keyword.value);
        if (value != nullptr && to_upper_ascii(std::string(trim(keyword.name))) == "IMAGETYP") {
            text = to_upper_ascii(*value);
        }
    }
    const auto names = [&](std::string_view word) { return text.find(word) != std::string::npos; };
    const bool master = names("MASTER");
    if (names("LIGHT") || names("SCIENCE")) {
        // "Dark-subtracted Light" is a light.
        return LibXISF::Image::Light;
    }
    if (names("DEFECT")) {
        return LibXISF::Image::DefectMap;
    }
    if (names("BIAS") || names("OFFSET")) {
        return master ? LibXISF::Image::MasterBias : LibXISF::Image::Bias;
    }
    if (names("DARK")) {
        return master ? LibXISF::Image::MasterDark : LibXISF::Image::Dark;
    }
    if (names("FLAT")) {
        return master ? LibXISF::Image::MasterFlat : LibXISF::Image::Flat;
    }
    return LibXISF::Image::Light;
}

SampleRangeCount write_xisf(const Image& image, const std::filesystem::path& path,
                            const SaveOptions& options, const ExecutionContext& context) {
    LibXISF::Image::SampleFormat format = LibXISF::Image::Float32;
    switch (options.sample_format) {
    case SampleFormat::uint8:
        format = LibXISF::Image::UInt8;
        break;
    case SampleFormat::uint16:
        format = LibXISF::Image::UInt16;
        break;
    case SampleFormat::uint32:
        format = LibXISF::Image::UInt32;
        break;
    case SampleFormat::float32:
        format = LibXISF::Image::Float32;
        break;
    default:
        throw FormatError("XISF files cannot be written with samples as " +
                          std::string(sample_format_name(options.sample_format)));
    }
    const auto colour_space = image.channels() >= 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray;

    const auto& display_function = image.metadata().display_function;
    if (display_function && !display_function->valid()) {
        throw FormatError("the display function cannot be written: a parameter lies outside its "
                          "range");
    }

    LibXISF::XISFWriter writer;
    SampleRangeCount limited;
    call_library("cannot write the XISF file", [&] {
        // The writer shares uncompressed samples. Compression also needs a shuffled copy
        // and the output buffer while writeImage runs.
        LibXISF::Image out(image.width(), image.height(), image.channels(), format, colour_space,
                           LibXISF::Image::Planar);
        const auto samples = image.samples();
        const std::size_t sample_size = LibXISF::Image::sampleFormatSize(format);
        auto* target = static_cast<std::byte*>(out.imageData());
        if (target == nullptr || out.imageDataSize() != samples.size() * sample_size) {
            throw FormatError("libXISF did not provide a buffer of the expected size");
        }
        for (std::size_t done = 0; done < samples.size();) {
            const auto part = samples.subspan(done, std::min(chunk_samples, samples.size() - done));
            auto* out_bytes = target + done * sample_size;
            switch (options.sample_format) {
            case SampleFormat::uint8:
                encode_integers<std::uint8_t>(part, out_bytes, limited);
                break;
            case SampleFormat::uint16:
                encode_integers<std::uint16_t>(part, out_bytes, limited);
                break;
            case SampleFormat::uint32:
                encode_integers<std::uint32_t>(part, out_bytes, limited);
                break;
            default:
                std::memcpy(out_bytes, part.data(), part.size_bytes());
                break;
            }
            done += part.size();
            context.report_progress(0.25 * static_cast<double>(done) /
                                    static_cast<double>(samples.size()));
        }
        for (const auto& keyword : image.metadata().keywords) {
            if (auto converted = fits_keyword(keyword)) {
                out.addFITSKeyword(*converted);
            }
        }
        out.setImageType(image_type_of(image.metadata()));
        const auto& icc = image.metadata().icc_profile;
        if (!icc.empty()) {
            out.setIccProfile(
                LibXISF::ByteArray(reinterpret_cast<const char*>(icc.data()), icc.size()));
        }
        if (options.compress_xisf) {
            // A system libXISF can be built without zstd. Its zlib codec is always available.
            using Block = LibXISF::DataBlock;
            out.setCompression(Block::CompressionCodecSupported(Block::ZSTD) ? Block::ZSTD
                                                                             : Block::Zlib);
            out.setByteshuffling(sample_size > 1);
        }
        writer.writeImage(out);
    });

    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file) {
        throw FormatError("cannot create the file");
    }
    const auto weights = weight_element(image, options.checksum_xisf);
    const auto& profile = image.metadata().icc_profile;
    if (display_function || !weights.empty() || context.progress || options.checksum_xisf) {
        // libXISF writes no display function and no checksums. Add them on the way to the file
        // when requested.
        const auto writing = context.part(0.25, 1.0);
        HeaderAdditions additions;
        additions.elements =
            weights + (display_function ? display_function_element(*display_function) : "");
        if (options.checksum_xisf) {
            additions.image_checksum = checksum_attribute(unknown_digest);
            if (!profile.empty()) {
                additions.profile_checksum = checksum_attribute(
                    sha256_hex({reinterpret_cast<const char*>(profile.data()), profile.size()}));
            }
        }
        XisfOutput output(file, std::move(additions),
                          image.sample_count() * LibXISF::Image::sampleFormatSize(format), writing);
        std::ostream through(&output);
        call_library("cannot write the XISF file", [&] { writer.save(through); });
        through.flush();
        if (!through || !output.complete()) {
            throw FormatError(
                file && options.checksum_xisf ? "the checksums could not be added to the header"
                : file && display_function ? "the display function could not be added to the header"
                                           : "error while writing the file (is the disk full?)");
        }
        output.finish();
    } else {
        call_library("cannot write the XISF file", [&] { writer.save(file); });
    }
    file.flush();
    if (!file) {
        throw FormatError("error while writing the file (is the disk full?)");
    }
    file.close();
    if (!file) {
        throw FormatError("error while finishing the file (is the disk full?)");
    }
    // The header was changed on its way: the reader's checks vouch for the result. (Control
    // characters of the name other than tab and line ends cannot be written; see xml_escaped.)
    if (display_function || options.checksum_xisf) {
        InputFile written_file(path);
        const auto checked = check_image_at(check_unit(written_file), 0);
        const auto& written = checked.display_function;
        if (display_function && (!written || written->channels != display_function->channels)) {
            throw FormatError("the display function was not written as given");
        }
        const auto& icc = checked.icc_profile;
        if (options.checksum_xisf &&
            (!checked.pixels.checksum || (!profile.empty() && (!icc || !icc->checksum)))) {
            throw FormatError("the checksums were not written as given");
        }
    }
    return limited;
}

} // namespace starbench::detail
