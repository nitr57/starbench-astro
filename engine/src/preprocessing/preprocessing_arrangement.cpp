// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_arrangement.h>

#include "external/json.h"
#include "preprocessing_journal_detail.h"
#include "preprocessing_json.h"
#include "text/number_text.h"

#include <starbench/preprocessing_journal.h>
#include <starbench/version.h>

#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

namespace starbench::preprocessing {

namespace {

using detail::JsonWriter;
using starbench::detail::JsonValue;
using starbench::detail::parse_json;

constexpr std::string_view arrangement_format = "starbench-preprocessing";
constexpr int arrangement_version = 2;

constexpr std::array<std::pair<Intermediates, std::string_view>, 3> intermediate_names{{
    {Intermediates::remove, "remove"},
    {Intermediates::keep_calibrated, "keep_calibrated"},
    {Intermediates::keep_all, "keep_all"},
}};

constexpr std::size_t mebibyte = std::size_t{1} << 20U;

std::string format_text(const std::optional<FileFormat>& format) {
    if (!format) {
        return "input";
    }
    return *format == FileFormat::xisf ? "xisf" : "fits";
}

/// A number from text in the C locale; none for other text.
std::optional<double> number_of(std::string_view text) {
    // parse_real, not std::from_chars: its floating-point overloads are missing from some
    // standard libraries (libc++).
    return starbench::detail::parse_real(text);
}

bool same_recognition(const RecognitionOptions& a, const RecognitionOptions& b) {
    return a.kind_from_path == b.kind_from_path && a.xisf_properties == b.xisf_properties &&
           a.path_values == b.path_values && a.path_before_header == b.path_before_header &&
           a.keywords == b.keywords;
}

bool same_grouping(const GroupingOptions& a, const GroupingOptions& b) {
    if (a.keep_apart.size() != b.keep_apart.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.keep_apart.size(); ++i) {
        if (a.keep_apart[i].keyword != b.keep_apart[i].keyword ||
            a.keep_apart[i].scope != b.keep_apart[i].scope) {
            return false;
        }
    }
    return tolerance_text(a.group_exposure) == tolerance_text(b.group_exposure) &&
           tolerance_text(a.stack_exposure) == tolerance_text(b.stack_exposure);
}

void write_values(JsonWriter& json, const ProcessSettings& settings, const ParameterSet& preset) {
    bool any = false;
    for (const ParameterDeclaration& parameter : settings.all.declaration().parameters) {
        if (settings.all.value(parameter.identifier) == preset.value(parameter.identifier)) {
            continue;
        }
        if (!any) {
            json.key("values");
            json.begin_object();
            any = true;
        }
        json.member(parameter.identifier, settings.all.to_text(parameter.identifier));
    }
    if (any) {
        json.end_object();
    }
}

void write_processes(JsonWriter& json, const Settings& settings) {
    const Settings preset = preset_settings(settings.preset);
    json.key("processes");
    json.begin_object();
    for (const ProcessSettings& process : settings.processes) {
        const ProcessSettings& wanted = preset.of(process.process);
        const bool values_differ = !(process.all == wanted.all);
        if (process.on == wanted.on && !values_differ && process.own.empty()) {
            continue;
        }
        json.key(process_identifier(process.process));
        json.begin_object();
        if (process.on != wanted.on) {
            json.member("on", process.on);
        }
        write_values(json, process, wanted.all);
        if (!process.own.empty()) {
            json.key("own");
            json.begin_array();
            for (const OwnSettings& own : process.own) {
                json.begin_object();
                json.member(scope_kind_identifier(own.scope.kind), own.scope.key);
                if (own.on) {
                    json.member("on", *own.on);
                }
                if (!own.values.empty()) {
                    json.key("values");
                    json.begin_object();
                    for (const auto& [parameter, value] : own.values) {
                        json.member(parameter, value);
                    }
                    json.end_object();
                }
                json.end_object();
            }
            json.end_array();
        }
        json.end_object();
    }
    json.end_object();
}

/// Reading: the members of an object, with remarks for what does not fit.
class Reader {
  public:
    explicit Reader(std::vector<std::string>* remarks) : remarks_(remarks) {}

