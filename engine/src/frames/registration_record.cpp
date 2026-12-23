// SPDX-License-Identifier: GPL-3.0-or-later

// The registration record (starbench/registration_record.h): JSON (RFC 8259) in the format of
// docs/formats/registration-record.md, written with the shortest decimal text of every number that
// reads back as the same double (std::to_chars), independently of the locale.

#include <starbench/registration_record.h>

#include "external/json.h"
#include "frames/acquisition.h"
#include "io/format.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr std::string_view record_format_name = "starbench-registration";
/// The version written: 1 unless a frame has channels aligned each by itself, which version 2
/// adds, so that a program that reads only version 1 refuses such a record instead of drizzling
/// its channels with the frame's transformation.
constexpr int format_version = 2;
constexpr int format_version_without_channels = 1;

using detail::JsonValue;

std::string status_identifier(RegisteredFrame::Status status) {
    switch (status) {
    case RegisteredFrame::Status::registered:
        return "registered";
    case RegisteredFrame::Status::failed:
        return "failed";
    case RegisteredFrame::Status::rejected:
        return "rejected";
    case RegisteredFrame::Status::not_started:
        break;
    }
    return "not_started";
}

// --- Writing -------------------------------------------------------------------------------------

class Writer {
  public:
    void text(std::string_view value) {
        out_ += '"';
        for (const char c : value) {
            const auto byte = static_cast<unsigned char>(c);
            switch (c) {
            case '"':
                out_ += "\\\"";
                break;
            case '\\':
                out_ += "\\\\";
                break;
            case '\n':
                out_ += "\\n";
                break;
            case '\r':
                out_ += "\\r";
                break;
            case '\t':
                out_ += "\\t";
                break;
            default:
                if (byte < 0x20) {
                    constexpr std::string_view hex = "0123456789abcdef";
                    out_ += "\\u00";
                    out_ += hex[byte >> 4U];
                    out_ += hex[byte & 0xFU];
                } else {
                    out_ += c;
                }
            }
        }
        out_ += '"';
    }

    void number(double value) {
        if (!std::isfinite(value)) {
            out_ += "null";
            return;
        }
        std::array<char, 64> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
        out_.append(buffer.data(), result.ptr);
    }

    void count(std::size_t value) { out_ += std::to_string(value); }
    void boolean(bool value) { out_ += value ? "true" : "false"; }
    void raw(std::string_view value) { out_ += value; }

    void key(std::string_view name) {
        text(name);
        out_ += ": ";
    }

    void numbers(const double* values, std::size_t count) {
        out_ += '[';
        for (std::size_t i = 0; i < count; ++i) {
            if (i > 0) {
                out_ += ", ";
            }
            number(values[i]);
        }
        out_ += ']';
    }

    [[nodiscard]] std::string take() { return std::move(out_); }

  private:
    std::string out_;
};

void write_distortion(Writer& w, const DistortionModel& model, std::string_view indent) {
    const std::string inner = std::string(indent) + "  ";
    w.raw("{\n" + inner);
    w.key("centre");
    w.numbers(model.centre.data(), 2);
    w.raw(",\n" + inner);
    w.key("scale");
    w.number(model.scale);
    w.raw(",\n" + inner);
    w.key("bounds");
    w.numbers(model.bounds.data(), 4);
    w.raw(",\n" + inner);
    w.key("affine_x");
    w.numbers(model.affine_x.data(), 3);
    w.raw(",\n" + inner);
    w.key("affine_y");
    w.numbers(model.affine_y.data(), 3);
    w.raw(",\n" + inner);
    w.key("smoothing");
    w.number(model.smoothing);
    w.raw(",\n" + inner);
    w.key("largest");
    w.number(model.largest);
    w.raw(",\n" + inner);
    // Each node as [u, v, weight x, weight y].
    w.key("nodes");
    w.raw("[");
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        w.raw(i == 0 ? "\n" + inner + "  " : ",\n" + inner + "  ");
        const std::array<double, 4> node{model.nodes[i][0], model.nodes[i][1], model.weights[i][0],
                                         model.weights[i][1]};
        w.numbers(node.data(), 4);
    }
    w.raw(model.nodes.empty() ? "]" : "\n" + inner + "]");
    w.raw("\n" + std::string(indent) + "}");
}

