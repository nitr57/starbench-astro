// SPDX-License-Identifier: GPL-3.0-or-later

// External tools (starbench/external_tools.h) for Python: the tools that bridges run, where their
// programs are, their versions, the time limit of bridges and the acceptance of the licence
// agreements of tools that need it (starbench/external_tool_licences.h). Paths are str or
// os.PathLike; programs found are returned as str.

#include "binding.h"

#include <starbench/blind_solver.h>
#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>
#include <starbench/process.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace starbench::python {

namespace {

std::string source_name(ExternalToolSource source) {
    switch (source) {
    case ExternalToolSource::none:
        return "none";
    case ExternalToolSource::setting:
        return "setting";
    case ExternalToolSource::environment:
        return "environment";
    case ExternalToolSource::search_path:
        return "search_path";
    case ExternalToolSource::usual_location:
        return "usual_location";
    }
    return "none";
}

/// A path as UTF-8 text, which Python's str is made from: path.string() would be in the code
/// page of the system on Windows.
std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

py::tuple path_tuple(const std::vector<std::filesystem::path>& paths) {
    py::list list;
    for (const std::filesystem::path& path : paths) {
        list.append(py::cast(path_text(path)));
    }
    return py::tuple(list);
}

py::tuple string_tuple(const std::vector<std::string>& texts) {
    py::list list;
    for (const std::string& text : texts) {
        list.append(py::cast(text));
    }
    return py::tuple(list);
}

ExternalToolStatus probe(const std::string& identifier) {
    if (find_external_tool(identifier) == nullptr) {
        throw py::key_error("there is no external tool '" + identifier + "'");
    }
    EngineCall call;
    const py::gil_scoped_release release;
    return probe_external_tool(identifier, call.cancel_flag());
}

void check_tool(const std::string& identifier) {
    if (find_external_tool(identifier) == nullptr) {
        throw py::key_error("there is no external tool '" + identifier + "'");
    }
}

std::optional<std::string> optional_path(const std::filesystem::path& path) {
    if (path.empty()) {
        return std::nullopt;
    }
    return path_text(path);
}

std::string state_name(LicenceState state) {
    switch (state) {
    case LicenceState::not_needed:
        return "not_needed";
    case LicenceState::no_program:
        return "no_program";
    case LicenceState::accepted:
        return "accepted";
    case LicenceState::not_accepted:
        return "not_accepted";
    case LicenceState::terms_changed:
        return "terms_changed";
    }
    return "not_accepted";
}

/// Keeps acceptances in the file, or in the one the command line and the program share; the
/// advice in messages names the functions of this module.
void use_licence_file(const std::optional<std::filesystem::path>& file) {
    const std::filesystem::path path = file ? *file : default_licence_acceptance_file();
    set_licence_acceptance(
        {.store = path.empty() ? nullptr : std::make_shared<FileLicenceAcceptanceStore>(path),
         .how_to_accept = "Read it with starbench.external_tool_agreement(\"{tool}\").text and, "
                          "if you accept it, accept it with "
                          "starbench.accept_external_tool_licence(\"{tool}\"); if you accepted "
                          "other terms before, pass the agreement's fingerprint as well."});
}

} // namespace

