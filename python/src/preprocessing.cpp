// SPDX-License-Identifier: GPL-3.0-or-later

// Preprocessing from Python: starbench.Arrangement over the engine's arrangement
// (starbench/preprocessing_arrangement.h), its check (make_plan with system_findings) and
// starbench.preprocess (run_plan, with the star catalogue of starbench.solve for Plate Solve;
// python/starbench/_preprocessing.py gives it the default transport), with the plan and the
// report as the engine's JSON made into dicts. The run holds the GIL released; progress and
// Ctrl-C work as for processes (module.cpp).

#include "binding.h"

#include <starbench/calibration.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_masters.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>

#include <pybind11/functional.h>
#include <pybind11/operators.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

namespace pre = starbench::preprocessing;
namespace fs = std::filesystem;

/// A path of an arrangement: absolute, UTF-8, with '/' as separator.
std::string arrangement_path(const fs::path& path) {
    const std::u8string text = fs::absolute(path).lexically_normal().generic_u8string();
    return {text.begin(), text.end()};
}

/// The paths of an argument that is a path or a sequence of paths, as an arrangement holds them.
std::set<std::string> paths_argument(const py::object& paths) {
    std::set<std::string> found;
    if (py::isinstance<py::str>(paths) || py::hasattr(paths, "__fspath__")) {
        found.insert(arrangement_path(paths.cast<fs::path>()));
    } else {
        for (const py::handle item : paths) {
            found.insert(arrangement_path(item.cast<fs::path>()));
        }
    }
    return found;
}

/// The files of a path: the file itself, or every FITS, XISF, TIFF and camera raw file of the
/// folder and its subfolders in the order of their names (numbers by their value).
std::vector<std::string> frame_files(const fs::path& path) {
    try {
        return pre::frame_files(path);
    } catch (const std::runtime_error& error) {
        throw py::value_error(error.what());
    }
}

pre::ProcessId process_argument(const std::string& text) {
    if (const auto process = pre::process_from_identifier(text)) {
        return *process;
    }
    std::string names;
    for (const pre::ProcessId process : pre::all_process_ids()) {
        names +=
            (names.empty() ? "'" : ", '") + std::string(pre::process_identifier(process)) + "'";
    }
    throw py::value_error("unknown process '" + text + "'; use " + names);
}

/// The scope of "<kind>:<key>" for an own setting of the process; none for None.
std::optional<pre::Scope> scope_argument(pre::ProcessId process,
                                         const std::optional<std::string>& text) {
    if (!text) {
        return std::nullopt;
    }
    const std::size_t colon = text->find(':');
    const std::vector<pre::ScopeKind> kinds = pre::scope_kinds_of(process);
    std::string allowed;
    for (const pre::ScopeKind kind : kinds) {
        allowed += (allowed.empty() ? "'" : " or '") +
                   std::string(pre::scope_kind_identifier(kind)) + ":<key>'";
    }
    const auto kind = colon == std::string::npos
                          ? std::nullopt
                          : pre::scope_kind_from_identifier(text->substr(0, colon));
    if (!kind || *kind == pre::ScopeKind::all ||
        std::find(kinds.begin(), kinds.end(), *kind) == kinds.end() || colon + 1 == text->size()) {
        throw py::value_error("the scope '" + *text + "' is none of " +
                              std::string(pre::process_identifier(process)) + "; use " + allowed);
    }
    return pre::Scope{*kind, text->substr(colon + 1)};
}

/// A value from Python as ParameterSet::set_from_text reads it: bool, int, float or str.
std::string value_text(const py::handle& value) {
    if (py::isinstance<py::bool_>(value)) {
        return value.cast<bool>() ? "true" : "false";
    }
    if (py::isinstance<py::int_>(value)) {
        return py::str(value).cast<std::string>();
    }
    if (py::isinstance<py::float_>(value)) {
        // repr gives the shortest text that reads back as the same float, with '.'.
        return py::repr(value).cast<std::string>();
    }
    if (py::isinstance<py::str>(value)) {
        return value.cast<std::string>();
    }
    throw py::type_error("a value must be a bool, int, float or str, not " +
                         py::str(py::type::handle_of(value).attr("__name__")).cast<std::string>());
}