void write_channels(Writer& w, const std::vector<ChannelAlignment>& channels) {
    w.raw("[");
    for (std::size_t c = 0; c < channels.size(); ++c) {
        const ChannelAlignment& channel = channels[c];
        w.raw(c == 0 ? "\n        {" : ",\n        {");
        w.key("fit");
        w.text(channel_fit_identifier(channel.fit));
        w.raw(", ");
        w.key("shift");
        const std::array<double, 2> shift{channel.shift_x, channel.shift_y};
        w.numbers(shift.data(), 2);
        w.raw(", ");
        w.key("scale");
        w.number(channel.scale);
        w.raw(",\n         ");
        w.key("shift_error");
        w.number(channel.shift_error);
        w.raw(", ");
        w.key("scale_error");
        w.number(channel.scale_error);
        w.raw(", ");
        w.key("stars");
        w.count(channel.stars);
        w.raw(", ");
        w.key("pairs");
        w.count(channel.pairs);
        w.raw(", ");
        w.key("rms_residual");
        w.number(channel.rms_residual);
        w.raw("}");
    }
    w.raw(channels.empty() ? "]" : "\n      ]");
}

/// The header keywords of an open reference: each as an object of its name, the kind of its
/// value (none, logical, integer, real, text), the value and the comment. An integer is written
/// as the text of its digits, which every reader of JSON keeps exactly, also beyond the range
/// in which a double holds every whole number.
void write_keywords(Writer& w, const std::vector<HeaderKeyword>& keywords) {
    w.raw("[");
    for (std::size_t i = 0; i < keywords.size(); ++i) {
        const HeaderKeyword& keyword = keywords[i];
        w.raw(i == 0 ? "\n      {" : ",\n      {");
        w.key("name");
        w.text(keyword.name);
        w.raw(", ");
        w.key("kind");
        std::visit(
            [&](const auto& value) {
                using Value = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<Value, std::monostate>) {
                    w.text("none");
                    w.raw(", ");
                    w.key("value");
                    w.raw("null");
                } else if constexpr (std::is_same_v<Value, bool>) {
                    w.text("logical");
                    w.raw(", ");
                    w.key("value");
                    w.boolean(value);
                } else if constexpr (std::is_same_v<Value, std::int64_t>) {
                    w.text("integer");
                    w.raw(", ");
                    w.key("value");
                    w.text(std::to_string(value));
                } else if constexpr (std::is_same_v<Value, double>) {
                    w.text("real");
                    w.raw(", ");
                    w.key("value");
                    w.number(value);
                } else {
                    w.text("text");
                    w.raw(", ");
                    w.key("value");
                    w.text(value);
                }
            },
            keyword.value);
        w.raw(", ");
        w.key("comment");
        w.text(keyword.comment);
        w.raw("}");
    }
    w.raw(keywords.empty() ? "]" : "\n    ]");
}

// --- Reading -------------------------------------------------------------------------------------

[[noreturn]] void refuse(const std::string& problem) {
    throw ProcessError("not a valid registration record: " + problem);
}

const JsonValue& member(const JsonValue& object, std::string_view name, std::string_view where) {
    const JsonValue* value = object.member(name);
    if (value == nullptr) {
        refuse(std::string(where) + " has no \"" + std::string(name) + "\"");
    }
    return *value;
}

double number_of(const JsonValue& value, std::string_view what) {
    if (std::holds_alternative<std::nullptr_t>(value.value())) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto number = value.number();
    if (!number) {
        refuse(std::string(what) + " is not a number");
    }
    return *number;
}

std::size_t count_of(const JsonValue& value, std::string_view what) {
    const double number = number_of(value, what);
    if (!(number >= 0.0 && number <= 9.0e15) || std::floor(number) != number) {
        refuse(std::string(what) + " is not a whole number of 0 or more");
    }
    return static_cast<std::size_t>(number);
}

std::string text_of(const JsonValue& value, std::string_view what) {
    const std::string* text = value.string();
    if (text == nullptr) {
        refuse(std::string(what) + " is not a text");
    }
    return *text;
}

