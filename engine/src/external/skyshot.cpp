// SPDX-License-Identifier: GPL-3.0-or-later

// Blind solving with Skyshot (starbench/blind_solver.h gives the command line it relies on and
// what is taken from its answer).
//
// The stars go to the program as a StarField document in a new exchange folder (exchange.h);
// the program runs as the bridges run theirs (subprocess.h: no shell, its group ended with it,
// the cancel flag followed); its JSON answer on standard output is read with json.h. Nothing of
// its output is trusted beyond what is checked here: a position must have a finite right
// ascension, a declination from -90 to 90 and a positive scale.

#include <starbench/blind_solver.h>

#include "external/bridge.h"
#include "external/exchange.h"
#include "external/json.h"
#include "external/subprocess.h"
#include "external/tool_registry.h"

#include <starbench/external_tools.h>
#include <starbench/process.h>
#include <starbench/star_measurement.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <cwchar>
#endif

namespace starbench {

namespace {

constexpr std::string_view tool = "skyshot";
constexpr const char* index_variable = "STARBENCH_SKYSHOT_INDEX";
/// The time the program gets beyond its deadline to map its index and read its input, and the
/// position error of a star that the measurement gives none for, in pixels.
constexpr std::chrono::milliseconds start_allowance{60000};
constexpr double least_sigma = 0.05;
constexpr double most_sigma = 2.0;

struct IndexSetting {
    std::mutex mutex;
    std::filesystem::path folder;
};

IndexSetting& index_setting() {
    static IndexSetting instance;
    return instance;
}

std::filesystem::path environment_index() {
#if defined(_WIN32) && defined(__MINGW32__)
    // MinGW's import library of msvcrt.dll has no _wdupenv_s (as in tool_registry.cpp).
    const wchar_t* found = _wgetenv(L"STARBENCH_SKYSHOT_INDEX");
    return found != nullptr && *found != L'\0' ? std::filesystem::path(found)
                                               : std::filesystem::path();
#elif defined(_WIN32)
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, L"STARBENCH_SKYSHOT_INDEX") != 0 || value == nullptr) {
        return {};
    }
    std::filesystem::path result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(index_variable);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
#endif
}

/// A number for the JSON document: the fewest digits that give it back, in the C locale.
std::string json_number(double value) { return detail::argument_text(value); }

/// The StarField document of the stars, the brightest first: positions in pixels as measure_stars
/// gives them (the centre of the top left pixel at (0.5, 0.5), see starbench/blind_solver.h), the
/// flux, and the error of the position from the star's size over its signal to noise (the
/// centroid of a Gaussian profile is known to about its sigma over the signal to noise), limited
/// to least_sigma to most_sigma pixels.
std::string star_field(const StarMeasurement& stars) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << "{\"width\":" << stars.width << ",\"height\":" << stars.height << ",\"stars\":[";
    std::size_t written = 0;
    for (const MeasuredStar& star : stars.stars) {
        if (written == most_blind_stars) {
            break;
        }
        if (!std::isfinite(star.x) || !std::isfinite(star.y)) {
            continue;
        }
        const double flux =
            std::isfinite(star.flux) && star.flux > 0.0
                ? star.flux
                : (std::isfinite(star.amplitude) && star.amplitude > 0.0 ? star.amplitude : 1.0);
        double sigma = star.fwhm / 2.3548 / star.signal_to_noise;
        if (!std::isfinite(sigma)) {
            sigma = 0.5;
        }
        sigma = std::clamp(sigma, least_sigma, most_sigma);
        text << (written == 0 ? "" : ",") << "{\"x\":" << json_number(star.x)
             << ",\"y\":" << json_number(star.y) << ",\"flux\":" << json_number(flux)
             << ",\"sigma\":" << json_number(sigma) << "}";
        ++written;
    }
    text << "]}";
    return text.str();
}

BlindSolveResult outcome(BlindSolveStatus status, std::string message) {
    BlindSolveResult result;
    result.status = status;
    result.message = std::move(message);
    return result;
}