py::object json_object(const std::string& text) {
    return py::module_::import("json").attr("loads")(text);
}

/// The plan of the arrangement with the findings that need the file system.
pre::Plan plan_of(const pre::Arrangement& arrangement) {
    pre::Plan plan;
    {
        const py::gil_scoped_release release;
        plan = pre::make_plan(arrangement, pre::read_frames(arrangement));
        for (pre::Finding& finding : pre::system_findings(plan)) {
            plan.findings.push_back(std::move(finding));
        }
    }
    return plan;
}

/// The plan as the engine's JSON (report_json, every step waiting, with "runnable").
py::dict plan_dict(const pre::Plan& plan) { return json_object(pre::report_json(plan, {})); }

pre::Arrangement read_file(const fs::path& path) {
    std::vector<std::string> remarks;
    pre::Arrangement arrangement;
    try {
        arrangement = pre::read_arrangement(path, &remarks);
    } catch (const pre::ArrangementError& error) {
        throw py::value_error(error.what());
    }
    std::vector<std::string> warnings;
    warnings.reserve(remarks.size());
    for (const std::string& remark : remarks) {
        warnings.push_back(arrangement_path(path) + ": " + remark);
    }
    raise_warnings(warnings);
    return arrangement;
}

pre::Arrangement read_text(const std::string& text) {
    std::vector<std::string> remarks;
    pre::Arrangement arrangement;
    try {
        arrangement = pre::parse_arrangement(text, &remarks);
    } catch (const pre::ArrangementError& error) {
        throw py::value_error(error.what());
    }
    raise_warnings(remarks);
    return arrangement;
}

std::size_t add_frames(pre::Arrangement& arrangement, const py::object& paths,
                       const std::optional<std::string>& kind_text, std::optional<bool> master) {
    std::optional<pre::FrameKind> kind;
    if (kind_text) {
        kind = pre::frame_kind_from_identifier(*kind_text);
        if (!kind) {
            throw py::value_error("unknown kind '" + *kind_text +
                                  "'; use 'bias', 'dark', 'flat' or 'light'");
        }
    }
    std::vector<fs::path> given;
    if (py::isinstance<py::str>(paths) || py::hasattr(paths, "__fspath__")) {
        given.push_back(paths.cast<fs::path>());
    } else {
        for (const py::handle item : paths) {
            given.push_back(item.cast<fs::path>());
        }
    }
    std::set<std::string> known;
    for (const pre::ArrangedFrame& frame : arrangement.frames) {
        known.insert(frame.path);
    }
    std::size_t added = 0;
    for (const fs::path& path : given) {
        for (std::string& file : frame_files(path)) {
            if (known.insert(file).second) {
                arrangement.frames.push_back(pre::ArrangedFrame{std::move(file), kind, master});
                ++added;
                continue;
            }
            for (pre::ArrangedFrame& frame : arrangement.frames) {
                if (frame.path == file) {
                    if (kind) {
                        frame.kind = kind;
                    }
                    if (master) {
                        frame.master = master;
                    }
                }
            }
        }
    }
    return added;
}

void set_value(pre::Arrangement& arrangement, const std::string& process_text,
               const std::string& parameter, const py::handle& value,
               const std::optional<std::string>& scope_text) {
    const pre::ProcessId process = process_argument(process_text);
    const std::optional<pre::Scope> scope = scope_argument(process, scope_text);
    pre::ProcessSettings& settings = arrangement.settings.of(process);
    // Checked on a copy of the values for all, so that a value that does not fit changes nothing.
    ParameterSet checked = settings.all;
    checked.set_from_text(parameter, value_text(value));
    if (scope) {
        settings.own_settings(*scope).values[parameter] = checked.to_text(parameter);
    } else {
        settings.all = std::move(checked);
    }
}

void switch_process(pre::Arrangement& arrangement, const std::string& process_text, bool on,
                    const std::optional<std::string>& scope_text) {
    const pre::ProcessId process = process_argument(process_text);
    if (const auto scope = scope_argument(process, scope_text)) {
        arrangement.settings.of(process).own_settings(*scope).on = on;
    } else {
        arrangement.settings.of(process).on = on;
    }
}