std::filesystem::path path_of(const JsonValue& value, std::string_view what) {
    if (std::holds_alternative<std::nullptr_t>(value.value())) {
        return {};
    }
    const std::string text = text_of(value, what);
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

template <std::size_t n>
std::array<double, n> numbers_of(const JsonValue& value, std::string_view what) {
    const JsonValue::Array* array = value.array();
    if (array == nullptr || array->size() != n) {
        refuse(std::string(what) + " is not a list of " + std::to_string(n) + " numbers");
    }
    std::array<double, n> numbers{};
    for (std::size_t i = 0; i < n; ++i) {
        numbers[i] = number_of((*array)[i], what);
        if (!std::isfinite(numbers[i])) {
            refuse(std::string(what) + " holds a value that is not a finite number");
        }
    }
    return numbers;
}

std::shared_ptr<const DistortionModel> distortion_of(const JsonValue& value) {
    if (std::holds_alternative<std::nullptr_t>(value.value())) {
        return nullptr;
    }
    if (value.object() == nullptr) {
        refuse("a distortion is neither null nor an object");
    }
    auto model = std::make_shared<DistortionModel>();
    model->centre = numbers_of<2>(member(value, "centre", "a distortion"), "centre");
    model->scale = number_of(member(value, "scale", "a distortion"), "scale");
    if (!(model->scale > 0.0) || !std::isfinite(model->scale)) {
        refuse("the scale of a distortion is not a number above 0");
    }
    model->bounds = numbers_of<4>(member(value, "bounds", "a distortion"), "bounds");
    model->affine_x = numbers_of<3>(member(value, "affine_x", "a distortion"), "affine_x");
    model->affine_y = numbers_of<3>(member(value, "affine_y", "a distortion"), "affine_y");
    if (const JsonValue* smoothing = value.member("smoothing")) {
        model->smoothing = number_of(*smoothing, "smoothing");
    }
    if (const JsonValue* largest = value.member("largest")) {
        model->largest = number_of(*largest, "largest");
    }
    const JsonValue::Array* nodes = member(value, "nodes", "a distortion").array();
    if (nodes == nullptr) {
        refuse("the nodes of a distortion are not a list");
    }
    for (const JsonValue& node : *nodes) {
        const auto values = numbers_of<4>(node, "a node");
        model->nodes.push_back({values[0], values[1]});
        model->weights.push_back({values[2], values[3]});
    }
    return model;
}

std::vector<ChannelAlignment> channels_of(const JsonValue& value) {
    const JsonValue::Array* list = value.array();
    if (list == nullptr) {
        refuse("the channels of a frame are not a list");
    }
    std::vector<ChannelAlignment> channels;
    for (const JsonValue& entry : *list) {
        if (entry.object() == nullptr) {
            refuse("a channel is not an object");
        }
        ChannelAlignment channel;
        const std::string fit = text_of(member(entry, "fit", "a channel"), "fit");
        const auto found = channel_fit_from_identifier(fit);
        if (!found) {
            refuse("unknown fit of a channel \"" + fit + "\"");
        }
        channel.fit = *found;
        const auto shift = numbers_of<2>(member(entry, "shift", "a channel"), "shift");
        channel.shift_x = shift[0];
        channel.shift_y = shift[1];
        channel.scale = number_of(member(entry, "scale", "a channel"), "scale");
        if (!(channel.scale > 0.0) || !std::isfinite(channel.scale)) {
            refuse("the scale of a channel is not a number above 0");
        }
        if (const JsonValue* error = entry.member("shift_error")) {
            channel.shift_error = number_of(*error, "shift_error");
        }
        if (const JsonValue* error = entry.member("scale_error")) {
            channel.scale_error = number_of(*error, "scale_error");
        }
        if (const JsonValue* stars = entry.member("stars")) {
            channel.stars = count_of(*stars, "stars");
        }
        if (const JsonValue* pairs = entry.member("pairs")) {
            channel.pairs = count_of(*pairs, "pairs");
        }
        if (const JsonValue* rms = entry.member("rms_residual")) {
            channel.rms_residual = number_of(*rms, "rms_residual");
        }
        channels.push_back(channel);
    }
    return channels;
}

/// The value of an integer keyword: the text of its digits, as written, or a JSON number below
/// 2^53 in magnitude, as records of before were written. The reader takes a number as a double,
/// in which 2^53 + 1 becomes 2^53: from 2^53 on, the number read may not be the one written.
std::int64_t integer_of(const JsonValue& stored, const std::string& name) {
    const auto refused = [&name] {
        refuse("the value of the keyword " + name + " is not a whole number");
    };
    if (const std::string* text = stored.string()) {
        std::int64_t value = 0;
        const char* end = text->data() + text->size();
        const auto [stop, error] = std::from_chars(text->data(), end, value);
        if (text->empty() || error != std::errc() || stop != end) {
            refused();
        }
        return value;
    }
    const double number = number_of(stored, "the value of " + name);
    if (!(std::abs(number) < 9007199254740992.0) || std::floor(number) != number) {
        refused();
    }
    return static_cast<std::int64_t>(number);
}

std::vector<HeaderKeyword> keywords_of(const JsonValue& value) {
    const JsonValue::Array* list = value.array();
    if (list == nullptr) {
        refuse("the header of the reference is not a list");
    }
    std::vector<HeaderKeyword> keywords;
    for (const JsonValue& entry : *list) {
        if (entry.object() == nullptr) {
            refuse("a keyword of the reference is not an object");
        }
        HeaderKeyword keyword;
        keyword.name = text_of(member(entry, "name", "a keyword"), "the name of a keyword");
        const std::string kind = text_of(member(entry, "kind", "a keyword"), "kind");
        const JsonValue& stored = member(entry, "value", "a keyword");
        if (kind == "logical") {
            const std::optional<bool> logical = stored.boolean();
            if (!logical) {
                refuse("the value of the keyword " + keyword.name + " is not true or false");
            }
            keyword.value = *logical;
        } else if (kind == "integer") {
            keyword.value = integer_of(stored, keyword.name);
        } else if (kind == "real") {
            keyword.value = number_of(stored, "the value of " + keyword.name);
        } else if (kind == "text") {
            keyword.value = text_of(stored, "the value of " + keyword.name);
        } else if (kind != "none") {
            refuse("unknown kind of a keyword \"" + kind + "\"");
        }
        if (const JsonValue* comment = entry.member("comment");
            comment != nullptr && comment->string() != nullptr) {
            keyword.comment = *comment->string();
        }
        keywords.push_back(std::move(keyword));
    }
    return keywords;
}

RegisteredFrame::Status status_of(const std::string& text) {
    for (const auto status :
         {RegisteredFrame::Status::registered, RegisteredFrame::Status::failed,
          RegisteredFrame::Status::rejected, RegisteredFrame::Status::not_started}) {
        if (status_identifier(status) == text) {
            return status;
        }
    }
    refuse("unknown status \"" + text + "\"");
}

} // namespace