void register_external_tools(py::module_& m) {
    py::class_<ExternalToolDescription>(
        m, "ExternalTool",
        "An external tool: a program of other authors that bridges run as a separate process. "
        "Starbench neither contains nor installs it.")
        .def_property_readonly(
            "identifier", [](const ExternalToolDescription& tool) { return tool.identifier; },
            "The identifier, such as 'graxpert'.")
        .def_property_readonly(
            "name", [](const ExternalToolDescription& tool) { return tool.name; },
            "The tool's name, such as 'GraXpert'.")
        .def_property_readonly(
            "origin", [](const ExternalToolDescription& tool) { return tool.origin; },
            "Where the tool comes from and under which terms.")
        .def_property_readonly(
            "website", [](const ExternalToolDescription& tool) { return tool.website; },
            "The tool's web site.")
        .def_property_readonly(
            "environment_variable",
            [](const ExternalToolDescription& tool) { return tool.environment_variable; },
            "The environment variable that can hold the path of its program.")
        .def_property_readonly(
            "program_names",
            [](const ExternalToolDescription& tool) { return string_tuple(tool.program_names); },
            "File names of its program that are looked for on PATH.")
        .def_property_readonly(
            "usual_locations",
            [](const ExternalToolDescription& tool) { return path_tuple(tool.usual_locations); },
            "Where the tool's installers put its program on this operating system.")
        .def("__repr__", [](const ExternalToolDescription& tool) {
            return "<starbench.ExternalTool " + tool.identifier + ">";
        });

    py::class_<ExternalToolStatus>(m, "ExternalToolStatus",
                                   "What is known about an external tool on this computer.")
        .def_property_readonly(
            "identifier", [](const ExternalToolStatus& status) { return status.identifier; },
            "The identifier of the tool.")
        .def_property_readonly(
            "found", [](const ExternalToolStatus& status) { return status.found; },
            "Whether its program was found; its bridges can run only then.")
        .def_property_readonly(
            "program",
            [](const ExternalToolStatus& status) -> std::optional<std::string> {
                if (status.program.empty()) {
                    return std::nullopt;
                }
                return path_text(status.program);
            },
            "The program found, or the path set that is not usable; None if neither.")
        .def_property_readonly(
            "source", [](const ExternalToolStatus& status) { return source_name(status.source); },
            "How the program was found: 'setting', 'environment', 'search_path', "
            "'usual_location' or 'none'.")
        .def_property_readonly(
            "problem", [](const ExternalToolStatus& status) { return status.problem; },
            "When not found: why, what to install and where to set the path; else ''.")
        .def_property_readonly(
            "version", [](const ExternalToolStatus& status) { return status.version; },
            "The version the program reported when it was last probed; None if not probed.")
        .def_property_readonly(
            "notes", [](const ExternalToolStatus& status) { return string_tuple(status.notes); },
            "Further facts the probe learnt, such as the licence state of products.")
        .def_property_readonly(
            "probe_problem", [](const ExternalToolStatus& status) { return status.probe_problem; },
            "Why the last probe failed; '' if it did not.")
        .def("__repr__", [](const ExternalToolStatus& status) {
            return "<starbench.ExternalToolStatus " + status.identifier +
                   (status.found ? " found: " + path_text(status.program) : " not found") + ">";
        });

    m.def(
        "external_tools",
        [] {
            py::list list;
            for (const ExternalToolDescription& tool : external_tools()) {
                list.append(py::cast(tool, py::return_value_policy::copy));
            }
            return py::tuple(list);
        },
        "The external tools that bridges can run, as a tuple of ExternalTool.");
    m.def(
        "external_tool_status",
        [](const std::string& identifier) {
            check_tool(identifier);
            return external_tool_status(identifier);
        },
        py::arg("identifier"),
        "Finds the program of a tool without running it: its setting, its environment variable "
        "STARBENCH_<TOOL>, then PATH and the usual places. KeyError for an unknown tool.");
    m.def("probe_external_tool", &probe, py::arg("identifier"),
          "Finds the program of a tool and runs its version command (at most two minutes); the "
          "status holds the version. KeyError for an unknown tool.");
    m.def(
        "set_external_tool_path",
        [](const std::string& identifier, const std::optional<std::filesystem::path>& program) {
            check_tool(identifier);
            set_external_tool_path(identifier, program.value_or(std::filesystem::path()));
        },
        py::arg("identifier"), py::arg("program"),
        "Sets the program of a tool, the path of its executable file, for this process; None "
        "removes the setting. KeyError for an unknown tool.");
    m.def(
        "external_tool_path",
        [](const std::string& identifier) -> std::optional<std::string> {
            check_tool(identifier);
            const std::filesystem::path path = external_tool_path(identifier);
            if (path.empty()) {
                return std::nullopt;
            }
            return path_text(path);
        },
        py::arg("identifier"),
        "The program set with set_external_tool_path; None if none. KeyError for an unknown "
        "tool.");
    m.def(
        "set_skyshot_index",
        [](const std::optional<std::filesystem::path>& folder) {
            set_skyshot_index(folder.value_or(std::filesystem::path()));
        },
        py::arg("folder"),
        "Sets the folder of the index of Skyshot, the blind solver of solve, for this process; "
        "None removes the setting, so that the environment variable STARBENCH_SKYSHOT_INDEX "
        "decides.");
    m.def(
        "skyshot_index",
        []() -> std::optional<std::string> {
            const std::filesystem::path folder = skyshot_index();
            if (folder.empty()) {
                return std::nullopt;
            }
            return path_text(folder);
        },
        "The folder of Skyshot's index that solve uses: the one set with set_skyshot_index, "
        "else the environment variable STARBENCH_SKYSHOT_INDEX; None if neither is set.");
    m.def("set_external_tool_discovery", &set_external_tool_discovery, py::arg("on"),
          "Turns the search for programs on PATH and in the usual places on or off.");
    m.def("external_tool_discovery", &external_tool_discovery,
          "Whether programs are searched on PATH and in the usual places.");
    m.def("set_external_time_limit", &set_external_time_limit, py::arg("seconds"),
          "Sets the longest a bridge lets its program run, in seconds; 0 for no limit. "
          "ValueError for a negative or non-finite value.");
    m.def("external_time_limit", &external_time_limit,
          "The longest a bridge lets its program run, in seconds; 0 for no limit.");
    m.def(
        "unavailable_reason",
        [](const std::string& identifier) -> std::optional<std::string> {
            const Process* process = find_process(identifier);
            if (process == nullptr) {
                throw py::key_error("there is no process '" + identifier + "'");
            }
            return process->unavailable_reason();
        },
        py::arg("identifier"),
        "Why a process cannot run on this computer now, or None if it can. Only bridges to "
        "external tools can be unavailable: while their program is not found, and for StarNet2 "
        "and DeepSNR while their licence agreement is not accepted. KeyError for an unknown "
        "process.");

    // Licence agreements that must be accepted before a tool runs
    // (starbench/external_tool_licences.h).
    py::class_<ExternalToolAgreement>(
        m, "ExternalToolAgreement",
        "The installed or explicitly selected licence agreement of an external tool.")
        .def_property_readonly(
            "identifier",
            [](const ExternalToolAgreement& agreement) { return agreement.identifier; },
            "The identifier of the tool.")
        .def_property_readonly(
            "program",
            [](const ExternalToolAgreement& agreement) { return optional_path(agreement.program); },
            "The program found for the tool; None if none was found.")
        .def_property_readonly(
            "file",
            [](const ExternalToolAgreement& agreement) { return optional_path(agreement.file); },
            "The file of the agreement, or None if no file was selected or identified.")
        .def_property_readonly(
            "suggestion",
            [](const ExternalToolAgreement& agreement) {
                return optional_path(agreement.suggestion);
            },
            "A possible agreement in a shared folder. Check before selecting it explicitly.")
        .def_property_readonly(
            "searched",
            [](const ExternalToolAgreement& agreement) { return path_tuple(agreement.searched); },
            "The folders in which the agreement was looked for, in order.")
        .def_property_readonly(
            "text", [](const ExternalToolAgreement& agreement) { return agreement.text; },
            "The full text of the agreement; '' if none was found.")
        .def_property_readonly(
            "fingerprint",
            [](const ExternalToolAgreement& agreement) { return agreement.fingerprint; },
            "Hash of the agreement, also bound to the program for manually selected files. "
            "Empty without a readable agreement.")
        .def_property_readonly(
            "problem", [](const ExternalToolAgreement& agreement) { return agreement.problem; },
            "Why the agreement or the program could not be read; '' if nothing went wrong.")
        .def("__repr__", [](const ExternalToolAgreement& agreement) {
            return "<starbench.ExternalToolAgreement " + agreement.identifier + " " +
                   (agreement.file.empty() ? std::string("(no file)") : path_text(agreement.file)) +
                   ">";
        });

    py::class_<ExternalToolLicence>(
        m, "ExternalToolLicence",
        "Where the acceptance of an external tool's licence agreement stands.")
        .def_property_readonly(
            "identifier", [](const ExternalToolLicence& licence) { return licence.identifier; },
            "The identifier of the tool.")
        .def_property_readonly(
            "state", [](const ExternalToolLicence& licence) { return state_name(licence.state); },
            "'not_needed' (the tool needs no acceptance), 'no_program' (its program is not "
            "found), 'accepted', 'not_accepted' or 'terms_changed' (accepted, but the agreement "
            "has changed since).")
        .def_property_readonly(
            "agreement", [](const ExternalToolLicence& licence) { return licence.agreement; },
            "The agreement as it is now (ExternalToolAgreement).")
        .def_property_readonly(
            "accepted_on",
            [](const ExternalToolLicence& licence) -> std::optional<std::string> {
                if (!licence.acceptance) {
                    return std::nullopt;
                }
                return licence.acceptance->date;
            },
            "The day of the recorded acceptance (YYYY-MM-DD), also when the terms changed since; "
            "None if none is recorded.")
        .def_property_readonly(
            "accepted_fingerprint",
            [](const ExternalToolLicence& licence) -> std::optional<std::string> {
                if (!licence.acceptance) {
                    return std::nullopt;
                }
                return licence.acceptance->fingerprint;
            },
            "The fingerprint of the agreement that was accepted; None if none is recorded.")
        .def_property_readonly(
            "problem", [](const ExternalToolLicence& licence) { return licence.problem; },
            "For 'not_accepted' and 'terms_changed': why the tool does not run and how to "
            "accept; else ''.")
        .def("__repr__", [](const ExternalToolLicence& licence) {
            return "<starbench.ExternalToolLicence " + licence.identifier + " " +
                   state_name(licence.state) + ">";
        });

    m.def(
        "external_tool_agreement",
        [](const std::string& identifier, const std::optional<std::filesystem::path>& file) {
            check_tool(identifier);
            return external_tool_agreement(identifier, file.value_or(std::filesystem::path{}));
        },
        py::arg("identifier"), py::arg("agreement_file") = py::none(),
        "Read the original agreement to show the user. An explicit agreement_file overrides a "
        "saved choice or product-specific file. A file in a shared folder is only a suggestion. "
        "KeyError for an unknown tool.");
    m.def(
        "external_tool_licence",
        [](const std::string& identifier) {
            check_tool(identifier);
            return external_tool_licence(identifier);
        },
        py::arg("identifier"),
        "Whether the licence agreement of a tool has been accepted (ExternalToolLicence). "
        "StarNet2 and DeepSNR run only after it has. KeyError for an unknown tool.");
    m.def(
        "accept_external_tool_licence",
        [](const std::string& identifier, const std::optional<std::string>& fingerprint,
           const std::optional<std::filesystem::path>& file) {
            check_tool(identifier);
            const auto agreement =
                external_tool_agreement(identifier, file.value_or(std::filesystem::path{}));
            if (fingerprint && *fingerprint != agreement.fingerprint) {
                throw std::runtime_error("The licence agreement of " +
                                         find_external_tool(identifier)->name +
                                         " is not the one with this fingerprint now; read it "
                                         "again before accepting it.");
            }
            // A script that repeats its call must not accept terms that nobody was shown.
            const auto accepted = external_tool_licence(identifier).acceptance;
            if (!fingerprint && accepted && !agreement.fingerprint.empty() &&
                accepted->fingerprint != agreement.fingerprint) {
                throw std::runtime_error("The licence agreement of " +
                                         find_external_tool(identifier)->name +
                                         " is not the one accepted on " + accepted->date +
                                         "; read it as it is now and pass its fingerprint to "
                                         "accept it.");
            }
            accept_external_tool_licence(agreement);
        },
        py::arg("identifier"), py::arg("fingerprint") = py::none(),
        py::arg("agreement_file") = py::none(),
        "Records that the user has read and accepted the licence agreement of the tool as "
        "external_tool_agreement gives it now, with today's date. Calling it states the user's "
        "acceptance of those terms. Pass the same agreement_file if one was selected. "
        "Call it only when the user has read the agreement and "
        "accepted it, never on the user's behalf. With fingerprint, only that agreement is "
        "accepted (the one that was shown); it is required when other terms were accepted "
        "before. The acceptance is kept in the file of "
        "licence_acceptance_file(), which the command line and the graphical program share. "
        "ValueError for a tool that needs no acceptance, RuntimeError when the program is not "
        "found, the agreement has changed or the file cannot be written, KeyError for an "
        "unknown tool.");
    m.def(
        "withdraw_external_tool_licence",
        [](const std::string& identifier) {
            check_tool(identifier);
            withdraw_external_tool_licence(identifier);
        },
        py::arg("identifier"),
        "Removes the acceptance of a tool's licence agreement, so that the tool does not run "
        "until it is accepted again. KeyError for an unknown tool.");
    m.def(
        "set_licence_acceptance_file",
        [](const std::optional<std::filesystem::path>& file) { use_licence_file(file); },
        py::arg("file"),
        "Keeps acceptances of licence agreements in this file for this process; None goes back "
        "to the file the command line and the graphical program share.");
    m.def(
        "licence_acceptance_file",
        []() -> std::optional<std::string> {
            const auto* store =
                dynamic_cast<const FileLicenceAcceptanceStore*>(licence_acceptance().store.get());
            if (store == nullptr) {
                return std::nullopt;
            }
            return path_text(store->file());
        },
        "The file in which acceptances of licence agreements are kept; None if there is none "
        "(no home folder).");
    use_licence_file(std::nullopt);
}

} // namespace starbench::python