/// Hears the run: the share of the whole run done for the progress callback.
class RunProgress final : public pre::RunObserver {
  public:
    RunProgress(std::size_t steps, std::function<void(double)> progress)
        : steps_(std::max<std::size_t>(steps, 1)), progress_(std::move(progress)) {}

    void progress(std::size_t step, double fraction) override {
        if (progress_) {
            progress_((static_cast<double>(step) + std::clamp(fraction, 0.0, 1.0)) /
                      static_cast<double>(steps_));
        }
    }

  private:
    std::size_t steps_;
    std::function<void(double)> progress_;
};

py::dict preprocess(const py::object& given, const DeviceObject& device_object, long long threads,
                    const ProgressObject& progress, const std::optional<fs::path>& local,
                    const std::optional<fs::path>& cache, const py::object& transport) {
    pre::Arrangement arrangement;
    if (py::isinstance<pre::Arrangement>(given)) {
        arrangement = given.cast<const pre::Arrangement&>();
    } else if (py::isinstance<py::str>(given) || py::hasattr(given, "__fspath__")) {
        arrangement = read_file(given.cast<fs::path>());
    } else {
        throw py::type_error("preprocess takes a starbench.Arrangement or the path of an "
                             "arrangement file");
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call, and released before the call is unregistered.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    // The run reports its progress to the observer, not to the context.
    std::optional<RunProgress> observer;
    pre::RunReport report;
    pre::Plan plan;
    bridge.report(0.0);
    {
        const py::gil_scoped_release release;
        plan = pre::make_plan(arrangement, pre::read_frames(arrangement));
        for (pre::Finding& finding : pre::system_findings(plan)) {
            plan.findings.push_back(std::move(finding));
        }
    }
    if (!plan.runnable()) {
        throw ProcessError("The arrangement cannot run:\n" + pre::findings_text(plan.findings));
    }
    // The star catalogue of Plate Solve, as starbench.solve opens it, where the plan solves; it
    // goes with the GIL held.
    const auto failure = std::make_shared<TransportFailure>();
    std::unique_ptr<StarCatalogue> catalogue;
    if (std::any_of(plan.steps.begin(), plan.steps.end(), [](const pre::Step& step) {
            return step.kind == pre::StepKind::plate_solve;
        })) {
        catalogue = call_catalogue(local, cache, transport, failure, call);
    }
    try {
        const py::gil_scoped_release release;
        observer.emplace(plan.steps.size(), context.progress);
        context.progress = nullptr;
        report = pre::run_plan(plan, context, &*observer, catalogue.get());
    } catch (...) {
        bridge.rethrow_kept_exception();
        if (failure->kept) {
            std::rethrow_exception(failure->kept);
        }
        throw;
    }
    bridge.rethrow_kept_exception();
    if (failure->kept) {
        std::rethrow_exception(failure->kept);
    }
    py::dict result = json_object(pre::run_report_json(plan, report));
    bridge.report(1.0);
    return result;
}

} // namespace