std::vector<FrameTransform> channel_transforms(const RecordedFrame& frame) {
    std::vector<FrameTransform> transforms;
    for (const ChannelAlignment& channel : frame.channels) {
        transforms.push_back(
            channel_transform(frame.transform, channel, frame.width, frame.height));
    }
    return transforms;
}

RegistrationRecord registration_record(const RegistrationReport& report) {
    RegistrationRecord record;
    record.reference = report.reference;
    record.reference_width = report.reference_width;
    record.reference_height = report.reference_height;
    for (const RegisteredFrame& frame : report.frames) {
        RecordedFrame entry;
        entry.input = frame.input;
        if (frame.status == RegisteredFrame::Status::registered) {
            entry.output = frame.output;
            entry.transform = frame.transform;
            entry.channels = frame.channels;
        }
        entry.status = frame.status;
        entry.error = frame.error;
        entry.is_reference = frame.is_reference;
        if (frame.measured) {
            entry.candidates = frame.stars.candidates;
            entry.width = frame.stars.width;
            entry.height = frame.stars.height;
            entry.median_fwhm = frame.stars.median_fwhm;
            entry.median_elongation = frame.stars.median_elongation;
        }
        entry.stars = frame.star_count;
        entry.pairs = frame.pairs;
        entry.rms_residual = frame.rms_residual;
        record.frames.push_back(std::move(entry));
    }
    return record;
}