/// The words of a status of Skyshot that is not "solved".
std::string unsolved_words(std::string_view status) {
    if (status == "unsolved") {
        return "it found no position for the stars";
    }
    if (status == "timeout") {
        return "it found no position within its time";
    }
    if (status == "ambiguous") {
        return "it found two positions that it could not tell apart";
    }
    if (status == "invalid_input") {
        return "it did not accept the stars it was given";
    }
    if (status == "cancelled") {
        return "it stopped before it found a position";
    }
    return "it reported \"" + std::string(status) + "\"";
}

} // namespace

std::string_view blind_solve_status_identifier(BlindSolveStatus status) noexcept {
    switch (status) {
    case BlindSolveStatus::found:
        return "found";
    case BlindSolveStatus::unavailable:
        return "unavailable";
    case BlindSolveStatus::not_found:
        return "not_found";
    case BlindSolveStatus::cancelled:
        return "cancelled";
    case BlindSolveStatus::failed:
        return "failed";
    }
    return "failed";
}

void set_skyshot_index(const std::filesystem::path& folder) {
    IndexSetting& setting = index_setting();
    const std::lock_guard lock(setting.mutex);
    setting.folder = folder;
}

std::filesystem::path skyshot_index_setting() {
    IndexSetting& setting = index_setting();
    const std::lock_guard lock(setting.mutex);
    return setting.folder;
}

std::filesystem::path skyshot_index() {
    std::filesystem::path folder = skyshot_index_setting();
    return folder.empty() ? environment_index() : folder;
}

namespace {

// Skyshot runs in the exchange folder. Resolve the index in the caller's directory and
// pass the same path we checked, even if the setting changes during the probe.
std::optional<std::string> check_skyshot(std::filesystem::path& index) {
    const ExternalToolStatus status = external_tool_status(tool);
    if (!status.found) {
        return status.problem;
    }
    index = skyshot_index();
    if (index.empty()) {
        return std::string("No folder of Skyshot's index is set. Download its index (the \"full\" "
                           "index, or DEEP for narrow fields) from skyshot.app and set its folder "
                           "in Edit › Settings › External Tools, with --skyshot-index on the "
                           "command line, starbench.set_skyshot_index in Python, or the "
                           "environment variable ") +
               index_variable + ".";
    }
    std::error_code error;
    const auto absolute = std::filesystem::absolute(index, error);
    if (error || !std::filesystem::is_directory(absolute, error)) {
        return "The folder of Skyshot's index, " + detail::path_argument(index) +
               ", does not exist or is not a folder.";
    }
    index = absolute;
    return std::nullopt;
}

} // namespace

std::optional<std::string> skyshot_unavailable_reason() {
    std::filesystem::path index;
    return check_skyshot(index);
}