void register_preprocessing(py::module_& m) {
    py::class_<pre::Arrangement>(
        m, "Arrangement",
        "An arrangement of preprocessing: the frames, the output folder, the settings of each "
        "process (for all, and own settings of a kind of frames, a group, a target or a stack), "
        "the choices of masters, target names and references, and the settings of the run. "
        "Arrangement() is a new one with the preset Balanced; Arrangement.read(path) and "
        "Arrangement.from_json(text) read one (JSON of version 2, as "
        "'starbench-cli preprocess --write' and each run's logs/arrangement.json hold it); "
        "write(path) and to_json() keep it. "
        "check() plans it and returns the plan with the findings of the checks, and "
        "starbench.preprocess(arrangement) runs it.\n\n"
        "Processes are named by their identifiers: 'masters', 'calibration', "
        "'cosmetic_correction', 'debayer', 'star_alignment', 'frame_review', "
        "'local_normalisation', 'integration', 'drizzle_integration', 'combine_channels' and "
        "'plate_solve'. Their parameters are those of the program's windows of the same names "
        "(starbench.preprocessing_parameters(process) lists them). A scope is "
        "'<kind>:<key>': 'kind:dark' (masters), 'group:<key>' (masters, calibration, "
        "cosmetic_correction, debayer), 'target:<key>' (star_alignment, combine_channels, "
        "plate_solve) or 'stack:<key>' (the others); check() gives the keys of the groups, "
        "targets and stacks with each step.")
        .def(py::init<>())
        .def_static("read", &read_file, py::arg("path"),
                    "Reads an arrangement file. A value that does not fit keeps its default with "
                    "a UserWarning; a file of another format, of version 1 (it is not converted) "
                    "or of a newer version raises ValueError.")
        .def_static("from_json", &read_text, py::arg("text"),
                    "Reads an arrangement from the text of its file, as read does.")
        .def_static(
            "resume",
            [](const fs::path& folder) {
                std::vector<std::string> remarks;
                pre::Arrangement arrangement;
                try {
                    arrangement = pre::resumed_arrangement(folder, &remarks);
                } catch (const pre::ArrangementError& error) {
                    throw py::value_error(error.what());
                }
                raise_warnings(remarks);
                return arrangement;
            },
            py::arg("output_folder"),
            "The arrangement of the last run into an output folder (as the record of the run, "
            "logs/journal.json, or else logs/arrangement.json has it), with that folder as its "
            "output folder and existing 'skip': run again with starbench.preprocess, a run that "
            "was cancelled, failed or stopped goes on, taking every step whose frames and "
            "settings are unchanged from the record of the run. Raises ValueError where the "
            "folder holds no run.")
        .def(
            "to_json",
            [](const pre::Arrangement& arrangement) { return pre::arrangement_json(arrangement); },
            "The arrangement as the text of its file: only the values that differ from its "
            "preset are written.")
        .def(
            "write",
            [](const pre::Arrangement& arrangement, const fs::path& path) {
                try {
                    pre::write_arrangement(arrangement, path);
                } catch (const pre::ArrangementError& error) {
                    throw py::value_error(error.what());
                }
            },
            py::arg("path"),
            "Writes the arrangement file (under a temporary name, renamed when complete).")
        .def_property(
            "output_folder",
            [](const pre::Arrangement& arrangement) { return arrangement.output_folder; },
            [](pre::Arrangement& arrangement, const fs::path& folder) {
                arrangement.output_folder = pre::output_folder_text(arrangement_path(folder));
            },
            "The folder the results go into, made absolute and lexically normal.")
        .def_property(
            "preset",
            [](const pre::Arrangement& arrangement) {
                return std::string(pre::preset_identifier(arrangement.settings.preset));
            },
            [](pre::Arrangement& arrangement, const std::string& preset) {
                const auto found = pre::preset_from_identifier(preset);
                if (!found) {
                    throw py::value_error("unknown preset '" + preset +
                                          "'; use 'quick', 'balanced' or 'thorough'");
                }
                pre::apply_preset(arrangement.settings, *found);
            },
            "The preset: 'quick', 'balanced' or 'thorough'. Setting it sets the values for "
            "all of every process and which processes are on; own settings stay.")
        .def_property(
            "existing",
            [](const pre::Arrangement& arrangement) {
                return std::string(existing_results_identifier(arrangement.run.existing));
            },
            [](pre::Arrangement& arrangement, const std::string& existing) {
                const auto found = existing_results_from_identifier(existing);
                if (!found) {
                    throw py::value_error("unknown value '" + existing +
                                          "' of existing; use 'fail', 'replace' or 'skip'");
                }
                arrangement.run.existing = *found;
            },
            "What becomes of a result that exists: 'fail' (the default), 'replace', or 'skip': a "
            "step whose frames and settings are unchanged since an earlier run into the output "
            "folder is taken from it, as the record of that run (logs/journal.json) says, and "
            "the others and every step that reads what they make are made again. Skip takes "
            "results only through that record: where the folder holds results but no trusted "
            "record, the run is refused (choose 'replace' or another folder). The record knows "
            "a frame by its path, size and time of change; compare_content adds its content.")
        .def_property(
            "intermediate",
            [](const pre::Arrangement& arrangement) {
                return std::string(pre::intermediates_identifier(arrangement.run.intermediates));
            },
            [](pre::Arrangement& arrangement, const std::string& intermediate) {
                const auto found = pre::intermediates_from_identifier(intermediate);
                if (!found) {
                    throw py::value_error("unknown value '" + intermediate +
                                          "' of intermediate; use 'remove', 'keep_calibrated' "
                                          "or 'keep_all'");
                }
                arrangement.run.intermediates = *found;
            },
            "What becomes of the calibrated, debayered and registered lights: 'remove' (the "
            "default), 'keep_calibrated' or 'keep_all'.")
        .def_property(
            "memory",
            [](const pre::Arrangement& arrangement) -> std::optional<std::size_t> {
                if (!arrangement.run.memory_budget) {
                    return std::nullopt;
                }
                return *arrangement.run.memory_budget >> 20U;
            },
            [](pre::Arrangement& arrangement, std::optional<long long> mebibytes) {
                if (!mebibytes) {
                    arrangement.run.memory_budget.reset();
                    return;
                }
                if (*mebibytes < static_cast<long long>(pre::smallest_memory_mib) ||
                    *mebibytes > static_cast<long long>(pre::largest_memory_mib)) {
                    throw py::value_error("memory is a number of MiB from " +
                                          std::to_string(pre::smallest_memory_mib) + " to " +
                                          std::to_string(pre::largest_memory_mib) + ", or None");
                }
                arrangement.run.memory_budget = static_cast<std::size_t>(*mebibytes) << 20U;
            },
            "The memory budget of each step in MiB, 64 to 1048576, or None for the computer's "
            "default (a quarter of the installed memory, at least 2 GiB and at most 32 GiB).")
        .def_property(
            "format",
            [](const pre::Arrangement& arrangement) -> std::optional<std::string> {
                if (!arrangement.run.format) {
                    return std::nullopt;
                }
                return *arrangement.run.format == FileFormat::xisf ? "xisf" : "fits";
            },
            [](pre::Arrangement& arrangement, const std::optional<std::string>& format) {
                if (!format) {
                    arrangement.run.format.reset();
                } else if (*format == "fits") {
                    arrangement.run.format = FileFormat::fits;
                } else if (*format == "xisf") {
                    arrangement.run.format = FileFormat::xisf;
                } else {
                    throw py::value_error("unknown format '" + *format +
                                          "'; use 'fits', 'xisf' or None");
                }
            },
            "The file format of the results: 'fits', 'xisf', or None for that of the frames.")
        .def_property(
            "compare_content",
            [](const pre::Arrangement& arrangement) { return arrangement.run.compare_content; },
            [](pre::Arrangement& arrangement, bool compare) {
                arrangement.run.compare_content = compare;
            },
            "Compare frames by content: False (the default) for the record of the run to know "
            "each raw frame and given master by its path, size and time of change, True to add "
            "the digest of its content, which reads each of them once per change.")
        .def_property_readonly(
            "frames",
            [](const pre::Arrangement& arrangement) {
                py::list frames;
                for (const pre::ArrangedFrame& frame : arrangement.frames) {
                    py::dict entry;
                    entry["path"] = frame.path;
                    entry["kind"] = frame.kind ? py::object(py::str(std::string(
                                                     pre::frame_kind_identifier(*frame.kind))))
                                               : py::object(py::none());
                    entry["master"] = py::cast(frame.master);
                    frames.append(std::move(entry));
                }
                return frames;
            },
            "The frames as dicts of 'path', 'kind' (None where it is recognised) and "
            "'master' (None where the header decides).")
        .def("add", &add_frames, py::arg("paths"), py::arg("kind") = py::none(),
             py::arg("master") = py::none(),
             "Adds frames: a path or a sequence of paths of files and of folders, whose FITS, "
             "XISF, TIFF and camera raw files (also in subfolders) are added in the order of "
             "their names. "
             "kind ('bias', 'dark', 'flat' or 'light') sets their kind, otherwise it is "
             "recognised from IMAGETYP, the folder names and the file name; master says "
             "whether they are finished masters (None: as the header says). A file that is "
             "there already takes the kind and master given. Returns how many were added. "
             "Raises ValueError for a path that does not exist and a folder without frames.")
        .def(
            "remove",
            [](pre::Arrangement& arrangement, const py::object& paths) {
                const std::set<std::string> gone = paths_argument(paths);
                return static_cast<std::size_t>(
                    std::erase_if(arrangement.frames, [&](const pre::ArrangedFrame& frame) {
                        return gone.contains(frame.path);
                    }));
            },
            py::arg("paths"), "Removes frames by their paths; returns how many were removed.")
        .def("set", &set_value, py::arg("process"), py::arg("parameter"), py::arg("value"),
             py::arg("scope") = py::none(),
             "Sets a value of a process's parameter for all, or with scope as an own setting of "
             "a kind of frames, group, target or stack. The value is a bool, int, float or str "
             "(the identifier of a choice). Raises ParameterError for a parameter the process "
             "does not have or a value that does not fit, ValueError for an unknown process or "
             "scope.")
        .def(
            "reset",
            [](pre::Arrangement& arrangement, const std::string& process_text,
               const std::optional<std::string>& scope_text) {
                const pre::ProcessId process = process_argument(process_text);
                const auto scope = scope_argument(process, scope_text);
                if (!scope) {
                    throw py::value_error("reset takes the scope whose own settings go");
                }
                std::erase_if(arrangement.settings.of(process).own,
                              [&](const pre::OwnSettings& own) { return own.scope == *scope; });
            },
            py::arg("process"), py::arg("scope"),
            "Takes back every own setting of the scope for the process: it uses the values for "
            "all again.")
        .def("switch", &switch_process, py::arg("process"), py::arg("on"),
             py::arg("scope") = py::none(),
             "Switches a process on or off for all, or with scope for one kind, group, target or "
             "stack as the process takes. Off, it does nothing there; where a process that is "
             "on needs it (integration needs star_alignment, the processes after it need "
             "integration, cosmetic_correction needs calibration), the check gives a problem.")
        .def(
            "is_on",
            [](const pre::Arrangement& arrangement, const std::string& process_text) {
                return arrangement.settings.of(process_argument(process_text)).on;
            },
            py::arg("process"), "Whether the process is on for all.")
        .def(
            "value",
            [](const pre::Arrangement& arrangement, const std::string& process_text,
               const std::string& parameter, const std::optional<std::string>& scope_text) {
                const pre::ProcessId process = process_argument(process_text);
                const auto scope = scope_argument(process, scope_text);
                const pre::ProcessSettings& settings = arrangement.settings.of(process);
                if (scope) {
                    if (const pre::OwnSettings* own = settings.find_own(*scope)) {
                        if (const auto found = own->values.find(parameter);
                            found != own->values.end()) {
                            ParameterSet values = settings.all;
                            values.set_from_text(parameter, found->second);
                            return parameter_value_object(values.value(parameter));
                        }
                    }
                }
                return parameter_value_object(settings.all.value(parameter));
            },
            py::arg("process"), py::arg("parameter"), py::arg("scope") = py::none(),
            "The value of a process's parameter for all, or with scope the own setting of the "
            "scope where it has one.")
        .def(
            "choose_master",
            [](pre::Arrangement& arrangement, const std::string& group, const std::string& role,
               const std::optional<std::string>& master) {
                const auto found = pre::role_from_identifier(role);
                if (!found) {
                    throw py::value_error("unknown role '" + role +
                                          "'; use 'subtract', 'dark', 'flat' or 'bias'");
                }
                if (master) {
                    arrangement.choices[{group, *found}] = *master;
                } else {
                    arrangement.choices.erase({group, *found});
                }
            },
            py::arg("group"), py::arg("role"), py::arg("master"),
            "Chooses the master of a role ('dark', 'flat', 'bias', or 'subtract' for raw "
            "flats) for a group by its key: 'file:<path>' for a master file, 'group:<key>' "
            "for the master made of a group of raw frames, '' for none, or None to let the "
            "rules choose again.")
        .def(
            "name_target",
            [](pre::Arrangement& arrangement, const std::string& group,
               const std::optional<std::string>& name) {
                if (name) {
                    arrangement.targets[group] = *name;
                } else {
                    arrangement.targets.erase(group);
                }
            },
            py::arg("group"), py::arg("name"),
            "Names the target of a group of lights by its key (None for the name of OBJECT).")
        .def(
            "choose_reference",
            [](pre::Arrangement& arrangement, const std::string& target,
               const std::optional<fs::path>& light) {
                if (light) {
                    arrangement.references[target] = arrangement_path(*light);
                } else {
                    arrangement.references.erase(target);
                }
            },
            py::arg("target"), py::arg("light"),
            "Chooses the light that a target (by its key) is registered onto (None for the "
            "light of the sharpest stars).")
        .def_property_readonly(
            "left_out",
            [](const pre::Arrangement& arrangement) {
                return std::vector<std::string>(arrangement.left_out.begin(),
                                                arrangement.left_out.end());
            },
            "The lights left out of their stacks by hand, by their paths, as a review of the "
            "lights in the program's Preprocessing window leaves them out (Frame Review's "
            "'review'), besides what the rules of Frame Review leave out.")
        .def(
            "leave_out",
            [](pre::Arrangement& arrangement, const py::object& paths) {
                std::size_t added = 0;
                for (const std::string& light : paths_argument(paths)) {
                    const bool known = std::any_of(
                        arrangement.frames.begin(), arrangement.frames.end(),
                        [&](const pre::ArrangedFrame& frame) { return frame.path == light; });
                    if (!known) {
                        throw py::value_error("'" + light + "' is no frame of the arrangement");
                    }
                    added +=
                        arrangement.left_out.insert(light).second ? std::size_t{1} : std::size_t{0};
                }
                return added;
            },
            py::arg("paths"),
            "Leaves lights (a path or a sequence of paths of frames of the arrangement) out of "
            "their stacks by hand, besides what the rules of Frame Review leave out: the local "
            "normalisation and integration of their stacks and what comes after them are made "
            "again, the steps before are taken from the record of a run (with existing "
            "'skip'). Returns how many were added. Raises ValueError for a path that is no "
            "frame of the arrangement.")
        .def(
            "take_back",
            [](pre::Arrangement& arrangement, const py::object& paths) {
                std::size_t taken = 0;
                for (const std::string& light : paths_argument(paths)) {
                    taken += arrangement.left_out.erase(light);
                }
                return taken;
            },
            py::arg("paths"),
            "Takes lights left out by hand back into their stacks; returns how many.")
        .def(
            "check",
            [](const pre::Arrangement& arrangement) { return plan_dict(plan_of(arrangement)); },
            "Plans the arrangement (reading the headers of its frames) and returns the plan as "
            "a dict: 'output_folder', 'peak_bytes' and 'final_bytes' (the room on disk at the "
            "peak and at the end), 'findings' (each with 'severity' ('problem', 'warning' or "
            "'note'), 'place', 'process' and the scope where it has them, 'form', 'values' and "
            "'text'), 'steps' (each with 'kind', 'process', its scope ('group', 'target' or "
            "'stack' with the key), 'title', 'notes', 'inputs' and 'outputs') and 'runnable' "
            "(no finding is a problem). The checks include the free room and whether the "
            "output folder can be written (a small file is written there and removed).")
        .def(py::self == py::self)
        .def("__repr__", [](const pre::Arrangement& arrangement) {
            return "<starbench.Arrangement: " + std::to_string(arrangement.frames.size()) +
                   " frame(s), preset " +
                   std::string(pre::preset_identifier(arrangement.settings.preset)) +
                   (arrangement.output_folder.empty() ? std::string(", no output folder")
                                                      : ", into " + arrangement.output_folder) +
                   ">";
        });

    m.def(
        "preprocessing_parameters",
        [](const std::string& process_text) {
            const ProcessDeclaration& declaration =
                pre::process_declaration(process_argument(process_text));
            py::list parameters;
            for (const ParameterDeclaration& parameter : declaration.parameters) {
                parameters.append(py::cast(&parameter, py::return_value_policy::reference));
            }
            return parameters;
        },
        py::arg("process"),
        "The parameter declarations (starbench.ParameterDeclaration) of a process of "
        "preprocessing, by its identifier.");

    m.def("_preprocess", &preprocess, py::arg("arrangement"), py::kw_only(),
          py::arg("device") = py::none(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          py::arg("local") = py::none(), py::arg("cache") = py::none(),
          py::arg("transport") = py::none(),
          "The run of starbench.preprocess, whose arguments it takes; local and cache are "
          "folders or None, transport None for no online queries.");
}

} // namespace starbench::python