std::string registration_record_text(const RegistrationRecord& record) {
    bool with_channels = false;
    for (const RecordedFrame& frame : record.frames) {
        with_channels = with_channels || (frame.status == RegisteredFrame::Status::registered &&
                                          !frame.channels.empty());
    }
    Writer w;
    w.raw("{\n  ");
    w.key("format");
    w.text(record_format_name);
    w.raw(",\n  ");
    w.key("version");
    w.count(with_channels ? format_version : format_version_without_channels);
    w.raw(",\n  ");
    w.key("coordinates");
    w.text("pixels; x to the right, y downwards, the centre of the top left pixel at (0.5, 0.5)");
    w.raw(",\n  ");
    w.key("reference");
    w.raw("{");
    w.key("path");
    if (record.reference.empty() && !record.reference_image.empty()) {
        w.raw("null");
    } else {
        w.text(detail::path_text(record.reference));
    }
    w.raw(", ");
    w.key("width");
    w.count(record.reference_width);
    w.raw(", ");
    w.key("height");
    w.count(record.reference_height);
    if (!record.reference_image.empty()) {
        w.raw(",\n    ");
        w.key("open_image");
        w.text(record.reference_image);
        w.raw(",\n    ");
        w.key("header");
        write_keywords(w, record.reference_keywords);
    }
    w.raw("},\n  ");
    w.key("frames");
    w.raw("[");
    for (std::size_t i = 0; i < record.frames.size(); ++i) {
        const RecordedFrame& frame = record.frames[i];
        const bool registered = frame.status == RegisteredFrame::Status::registered;
        w.raw(i == 0 ? "\n    {\n      " : ",\n    {\n      ");
        w.key("input");
        w.text(detail::path_text(frame.input));
        w.raw(",\n      ");
        w.key("output");
        if (frame.output.empty()) {
            w.raw("null");
        } else {
            w.text(detail::path_text(frame.output));
        }
        w.raw(",\n      ");
        w.key("status");
        w.text(status_identifier(frame.status));
        w.raw(",\n      ");
        w.key("error");
        if (frame.error.empty()) {
            w.raw("null");
        } else {
            w.text(frame.error);
        }
        w.raw(",\n      ");
        w.key("reference");
        w.boolean(frame.is_reference);
        w.raw(",\n      ");
        w.key("width");
        w.count(frame.width);
        w.raw(", ");
        w.key("height");
        w.count(frame.height);
        w.raw(",\n      ");
        w.key("stars");
        w.count(frame.stars);
        if (frame.candidates) {
            w.raw(", ");
            w.key("candidates");
            w.count(*frame.candidates);
        }
        w.raw(", ");
        w.key("median_fwhm");
        w.number(frame.median_fwhm);
        w.raw(", ");
        w.key("median_elongation");
        w.number(frame.median_elongation);
        if (registered) {
            w.raw(",\n      ");
            w.key("pairs");
            w.count(frame.pairs);
            w.raw(", ");
            w.key("rms_residual");
            w.number(frame.rms_residual);
            w.raw(",\n      ");
            w.key("model");
            w.text(transform_model_identifier(frame.transform.model));
            w.raw(",\n      ");
            w.key("matrix");
            w.numbers(frame.transform.matrix.data(), 9);
            w.raw(",\n      ");
            w.key("distortion");
            if (frame.transform.distortion) {
                write_distortion(w, *frame.transform.distortion, "      ");
            } else {
                w.raw("null");
            }
            if (!frame.channels.empty()) {
                w.raw(",\n      ");
                w.key("channels");
                write_channels(w, frame.channels);
            }
        }
        w.raw("\n    }");
    }
    w.raw(record.frames.empty() ? "]\n}\n" : "\n  ]\n}\n");
    return w.take();
}

void write_registration_record(const RegistrationRecord& record, const std::filesystem::path& path,
                               const BeforePublish& before_publish, bool replace) {
    const std::string text = registration_record_text(record);
    detail::save_through_temporary_file(
        path,
        [&](const std::filesystem::path& temporary) {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
            file.close();
            if (!file) {
                throw detail::FormatError("cannot write the registration record");
            }
            if (before_publish) {
                before_publish(temporary, path);
            }
        },
        replace);
}