    void remark(const std::string& text) const {
        if (remarks_ != nullptr) {
            remarks_->push_back(text);
        }
    }

    [[nodiscard]] static const std::string* text(const JsonValue& object, std::string_view name) {
        const JsonValue* member = object.member(name);
        return member != nullptr ? member->string() : nullptr;
    }

    [[nodiscard]] static std::optional<bool> flag(const JsonValue& object, std::string_view name) {
        const JsonValue* member = object.member(name);
        return member != nullptr ? member->boolean() : std::nullopt;
    }

    [[nodiscard]] static const JsonValue::Array* array(const JsonValue& object,
                                                       std::string_view name) {
        const JsonValue* member = object.member(name);
        return member != nullptr ? member->array() : nullptr;
    }

  private:
    std::vector<std::string>* remarks_;
};

/// A value of a parameter as text from JSON: a string, or a number or boolean written bare.
std::optional<std::string> value_text(const JsonValue& value) {
    if (const std::string* text = value.string()) {
        return *text;
    }
    if (const auto flag = value.boolean()) {
        return *flag ? std::string("true") : std::string("false");
    }
    if (const auto number = value.number()) {
        return detail::json_number(*number);
    }
    return std::nullopt;
}

void read_values(const JsonValue& values, ParameterSet& set, std::string_view where,
                 const Reader& reader) {
    const JsonValue::Object* members = values.object();
    if (members == nullptr) {
        return;
    }
    for (const auto& [name, value] : *members) {
        const auto text = value_text(value);
        try {
            if (!text) {
                throw ParameterError(name, "the value is no text");
            }
            set.set_from_text(name, *text);
        } catch (const ParameterError& error) {
            reader.remark(std::string(where) + ": " + name +
                          " was left at its default: " + error.problem());
        }
    }
}

void read_process(const JsonValue& entry, ProcessSettings& process, const Reader& reader) {
    const std::string where(process_identifier(process.process));
    if (const auto on = Reader::flag(entry, "on")) {
        process.on = *on;
    }
    if (const JsonValue* values = entry.member("values")) {
        read_values(*values, process.all, where, reader);
    }
    const JsonValue::Array* own = Reader::array(entry, "own");
    if (own == nullptr) {
        return;
    }
    for (const JsonValue& item : *own) {
        std::optional<Scope> scope;
        for (const ScopeKind kind :
             {ScopeKind::kind, ScopeKind::group, ScopeKind::target, ScopeKind::stack}) {
            if (const std::string* key = Reader::text(item, scope_kind_identifier(kind))) {
                scope = Scope{kind, *key};
            }
        }
        if (!scope) {
            reader.remark(where + ": own settings without a group, target or stack were left out");
            continue;
        }
        OwnSettings own_settings{*scope, Reader::flag(item, "on"), {}};
        if (const JsonValue* values = item.member("values"); values && values->object()) {
            for (const auto& [name, value] : *values->object()) {
                const auto text = value_text(value);
                ParameterSet check = process.all;
                try {
                    if (!text) {
                        throw ParameterError(name, "the value is no text");
                    }
                    check.set_from_text(name, *text);
                    own_settings.values[name] = *text;
                } catch (const ParameterError& error) {
                    reader.remark(where + ": the own setting " + name + " of " + scope->key +
                                  " was left out: " + error.problem());
                }
            }
        }
        if (process.find_own(*scope) == nullptr) {
            process.own.push_back(std::move(own_settings));
        }
    }
}

} // namespace

std::string_view intermediates_identifier(Intermediates intermediates) noexcept {
    for (const auto& [each, name] : intermediate_names) {
        if (each == intermediates) {
            return name;
        }
    }
    return {};
}

std::optional<Intermediates> intermediates_from_identifier(std::string_view identifier) {
    for (const auto& [each, name] : intermediate_names) {
        if (name == identifier) {
            return each;
        }
    }
    return std::nullopt;
}

bool operator==(const Arrangement& a, const Arrangement& b) {
    return a.output_folder == b.output_folder && a.frames == b.frames &&
           same_recognition(a.recognition, b.recognition) &&
           same_grouping(a.grouping, b.grouping) && a.choices == b.choices &&
           a.targets == b.targets && a.references == b.references && a.left_out == b.left_out &&
           a.settings == b.settings && a.run == b.run;
}

std::vector<Frame> read_frames(const Arrangement& arrangement) {
    std::vector<Frame> frames;
    frames.reserve(arrangement.frames.size());
    for (const ArrangedFrame& arranged : arrangement.frames) {
        Frame frame = read_frame(arranged.path, arranged.kind, arrangement.recognition);
        frame.master_choice = arranged.master;
        frames.push_back(std::move(frame));
    }
    return frames;
}

std::string tolerance_text(const Tolerance& tolerance) {
    switch (tolerance.kind) {
    case Tolerance::Kind::any:
        return "any";
    case Tolerance::Kind::seconds:
        return detail::json_number(tolerance.value) + "s";
    case Tolerance::Kind::relative:
        break;
    }
    if (tolerance.value == 0.0) {
        return "0";
    }
    return detail::json_number(tolerance.value * 100.0) + "%";
}

std::optional<Tolerance> tolerance_from_text(std::string_view text) {
    if (text == "any") {
        return Tolerance{Tolerance::Kind::any, 0.0};
    }
    if (text == "0") {
        return Tolerance{Tolerance::Kind::relative, 0.0};
    }
    if (text.size() > 1 && (text.back() == '%' || text.back() == 's')) {
        const auto number = number_of(text.substr(0, text.size() - 1));
        if (!number || !(*number >= 0.0) || !std::isfinite(*number)) {
            return std::nullopt;
        }
        if (text.back() == '%') {
            return Tolerance{Tolerance::Kind::relative, *number / 100.0};
        }
        return Tolerance{Tolerance::Kind::seconds, *number};
    }
    return std::nullopt;
}

std::string arrangement_json(const Arrangement& arrangement) {
    JsonWriter json;
    json.begin_object();
    json.member("format", arrangement_format);
    json.member("version", std::int64_t{arrangement_version});
    json.member("program_version", version());
    json.member("output_folder", arrangement.output_folder);
    json.key("frames");
    json.begin_array();
    for (const ArrangedFrame& frame : arrangement.frames) {
        json.begin_object();
        json.member("path", frame.path);
        if (frame.kind) {
            json.member("kind", frame_kind_identifier(*frame.kind));
        }
        if (frame.master) {
            json.member("master", *frame.master);
        }
        json.end_object();
    }
    json.end_array();
    const RecognitionOptions& recognition = arrangement.recognition;
    json.key("recognition");
    json.begin_object();
    json.member("kind_from_path", recognition.kind_from_path);
    json.member("xisf_properties", recognition.xisf_properties);
    json.member("path_values", recognition.path_values);
    json.member("path_before_header", recognition.path_before_header);
    json.key("keywords");
    json.begin_array();
    for (const std::string& keyword : recognition.keywords) {
        json.value(keyword);
    }
    json.end_array();
    json.end_object();
    json.key("keep_apart");
    json.begin_array();
    for (const KeepApart& keep : arrangement.grouping.keep_apart) {
        json.begin_object();
        json.member("keyword", keep.keyword);
        json.member("in", keep_apart_scope_identifier(keep.scope));
        json.end_object();
    }
    json.end_array();
    json.key("tolerances");
    json.begin_object();
    json.member("group_exposure", tolerance_text(arrangement.grouping.group_exposure));
    json.member("stack_exposure", tolerance_text(arrangement.grouping.stack_exposure));
    json.end_object();
    json.key("choices");
    json.begin_array();
    for (const auto& [key, master] : arrangement.choices) {
        json.begin_object();
        json.member("group", key.first);
        json.member("role", role_identifier(key.second));
        json.member("master", master);
        json.end_object();
    }
    json.end_array();
    json.key("targets");
    json.begin_array();
    for (const auto& [group, name] : arrangement.targets) {
        json.begin_object();
        json.member("group", group);
        json.member("name", name);
        json.end_object();
    }
    json.end_array();
    json.key("references");
    json.begin_array();
    for (const auto& [target, light] : arrangement.references) {
        json.begin_object();
        json.member("target", target);
        json.member("light", light);
        json.end_object();
    }
    json.end_array();
    if (!arrangement.left_out.empty()) {
        json.key("left_out");
        json.begin_array();
        for (const std::string& light : arrangement.left_out) {
            json.value(light);
        }
        json.end_array();
    }
    write_processes(json, arrangement.settings);
    const RunSettings& run = arrangement.run;
    json.key("run");
    json.begin_object();
    json.member("existing", existing_results_identifier(run.existing));
    json.member("intermediate", intermediates_identifier(run.intermediates));
    if (run.memory_budget) {
        // Whole MiB as a whole number; otherwise the fraction, exact in a double below 2^53 bytes.
        if (*run.memory_budget % mebibyte == 0) {
            json.member("memory", static_cast<std::uint64_t>(*run.memory_budget / mebibyte));
        } else {
            json.member("memory",
                        static_cast<double>(*run.memory_budget) / static_cast<double>(mebibyte));
        }
    }
    json.member("format", format_text(run.format));
    if (run.compare_content) {
        json.member("compare_content", true);
    }
    json.member("preset", preset_identifier(arrangement.settings.preset));
    json.end_object();
    json.end_object();
    return json.text();
}

Arrangement parse_arrangement(std::string_view text, std::vector<std::string>* remarks) {
    const std::optional<JsonValue> parsed = parse_json(text);
    if (!parsed || parsed->object() == nullptr) {
        throw ArrangementError(
            "The file is no arrangement of Preprocessing: it is no JSON object.");
    }
    const JsonValue& root = *parsed;
    const std::string* format = Reader::text(root, "format");
    if (format == nullptr || *format != arrangement_format) {
        throw ArrangementError("The file is no arrangement of Preprocessing: its format is not "
                               "\"starbench-preprocessing\".");
    }
    const JsonValue* version_member = root.member("version");
    const std::optional<double> version_number =
        version_member != nullptr ? version_member->number() : std::nullopt;
    if (!version_number || *version_number < 1.0 ||
        std::floor(*version_number) != *version_number) {
        throw ArrangementError("The arrangement has no version this program knows.");
    }
    if (*version_number < arrangement_version) {
        throw ArrangementError(
            "The arrangement is of version 1, which the earlier Preprocessing window wrote; "
            "arrangements of that version are not read. Add its frames to Preprocessing anew.");
    }
    if (*version_number > arrangement_version) {
        throw ArrangementError("The arrangement is of version " +
                               detail::json_number(*version_number) +
                               ", written by a newer program; this one reads version 2.");
    }
    const Reader reader(remarks);
    Arrangement arrangement;
    // The preset first, since the values that are written are those that differ from it.
    if (const JsonValue* run = root.member("run")) {
        if (const std::string* preset = Reader::text(*run, "preset")) {
            if (const auto found = preset_from_identifier(*preset)) {
                arrangement.settings = preset_settings(*found);
            } else {
                reader.remark("The preset \"" + *preset + "\" is unknown; Balanced is taken.");
            }
        }
    }
    if (const std::string* output = Reader::text(root, "output_folder")) {
        arrangement.output_folder = *output;
    }
    if (const JsonValue::Array* frames = Reader::array(root, "frames")) {
        for (const JsonValue& entry : *frames) {
            const std::string* path = Reader::text(entry, "path");
            if (path == nullptr || path->empty()) {
                reader.remark("A frame without a path was left out.");
                continue;
            }
            ArrangedFrame frame;
            frame.path = *path;
            if (const std::string* kind = Reader::text(entry, "kind")) {
                frame.kind = frame_kind_from_identifier(*kind);
                if (!frame.kind) {
                    reader.remark(*path + ": the kind \"" + *kind +
                                  "\" is unknown and is recognised instead.");
                }
            }
            frame.master = Reader::flag(entry, "master");
            arrangement.frames.push_back(std::move(frame));
        }
    }
    if (const JsonValue* recognition = root.member("recognition")) {
        RecognitionOptions& options = arrangement.recognition;
        options.kind_from_path =
            Reader::flag(*recognition, "kind_from_path").value_or(options.kind_from_path);
        options.xisf_properties =
            Reader::flag(*recognition, "xisf_properties").value_or(options.xisf_properties);
        options.path_values =
            Reader::flag(*recognition, "path_values").value_or(options.path_values);
        options.path_before_header =
            Reader::flag(*recognition, "path_before_header").value_or(options.path_before_header);
        if (const JsonValue::Array* keywords = Reader::array(*recognition, "keywords")) {
            for (const JsonValue& keyword : *keywords) {
                if (const std::string* name = keyword.string()) {
                    options.keywords.push_back(*name);
                }
            }
        }
    }
    if (const JsonValue::Array* keep_apart = Reader::array(root, "keep_apart")) {
        for (const JsonValue& entry : *keep_apart) {
            const std::string* keyword = Reader::text(entry, "keyword");
            if (keyword == nullptr || keyword->empty()) {
                continue;
            }
            KeepApart keep{*keyword, KeepApartScope::both};
            if (const std::string* scope = Reader::text(entry, "in")) {
                if (const auto found = keep_apart_scope_from_identifier(*scope)) {
                    keep.scope = *found;
                } else {
                    reader.remark("Keep apart by " + *keyword + ": \"" + *scope +
                                  "\" is unknown; it keeps apart in both.");
                }
            }
            arrangement.grouping.keep_apart.push_back(std::move(keep));
        }
    }
    if (const JsonValue* tolerances = root.member("tolerances")) {
        const auto read_tolerance = [&](std::string_view name, Tolerance& tolerance) {
            if (const std::string* value = Reader::text(*tolerances, name)) {
                if (const auto found = tolerance_from_text(*value)) {
                    tolerance = *found;
                } else {
                    reader.remark("The tolerance " + std::string(name) + " \"" + *value +
                                  "\" does not fit and was left at its default.");
                }
            }
        };
        read_tolerance("group_exposure", arrangement.grouping.group_exposure);
        read_tolerance("stack_exposure", arrangement.grouping.stack_exposure);
    }
    if (const JsonValue::Array* choices = Reader::array(root, "choices")) {
        for (const JsonValue& entry : *choices) {
            const std::string* group = Reader::text(entry, "group");
            const std::string* role = Reader::text(entry, "role");
            const std::string* master = Reader::text(entry, "master");
            const auto found = role != nullptr ? role_from_identifier(*role) : std::nullopt;
            if (group == nullptr || master == nullptr || !found) {
                reader.remark("A choice of a master that names no group, role or master was "
                              "left out.");
                continue;
            }
            arrangement.choices[{*group, *found}] = *master;
        }
    }
    if (const JsonValue::Array* targets = Reader::array(root, "targets")) {
        for (const JsonValue& entry : *targets) {
            const std::string* group = Reader::text(entry, "group");
            const std::string* name = Reader::text(entry, "name");
            if (group != nullptr && name != nullptr) {
                arrangement.targets[*group] = *name;
            }
        }
    }
    if (const JsonValue::Array* references = Reader::array(root, "references")) {
        for (const JsonValue& entry : *references) {
            const std::string* target = Reader::text(entry, "target");
            const std::string* light = Reader::text(entry, "light");
            if (target != nullptr && light != nullptr) {
                arrangement.references[*target] = *light;
            }
        }
    }
    if (const JsonValue::Array* left_out = Reader::array(root, "left_out")) {
        for (const JsonValue& entry : *left_out) {
            if (const std::string* light = entry.string()) {
                arrangement.left_out.insert(*light);
            } else {
                reader.remark("A light left out by hand that names no path was left out.");
            }
        }
    }
    if (const JsonValue* processes = root.member("processes"); processes && processes->object()) {
        for (const auto& [name, entry] : *processes->object()) {
            const auto process = process_from_identifier(name);
            if (!process) {
                reader.remark("The settings of the unknown process \"" + name +
                              "\" were left out.");
                continue;
            }
            read_process(entry, arrangement.settings.of(*process), reader);
        }
    }
    if (const JsonValue* run = root.member("run")) {
        RunSettings& settings = arrangement.run;
        if (const std::string* existing = Reader::text(*run, "existing")) {
            if (const auto found = existing_results_from_identifier(*existing)) {
                settings.existing = *found;
            } else {
                reader.remark("Existing results \"" + *existing + "\" is unknown; Fail is taken.");
            }
        }
        if (const std::string* intermediate = Reader::text(*run, "intermediate")) {
            if (const auto found = intermediates_from_identifier(*intermediate)) {
                settings.intermediates = *found;
            } else {
                reader.remark("Intermediate files \"" + *intermediate +
                              "\" is unknown; they are removed.");
            }
        }
        if (const JsonValue* memory = run->member("memory")) {
            const auto mib = memory->number();
            const double bytes = mib ? *mib * static_cast<double>(mebibyte) : 0.0;
            if (mib && *mib >= static_cast<double>(smallest_memory_mib) &&
                *mib <= static_cast<double>(largest_memory_mib) && std::floor(bytes) == bytes) {
                settings.memory_budget = static_cast<std::size_t>(bytes);
            } else {
                reader.remark("The memory of the run does not fit (" +
                              std::to_string(smallest_memory_mib) + " to " +
                              std::to_string(largest_memory_mib) +
                              " MiB) and was left at the computer's default.");
            }
        }
        if (const std::string* file_format = Reader::text(*run, "format")) {
            if (*file_format == "fits") {
                settings.format = FileFormat::fits;
            } else if (*file_format == "xisf") {
                settings.format = FileFormat::xisf;
            } else if (*file_format != "input") {
                reader.remark("The file format \"" + *file_format +
                              "\" is unknown; results take that of the frames.");
            }
        }
        if (const auto compare = Reader::flag(*run, "compare_content")) {
            settings.compare_content = *compare;
        }
    }
    return arrangement;
}

Arrangement read_arrangement(const std::filesystem::path& path, std::vector<std::string>* remarks) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw ArrangementError("The arrangement " + path.string() + " cannot be read.");
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    return parse_arrangement(text, remarks);
}