BlindSolveResult skyshot_blind_solve(const StarMeasurement& stars,
                                     const BlindSolveRequest& request) {
    std::filesystem::path index;
    if (const auto reason = check_skyshot(index)) {
        return outcome(BlindSolveStatus::unavailable, *reason);
    }
    ExternalToolStatus status = external_tool_status(tool);
    if (!status.version) {
        // Its version names it in the result; the probe is kept for this program file.
        status = probe_external_tool(tool, request.cancel);
        if (!status.found) {
            return outcome(BlindSolveStatus::unavailable, status.problem);
        }
    }
    const std::string solver = status.version ? "Skyshot " + *status.version : "Skyshot";
    if (stars.stars.empty()) {
        return outcome(BlindSolveStatus::not_found, "no stars were found to give to Skyshot");
    }
    try {
        const detail::ExchangeFolder folder("skyshot");
        const std::filesystem::path field = folder.file("stars.json");
        {
            std::ofstream file(field, std::ios::binary);
            file << star_field(stars);
            if (!file.flush()) {
                return outcome(BlindSolveStatus::failed,
                               "the stars for Skyshot could not be written to " +
                                   detail::path_argument(field));
            }
        }
        detail::SubprocessRequest run;
        run.program = status.program;
        run.working_directory = folder.path();
        run.arguments = {
            "solve",         detail::path_argument(field),
            "--index",       detail::path_argument(index),
            "--deadline-ms", std::to_string(std::max<long long>(1, request.deadline.count()))};
        if (request.least_field) {
            run.arguments.push_back("--min-fov");
            run.arguments.push_back(detail::argument_text(*request.least_field));
        }
        if (request.most_field) {
            run.arguments.push_back("--max-fov");
            run.arguments.push_back(detail::argument_text(*request.most_field));
        }
        run.time_limit = request.deadline + start_allowance;
        run.cancel = request.cancel;
        // The JSON document can be long (diagnostics); all of standard output is kept.
        std::string answer;
        run.kept_bytes = 64 * 1024;
        run.line_limit = 1 << 20;
        run.on_line = [&answer](detail::OutputStream stream, std::string_view line) {
            if (stream == detail::OutputStream::standard_output && answer.size() < (8u << 20)) {
                answer += line;
                answer += '\n';
            }
        };
        if (request.progress) {
            request.progress("Running " + solver + " with " +
                             std::to_string(std::min(stars.stars.size(), most_blind_stars)) +
                             " stars");
        }
        const detail::SubprocessResult ended = detail::run_subprocess(run);
        switch (ended.end) {
        case detail::SubprocessEnd::cancelled:
            return outcome(BlindSolveStatus::cancelled, "the blind solve was cancelled");
        case detail::SubprocessEnd::time_limit:
            return outcome(BlindSolveStatus::not_found,
                           solver + " did not end within its time and was stopped");
        case detail::SubprocessEnd::signalled:
            return outcome(BlindSolveStatus::failed, solver + " ended unexpectedly (signal " +
                                                         std::to_string(ended.signal) + ")");
        case detail::SubprocessEnd::exited:
            break;
        }
        if (ended.exit_code != 0 && ended.exit_code != 1) {
            const std::string messages = detail::last_messages(ended);
            return outcome(BlindSolveStatus::failed, solver + " failed (exit code " +
                                                         std::to_string(ended.exit_code) + ")" +
                                                         (messages.empty() ? "" : ": " + messages));
        }
        const auto document = detail::parse_json(answer);
        const detail::JsonValue* version = document ? document->member("schema_version") : nullptr;
        const detail::JsonValue* solution = document ? document->member("solution") : nullptr;
        if (version == nullptr || version->number() != 1.0 || solution == nullptr) {
            return outcome(BlindSolveStatus::failed,
                           solver + " gave an answer that Starbench does not read (it reads the "
                                    "JSON of schema_version 1)");
        }
        const detail::JsonValue* state = solution->member("status");
        const std::string said =
            state != nullptr && state->string() != nullptr ? *state->string() : std::string();
        if (said != "solved") {
            return outcome(said == "cancelled" ? BlindSolveStatus::cancelled
                                               : BlindSolveStatus::not_found,
                           solver + ": " + unsolved_words(said));
        }
        const auto number = [solution](std::string_view name) -> std::optional<double> {
            const detail::JsonValue* value = solution->member(name);
            const auto found = value != nullptr ? value->number() : std::nullopt;
            return found && std::isfinite(*found) ? found : std::nullopt;
        };
        const auto ra = number("ra");
        const auto dec = number("dec");
        const auto scale = number("scale_arcsec");
        if (!ra || !dec || !scale || std::abs(*dec) > 90.0 || *scale <= 0.0) {
            return outcome(BlindSolveStatus::failed,
                           solver + " reported a solution without a valid centre and scale");
        }
        BlindPosition position;
        position.centre = {std::fmod(std::fmod(*ra, 360.0) + 360.0, 360.0), *dec};
        position.pixel_scale = *scale;
        position.field_width =
            number("fov_width_deg").value_or(*scale * static_cast<double>(stars.width) / 3600.0);
        position.matched =
            static_cast<std::size_t>(std::max(0.0, number("n_matches").value_or(0.0)));
        position.solver = solver;
        BlindSolveResult result;
        result.status = BlindSolveStatus::found;
        result.message =
            solver + " found the position with " + std::to_string(position.matched) + " stars";
        result.position = std::move(position);
        return result;
    } catch (const detail::SubprocessError& error) {
        return outcome(BlindSolveStatus::failed, error.what());
    } catch (const ProcessError& error) {
        return outcome(BlindSolveStatus::failed, error.what());
    }
}

} // namespace starbench