RegistrationRecord parse_registration_record(std::string_view text) {
    const std::optional<JsonValue> parsed = detail::parse_json(text);
    if (!parsed || parsed->object() == nullptr) {
        refuse("the text is not a JSON object");
    }
    const JsonValue& root = *parsed;
    if (text_of(member(root, "format", "the record"), "format") != record_format_name) {
        refuse("its format is not \"" + std::string(record_format_name) + "\"");
    }
    const double version = number_of(member(root, "version", "the record"), "version");
    if (!(version >= 1.0) || std::floor(version) != version) {
        refuse("its version is not a whole number of 1 or more");
    }
    if (version > format_version) {
        throw ProcessError("the registration record is of version " + detail::number_text(version) +
                           ", newer than this program reads (" + std::to_string(format_version) +
                           ")");
    }
    RegistrationRecord record;
    const JsonValue& reference = member(root, "reference", "the record");
    record.reference = path_of(member(reference, "path", "the reference"), "the reference's path");
    record.reference_width = count_of(member(reference, "width", "the reference"), "width");
    record.reference_height = count_of(member(reference, "height", "the reference"), "height");
    if (const JsonValue* image = reference.member("open_image")) {
        record.reference_image = text_of(*image, "the reference's open image");
    }
    if (const JsonValue* header = reference.member("header")) {
        record.reference_keywords = keywords_of(*header);
    }
    const JsonValue::Array* frames = member(root, "frames", "the record").array();
    if (frames == nullptr) {
        refuse("its frames are not a list");
    }
    for (const JsonValue& value : *frames) {
        if (value.object() == nullptr) {
            refuse("a frame is not an object");
        }
        RecordedFrame frame;
        frame.input = path_of(member(value, "input", "a frame"), "input");
        if (const JsonValue* output = value.member("output")) {
            frame.output = path_of(*output, "output");
        }
        frame.status = status_of(text_of(member(value, "status", "a frame"), "status"));
        if (const JsonValue* error = value.member("error");
            error != nullptr && error->string() != nullptr) {
            frame.error = *error->string();
        }
        if (const JsonValue* is_reference = value.member("reference")) {
            frame.is_reference = is_reference->boolean().value_or(false);
        }
        if (const JsonValue* width = value.member("width")) {
            frame.width = count_of(*width, "width");
        }
        if (const JsonValue* height = value.member("height")) {
            frame.height = count_of(*height, "height");
        }
        if (const JsonValue* stars = value.member("stars")) {
            frame.stars = count_of(*stars, "stars");
        }
        if (const JsonValue* candidates = value.member("candidates")) {
            frame.candidates = count_of(*candidates, "candidates");
        }
        if (const JsonValue* fwhm = value.member("median_fwhm")) {
            frame.median_fwhm = number_of(*fwhm, "median_fwhm");
        }
        if (const JsonValue* elongation = value.member("median_elongation")) {
            frame.median_elongation = number_of(*elongation, "median_elongation");
        }
        if (frame.status == RegisteredFrame::Status::registered) {
            frame.pairs = count_of(member(value, "pairs", "a registered frame"), "pairs");
            frame.rms_residual =
                number_of(member(value, "rms_residual", "a registered frame"), "rms_residual");
            const std::string model =
                text_of(member(value, "model", "a registered frame"), "model");
            const auto found = transform_model_from_identifier(model);
            if (!found) {
                refuse("unknown model \"" + model + "\"");
            }
            frame.transform.model = *found;
            frame.transform.matrix =
                numbers_of<9>(member(value, "matrix", "a registered frame"), "matrix");
            if (const JsonValue* distortion = value.member("distortion")) {
                frame.transform.distortion = distortion_of(*distortion);
            }
            if (const JsonValue* channels = value.member("channels")) {
                frame.channels = channels_of(*channels);
            }
        }
        record.frames.push_back(std::move(frame));
    }
    return record;
}

RegistrationRecord read_registration_record(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw ImageIoError(path, "cannot open the file");
    }
    std::ostringstream text;
    text << file.rdbuf();
    if (file.bad()) {
        throw ImageIoError(path, "cannot read the file");
    }
    return parse_registration_record(text.str());
}

} // namespace starbench