std::filesystem::path output_folder_path(std::string_view output_folder) {
    if (output_folder.empty()) {
        return {};
    }
    return detail::journal_normal(
        std::filesystem::path(std::u8string(output_folder.begin(), output_folder.end())));
}

std::string output_folder_text(std::string_view output_folder) {
    const std::u8string text = output_folder_path(output_folder).generic_u8string();
    return {text.begin(), text.end()};
}

Arrangement resumed_arrangement(const std::filesystem::path& output_folder,
                                std::vector<std::string>* remarks) {
    const std::filesystem::path file = output_folder / "logs" / "arrangement.json";
    const std::u8string given = output_folder.u8string();
    // The arrangement that started the latest run, which the journal holds from its start; the
    // one written at the end of a run where the journal names none.
    const JournalReading reading = read_journal(output_folder);
    Arrangement arrangement;
    std::error_code error;
    if (reading.run && !reading.run->arrangement.empty()) {
        arrangement = parse_arrangement(reading.run->arrangement, remarks);
    } else if (std::filesystem::is_regular_file(file, error)) {
        arrangement = read_arrangement(file, remarks);
    } else {
        throw ArrangementError("The folder " + std::string(given.begin(), given.end()) +
                               " holds no record or arrangement of a run (logs/journal.json, "
                               "logs/arrangement.json).");
    }
    arrangement.output_folder = output_folder_text(std::string(given.begin(), given.end()));
    arrangement.run.existing = ExistingResults::skip;
    return arrangement;
}

void write_arrangement(const Arrangement& arrangement, const std::filesystem::path& path) {
    try {
        detail::write_complete_file(path, arrangement_json(arrangement));
    } catch (const std::runtime_error& error) {
        throw ArrangementError(std::string("The arrangement cannot be written: ") + error.what() +
                               ".");
    }
}

} // namespace starbench::preprocessing
