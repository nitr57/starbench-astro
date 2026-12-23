// SPDX-License-Identifier: GPL-3.0-or-later

// A stand-in for the external tools that bridges run, for tests that must not depend on the real
// programs. It is none of them and contains nothing of them: it understands the command lines the
// bridges build (as their documentation describes them), reads the input image and writes a result
// with a known change, and can misbehave on request.
//
// Which tool it plays follows from its arguments:
//     <input> -cli -cmd <command> -output <name> ...      GraXpert
//     --input <input> --output <output> --model <m> ...   DeepSNR
//     --input <input> --output <output> ...               StarNet2
//     -d <directory> -s <script>                          Siril
//     sxt|nxt|bxt <input> -o <output> --json ...           the RC-Astro command line
//     solve <stars.json> --index <folder> ...             Skyshot
//     -v | --version | --json                             a version probe
//     --fake <action>...                                  plain actions for tests of the
//                                                         subprocess layer (see run_actions)
//
// The result of a tool is 0.5 x input + 0.25 for every sample; a stars image (StarNet2 --mask or
// --unscreen, StarXTerminator --difference) is 0.5 x input. As DeepSNR it refuses what DeepSNR
// refuses (an image under 512 x 512 pixels, a mono image or one of equal planes for model 1,
// NaN, samples outside 0..1 without --linear, an odd stride, the settings of the stretch without
// --linear) with an error event as DeepSNR prints it and the exit code 255. Playing the RC-Astro
// command line, its licence covers the model versions 4, 3.1 and 2 of bxt, 3 and 2 of nxt and 11
// and 10 of sxt (its products document lists them), and it refuses another --ml-version, options
// that conflict with lunar/planetary mode and the strengths of two combinations of nxt's
// separations with an error event and the exit code 1. The environment variable
// STARBENCH_FAKE_TOOL holds comma-separated options:
//     progress          print progress in the tool's form (several steps)
//     sleep=<ms>        wait this long before writing the result
//     fail=<code>       print an error message in the tool's form and exit with the code
//     silent_fail=<code> exit with the code without an error message (GraXpert)
//     crash             end by a signal (abort)
//     garbage           write bytes that are no image as the result
//     wrong_size        write a result one pixel narrower than the input
//     invalid           write a result with one sample without a value and one infinite
//     no_output         exit with 0 without writing a result
//     ignore_term       ignore SIGTERM (Linux, macOS)
//     grandchild=<file> start a grandchild that sleeps for a minute; write its process id to the
//                       file
//     count=<file>      append a line to the file at every run
//     args=<file>       write the arguments, one per line, to the file (Siril: and a line
//                       "command: <the command of the script>")
//     unlicensed        the RC-Astro products report an invalid licence
//     legacy_sxt        advertise and accept only --stars for the difference image
//     no_stars_file     write the starless image only and say on standard error that the stars
//                       image could not be written; exit with 0
//     no_schema         return an unreadable StarXTerminator parameter document
//     unresolved_sxt    echo zero instead of the selected model version
//     model_event       report the running model in a StarXTerminator event
//     out_of_memory     fail for want of graphics memory as a model runtime words it: the
//                       RC-Astro command line in an error event, the others on standard error;
//                       exit with 1 (out_of_memory=0: with 0, without a result)
//     position=<ra>:<dec>:<scale>  playing Skyshot: report this solution (degrees, degrees,
//                       arcseconds per pixel); without it, Skyshot finds nothing (exit code 1)
//     status=<status>   playing Skyshot: report this status of the solution instead, exit 1
//     stars=<file>      playing Skyshot: copy the stars it was given to the file
//     garbage           (also) playing Skyshot: print words that are no JSON on standard output

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {

using Options = std::map<std::string, std::string, std::less<>>;

// Text is UTF-8 everywhere in this program, as in the engine. On Windows the arguments and the
// environment are therefore taken as wide characters and converted (the narrow ones would be in
// the code page of the system, which cannot hold every character), paths are made from UTF-8
// text, and the standard streams are binary, so that a line feed stays one.

/// The path that the UTF-8 text names.
std::filesystem::path path_of(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

/// The path as UTF-8 text.
std::string text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

#ifdef _WIN32
std::string narrow(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                          size, nullptr, nullptr);
    return result;
}

std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                          size);
    return result;
}
#endif

/// The value of an environment variable, or nothing if it is not set.
std::optional<std::string> environment_value(const char* name) {
#ifdef _WIN32
    const std::wstring wide_name = widen(name);
    ::SetLastError(ERROR_SUCCESS);
    const DWORD size = ::GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
    if (size == 0) {
        // Not set, or set to nothing.
        return ::GetLastError() == ERROR_ENVVAR_NOT_FOUND ? std::nullopt
                                                          : std::optional<std::string>("");
    }
    std::wstring value(size, L'\0');
    value.resize(::GetEnvironmentVariableW(wide_name.c_str(), value.data(), size));
    return narrow(value);
#else
    const char* value = std::getenv(name);
    return value == nullptr ? std::nullopt : std::optional<std::string>(value);
#endif
}

Options read_options() {
    Options options;
    const std::optional<std::string> text = environment_value("STARBENCH_FAKE_TOOL");
    if (!text) {
        return options;
    }
    std::stringstream stream(*text);
    std::string item;
    while (std::getline(stream, item, ',')) {
        const auto equals = item.find('=');
        if (equals == std::string::npos) {
            options[item] = "";
        } else {
            options[item.substr(0, equals)] = item.substr(equals + 1);
        }
    }
    return options;
}

std::filesystem::path self_path;

void sleep_milliseconds(long long milliseconds) {
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

/// Starts this program again as "--fake --sleep 60000" and returns its process id.
long long start_grandchild() {
#ifdef _WIN32
    std::wstring command = L"\"" + self_path.wstring() + L"\" --fake --sleep 60000";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION information{};
    if (!::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                          nullptr, nullptr, &startup, &information)) {
        return -1;
    }
    ::CloseHandle(information.hThread);
    ::CloseHandle(information.hProcess);
    return static_cast<long long>(information.dwProcessId);
#else
    std::string program = self_path.string();
    std::string fake = "--fake";
    std::string sleep = "--sleep";
    std::string duration = "60000";
    std::vector<char*> argv{program.data(), fake.data(), sleep.data(), duration.data(), nullptr};
    pid_t pid = 0;
    if (::posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv.data(), environ) != 0) {
        return -1;
    }
    return static_cast<long long>(pid);
#endif
}

/// The options that apply to every run, before the tool's work.
void common_start(const Options& options, const std::vector<std::string>& arguments) {
    if (const auto found = options.find("count"); found != options.end()) {
        std::ofstream(path_of(found->second), std::ios::app) << "run\n";
    }
    if (const auto found = options.find("args"); found != options.end()) {
        std::ofstream file(path_of(found->second), std::ios::binary);
        for (const std::string& argument : arguments) {
            file << argument << '\n';
        }
    }
#ifndef _WIN32
    if (options.contains("ignore_term")) {
        std::signal(SIGTERM, SIG_IGN);
    }
#endif
    if (const auto found = options.find("grandchild"); found != options.end()) {
        std::ofstream(path_of(found->second)) << start_grandchild() << '\n';
    }
}

/// Writes the result of an input: 0.5 x input + offset, or what the options ask for instead.
void write_result(const std::filesystem::path& input, const std::filesystem::path& output,
                  float offset, const Options& options) {
    if (const auto found = options.find("sleep"); found != options.end()) {
        sleep_milliseconds(std::stoll(found->second));
    }
    if (options.contains("crash")) {
        std::abort();
    }
    if (options.contains("no_output")) {
        return;
    }
    if (options.contains("garbage")) {
        std::ofstream(output, std::ios::binary) << "this is not an image";
        return;
    }
    const starbench::Image image = starbench::load_image(input);
    const std::size_t width = options.contains("wrong_size") ? image.width() - 1 : image.width();
    starbench::Image result(width, image.height(), image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                result.at(x, y, c) = 0.5F * image.at(x, y, c) + offset;
            }
        }
    }
    if (options.contains("invalid")) {
        result.at(2, 3, 0) = std::numeric_limits<float>::quiet_NaN();
        result.at(4, 3, 0) = std::numeric_limits<float>::infinity();
    }
    starbench::save_image(result, output);
}

std::optional<std::string> value_after(const std::vector<std::string>& arguments,
                                       std::string_view flag) {
    for (std::size_t i = 0; i + 1 < arguments.size(); ++i) {
        if (arguments[i] == flag) {
            return arguments[i + 1];
        }
    }
    return std::nullopt;
}

bool has(const std::vector<std::string>& arguments, std::string_view flag) {
    for (const std::string& argument : arguments) {
        if (argument == flag) {
            return true;
        }
    }
    return false;
}

int fail_code(const Options& options) {
    const auto found = options.find("fail");
    return found == options.end() ? 0 : std::stoi(found->second);
}

int play_graxpert(const std::vector<std::string>& arguments, const Options& options) {
    std::cerr << "2026-01-01 12:00:00,000 MainProcess root INFO Starting\n";
    if (options.contains("progress")) {
        std::cerr << "2026-01-01 12:00:01,000 MainProcess root INFO Progress 50%\n";
    }
    if (const auto silent = options.find("silent_fail"); silent != options.end()) {
        return std::stoi(silent->second);
    }
    if (const int code = fail_code(options); code != 0) {
        std::cerr << "2026-01-01 12:00:02,000 MainProcess root ERROR The model could not be "
                     "loaded\n";
        return code;
    }
    const auto output = value_after(arguments, "-output");
    if (!output) {
        std::cerr << "no -output\n";
        return 2;
    }
    write_result(path_of(arguments.front()), path_of(*output + ".fits"), 0.25F, options);
    return 0;
}

int play_starnet(const std::vector<std::string>& arguments, const Options& options) {
    const bool machine = has(arguments, "--machine-progress");
    if (options.contains("progress") && machine) {
        for (const int percent : {10, 40, 70}) {
            // The fields of version 2.6.2.
            std::cerr << "{\"schema\":\"starnetastro.cli.progress.v1\",\"event\":\"progress\","
                         "\"stage\":\"inference\",\"current\":"
                      << percent / 10 << ",\"total\":10,\"percent\":" << percent << ".0}\n";
        }
    }
    if (const int code = fail_code(options); code != 0) {
        if (machine) {
            std::cerr
                << "{\"event\":\"error\",\"message\":\"the input is not supported (RGBA)\"}\n";
        }
        return code;
    }
    const auto input = value_after(arguments, "--input");
    const auto output = value_after(arguments, "--output");
    if (!input || !output) {
        return 2;
    }
    write_result(path_of(*input), path_of(*output), 0.25F, options);
    for (const char* flag : {"--mask", "--unscreen"}) {
        if (const auto stars = value_after(arguments, flag)) {
            write_result(path_of(*input), path_of(*stars), 0.0F, options);
        }
    }
    return 0;
}

std::string json_text(std::string_view text) {
    std::string result = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            result += '\\';
        }
        if (c == '\n') {
            result += "\\n";
        } else {
            result += c;
        }
    }
    return result + "\"";
}

/// A progress event of DeepSNR's --machine-progress, in its form.
void deepsnr_event(const char* event, int current, int total) {
    std::cerr << "{\"schema\":\"starnetastro.cli.progress.v1\",\"event\":\"" << event
              << "\",\"stage\":\"inference\",\"current\":" << current << ",\"total\":" << total
              << ",\"percent\":" << (current * 1000 / total) / 10 << '.'
              << (current * 1000 / total) % 10;
    if (std::string_view(event) == "finish") {
        std::cerr << ",\"ok\":true";
    }
    std::cerr << "}\n" << std::flush;
}

/// DeepSNR's refusal: the error and, on a further line, the program and its model, as the message
/// of an error event (or as plain lines without --machine-progress), and the exit code 255 (or
/// the one asked for).
int deepsnr_error(bool machine, std::string_view message, int code = 255) {
    const std::string detail = std::string(message) + "\nExecutable='" + text_of(self_path) +
                               "'; Model context: backend=fake";
    if (machine) {
        std::cerr << "{\"schema\":\"starnetastro.cli.progress.v1\",\"event\":\"error\","
                     "\"stage\":\"processing\",\"ok\":false,\"message\":"
                  << json_text(detail) << "}\n";
    } else {
        std::cerr << detail << '\n';
    }
    return code;
}

/// Whether the three planes of a colour image are equal, which DeepSNR takes as mono.
bool equal_planes(const starbench::Image& image) {
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const float first = image.at(x, y, 0);
            if (image.at(x, y, 1) != first || image.at(x, y, 2) != first) {
                return false;
            }
        }
    }
    return true;
}

int play_deepsnr(const std::vector<std::string>& arguments, const Options& options) {
    const bool machine = has(arguments, "--machine-progress");
    const bool linear = has(arguments, "--linear");
    if (!has(arguments, "--quiet") && machine) {
        std::cerr << "{\"schema\":\"starnetastro.cli.diagnostic.v1\",\"severity\":\"info\","
                     "\"code\":\"inference_backend\",\"message\":\"fake\"}\n";
    }
    if ((has(arguments, "--shadows-clipping") || has(arguments, "--target-background")) &&
        !linear) {
        return deepsnr_error(machine, "--shadows-clipping and --target-background require "
                                      "--linear.");
    }
    const auto model = value_after(arguments, "--model").value_or("2");
    if (model != "1" && model != "2") {
        return deepsnr_error(machine, "Model version should be 1 or 2!");
    }
    if (const auto stride = value_after(arguments, "--stride"); stride && std::stoi(*stride) % 2) {
        return deepsnr_error(machine, "Stride should be even!");
    }
    const auto input = value_after(arguments, "--input");
    const auto output = value_after(arguments, "--output");
    if (!input || !output) {
        return 2;
    }
    // The checks of the input, before any progress.
    const starbench::Image image = starbench::load_image(path_of(*input));
    if (image.width() < 512 || image.height() < 512) {
        return deepsnr_error(machine, "Image size is too small for the window!");
    }
    if (model == "1" && (image.channels() == 1 || equal_planes(image))) {
        return deepsnr_error(machine, "Model version 1 cannot be used with grayscale input. Use "
                                      "model version 2 for grayscale.");
    }
    for (const float sample : image.samples()) {
        if (!std::isfinite(sample)) {
            return deepsnr_error(machine, "FITS input contains non-finite/undefined source "
                                          "sample(s); repair the image upstream");
        }
        if (!linear && (sample < 0.0F || sample > 1.0F)) {
            return deepsnr_error(machine, "Floating-point FITS input samples must be normalized "
                                          "to [0,1].");
        }
    }
    if (const int code = fail_code(options); code != 0) {
        if (options.contains("progress") && machine) {
            deepsnr_event("start", 0, 4);
            deepsnr_event("progress", 1, 4);
        }
        return deepsnr_error(machine,
                             "Creating failed for FITS image: couldn't create the named "
                             "file",
                             code);
    }
    if (options.contains("progress") && machine) {
        // Four tiles, as DeepSNR counts them for the images of the tests at its default stride.
        deepsnr_event("start", 0, 4);
        for (int tile = 1; tile <= 4; ++tile) {
            deepsnr_event("progress", tile, 4);
        }
        deepsnr_event("finish", 4, 4);
    }
    write_result(path_of(*input), path_of(*output), 0.25F, options);
    return 0;
}

int play_siril(const std::vector<std::string>& arguments, const Options& options) {
    const auto directory = value_after(arguments, "-d");
    const auto script = value_after(arguments, "-s");
    if (!directory || !script) {
        return 2;
    }
    std::ifstream file(path_of(*script));
    std::string line;
    std::vector<std::string> lines;
    while (std::getline(file, line)) {
        lines.push_back(line);
    }
    std::cout << "log: Running script " << *script << '\n';
    // The template: requires, set32bits, load input, one command, save result.
    if (lines.size() != 5 || lines[0] != "requires 1.2.0" || lines[1] != "set32bits" ||
        lines[2] != "load input" || lines[4] != "save result") {
        std::cout << "log: unexpected script\n";
        return 3;
    }
    std::cout << "log: command: " << lines[3] << '\n';
    if (const auto found = options.find("args"); found != options.end()) {
        std::ofstream(path_of(found->second), std::ios::app) << "command: " << lines[3] << '\n';
    }
    if (const int code = fail_code(options); code != 0) {
        std::cout << "log: Error in line 4: the command failed\n";
        return code;
    }
    write_result(path_of(*directory) / "input.fits", path_of(*directory) / "result.fit", 0.25F,
                 options);
    return 0;
}

/// The model versions the licence of the fake covers per product, newest first, as its
/// products document lists them.
std::vector<std::string> covered_model_versions(std::string_view product) {
    if (product == "bxt") {
        return {"4", "3.1", "2"};
    }
    if (product == "nxt") {
        return {"3", "2"};
    }
    return {"11", "10"};
}

/// Why the RC-Astro command line refuses the options, as the integrator documentation describes
/// it (a conflict of options, a model version the licence does not cover); empty if it takes
/// them.
std::string rc_astro_refusal(const std::vector<std::string>& arguments) {
    const std::string& product = arguments[0];
    if (const auto version = value_after(arguments, "--ml-version")) {
        const auto covered = covered_model_versions(product);
        if (*version != "0" &&
            std::find(covered.begin(), covered.end(), *version) == covered.end()) {
            return "ML version " + *version + " is not covered by the license";
        }
    }
    if (product == "bxt" && has(arguments, "--lp")) {
        // The mode pins Sharpen stars and Adjust star halos to 0 and Automatic PSF off.
        const auto pinned_to_zero = [&](std::string_view flag) {
            const auto value = value_after(arguments, flag);
            return !value || *value == "0";
        };
        if (has(arguments, "--correct-only") || has(arguments, "--ansp") ||
            !pinned_to_zero("--ss") || !pinned_to_zero("--ash")) {
            return "Conflicting options: lunar/planetary mode";
        }
    }
    if (product == "nxt") {
        // The strengths of one combination of separations only: they cover the same noise.
        const std::vector<std::vector<const char*>> combinations = {
            {"--dn"},
            {"--di", "--dc"},
            {"--dhf", "--dlf"},
            {"--dihf", "--dilf", "--dchf", "--dclf"}};
        int given = 0;
        for (const auto& combination : combinations) {
            given += std::any_of(combination.begin(), combination.end(),
                                 [&](const char* flag) { return has(arguments, flag); })
                         ? 1
                         : 0;
        }
        if (given > 1) {
            return "Conflicting denoise options";
        }
    }
    return {};
}

int sxt_schema(const std::vector<std::string>& arguments, const Options& options) {
    if (options.contains("no_schema")) {
        std::cout << "invalid document\n";
        return 0;
    }
    const auto version = value_after(arguments, "--ml-version");
    if (!version || !rc_astro_refusal(arguments).empty()) {
        return 1;
    }
    const bool resolve = *version == "0" && !options.contains("unresolved_sxt");
    std::cout << "{\"key\":\"sxt\",\n\"mlVersion\":" << (resolve ? "11" : *version)
              << ",\n\"parameters\":[{\"flag\":\""
              << (options.contains("legacy_sxt") ? "--stars" : "--difference") << "\"}]}\n";
    return 0;
}

int play_rc_astro(const std::vector<std::string>& arguments, const Options& options) {
    std::cout << "{\"event\":\"info\",\"topic\":\"version\",\"cliVersion\":\"9.9.9\"}\n";
    if (options.contains("unlicensed")) {
        std::cout << "{\"event\":\"error\",\"message\":\"A license is required\"}\n";
        return 77;
    }
    if (const std::string refusal = rc_astro_refusal(arguments); !refusal.empty()) {
        std::cout << "{\"event\":\"error\",\"message\":" << json_text(refusal) << "}\n";
        return 1;
    }
    if (arguments[0] == "sxt") {
        if (has(arguments, options.contains("legacy_sxt") ? "--difference" : "--stars")) {
            return 2;
        }
        if (options.contains("model_event")) {
            std::cout << R"({"event":"info","topic":"model","mlVersion":11.1})" << '\n';
        }
    }
    if (options.contains("progress")) {
        for (const double done : {12.5, 50.0, 100.0}) {
            std::cout << "{\"event\":\"progress\",\"done\":" << done << "}\n" << std::flush;
        }
    }
    if (const int code = fail_code(options); code != 0) {
        std::cout << "{\"event\":\"error\",\"message\":\"the model could not be loaded\"}\n";
        return code;
    }
    const auto output = value_after(arguments, "-o");
    if (arguments.size() < 2 || !output) {
        return 2;
    }
    const std::filesystem::path input = path_of(arguments[1]);
    write_result(input, path_of(*output), 0.25F, options);
    std::cout << "{\"event\":\"status\",\"phase\":\"complete\",\"output\":" << json_text(*output)
              << "}\n";
    if (options.contains("no_stars_file")) {
        std::cerr << "The stars image could not be written\n";
        return 0;
    }
    if (has(arguments, "--difference") || has(arguments, "--stars")) {
        const std::filesystem::path out = path_of(*output);
        const auto suffix = has(arguments, "--difference") ? "-difference" : "-stars";
        const auto stars =
            out.parent_path() / path_of(text_of(out.stem()) + suffix + text_of(out.extension()));
        write_result(input, stars, 0.0F, options);
        std::cout << "{\"event\":\"status\",\"phase\":\"complete\",\"output\":"
                  << json_text(text_of(stars)) << "}\n";
    }
    return 0;
}

/// Plays Skyshot: answers as its JSON envelope of schema_version 1 does, from the options.
int play_skyshot(const std::vector<std::string>& arguments, const Options& options) {
    if (arguments.size() < 2 || !value_after(arguments, "--index")) {
        std::cerr << "error: the following required arguments were not provided: --index\n";
        return 2;
    }
    const std::filesystem::path input = path_of(arguments[1]);
    if (!std::filesystem::is_regular_file(input)) {
        std::cerr << "skyshot: No such file or directory (os error 2)\n";
        return 2;
    }
    if (const auto found = options.find("stars"); found != options.end()) {
        std::filesystem::copy_file(input, path_of(found->second),
                                   std::filesystem::copy_options::overwrite_existing);
    }
    if (const auto found = options.find("sleep"); found != options.end()) {
        sleep_milliseconds(std::stoll(found->second));
    }
    if (options.contains("crash")) {
        std::abort();
    }
    if (const int code = fail_code(options); code != 0) {
        std::cerr << "skyshot: the index could not be opened\n";
        return code;
    }
    if (options.contains("garbage")) {
        std::cout << "this is not JSON\n";
        return 0;
    }
    const auto position = options.find("position");
    const auto status = options.find("status");
    if (position == options.end() || status != options.end()) {
        const std::string said = status != options.end() ? status->second : "unsolved";
        std::cout << "{\n  \"schema_version\": 1,\n  \"solution\": {\n    \"status\": \"" << said
                  << "\",\n    \"ra\": null,\n    \"dec\": null,\n    \"scale_arcsec\": "
                     "null\n  },\n  \"n_stars\": 0\n}\n";
        return 1;
    }
    std::string ra = position->second;
    const auto first = ra.find(':');
    const auto second = ra.find(':', first + 1);
    const std::string dec = ra.substr(first + 1, second - first - 1);
    const std::string scale = ra.substr(second + 1);
    ra.resize(first);
    std::cout << "{\n  \"schema_version\": 1,\n  \"solution\": {\n    \"status\": \"solved\",\n"
              << "    \"ra\": " << ra << ",\n    \"dec\": " << dec
              << ",\n    \"scale_arcsec\": " << scale
              << ",\n    \"rotation_deg\": 12.5,\n    \"parity\": -1,\n    \"fov_width_deg\": 0.4,"
              << "\n    \"n_matches\": 77,\n    \"wcs\": {\"sip\": null}\n  },\n"
              << "  \"timings\": {\"total_ms\": 1.5},\n  \"n_stars\": 100\n}\n";
    return 0;
}

int probe(std::string_view flag, const Options& options) {
    if (flag == "-v") {
        std::cerr << "2026-01-01 12:00:00,000 MainProcess root INFO Starting\n";
        std::cout << "GraXpert version: 9.9.9 release: Test\n";
    } else if (flag == "--version") {
        std::cout << "fake tool v9.9.9\n";
    } else {
        const bool valid = !options.contains("unlicensed");
        std::cout << "{\"schemaVersion\":6,\"cliVersion\":\"9.9.9\",\"products\":[";
        const char* separator = "";
        for (const char* product : {"sxt", "nxt", "bxt"}) {
            std::string versions;
            for (const std::string& version : covered_model_versions(product)) {
                versions += (versions.empty() ? "" : ",") + version;
            }
            std::cout << separator << "{\"key\":\"" << product << "\",\"displayName\":\"Product "
                      << product << "\",\"mlVersions\":[" << versions
                      << "],\"license\":{\"valid\":" << (valid ? "true" : "false")
                      << ",\"message\":\"" << (valid ? "Licensed" : "A license is required")
                      << "\"}}";
            separator = ",";
        }
        std::cout << "]}\n";
    }
    return 0;
}

/// Plain actions, in order:
///     --print <text>          print the text and a line feed on standard output
///     --print-error <text>    the same on standard error
///     --print-raw <text>      print the text without a line feed
///     --print-arguments       print each argument after --fake on a line of its own, in
///                             brackets
///     --print-environment <n> print the value of the environment variable, or "(unset)"
///     --print-directory       print the working directory
///     --print-descriptors     print the open file descriptors above 2 (Linux, macOS)
///     --lines <n> <length>    print n lines of the length on standard output
///     --sleep <ms>            wait
///     --ignore-term           ignore SIGTERM (Linux, macOS)
///     --grandchild <file>     start a grandchild that sleeps a minute; write its id to the file
///     --crash                 end by abort
///     --exit <code>           end with the code
int run_actions(const std::vector<std::string>& arguments) {
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& action = arguments[i];
        const auto next = [&]() -> const std::string& {
            static const std::string empty;
            return i + 1 < arguments.size() ? arguments[++i] : empty;
        };
        if (action == "--print") {
            std::cout << next() << '\n' << std::flush;
        } else if (action == "--print-error") {
            std::cerr << next() << '\n' << std::flush;
        } else if (action == "--print-raw") {
            std::cout << next() << std::flush;
        } else if (action == "--print-arguments") {
            for (const std::string& argument : arguments) {
                std::cout << '[' << argument << "]\n";
            }
            std::cout << std::flush;
        } else if (action == "--print-environment") {
            const std::optional<std::string> value = environment_value(next().c_str());
            std::cout << value.value_or("(unset)") << '\n' << std::flush;
        } else if (action == "--print-directory") {
            std::cout << text_of(std::filesystem::current_path()) << '\n' << std::flush;
        } else if (action == "--print-descriptors") {
#ifndef _WIN32
            for (int descriptor = 3; descriptor < 1024; ++descriptor) {
                if (::fcntl(descriptor, F_GETFD) != -1) {
                    std::cout << "open " << descriptor << '\n';
                }
            }
            std::cout << "end\n" << std::flush;
#endif
        } else if (action == "--lines") {
            const long count = std::stol(next());
            const std::size_t length = std::stoul(next());
            for (long line = 0; line < count; ++line) {
                std::cout << std::string(length, static_cast<char>('a' + line % 26)) << '\n';
            }
            std::cout << std::flush;
        } else if (action == "--sleep") {
            sleep_milliseconds(std::stoll(next()));
        } else if (action == "--ignore-term") {
#ifndef _WIN32
            std::signal(SIGTERM, SIG_IGN);
#endif
        } else if (action == "--grandchild") {
            const std::string file = next();
            std::ofstream(path_of(file)) << start_grandchild() << '\n';
        } else if (action == "--crash") {
            std::abort();
        } else if (action == "--exit") {
            return std::stoi(next());
        }
    }
    return 0;
}

int run(const std::vector<std::string>& arguments) {
    const Options options = read_options();
    try {
        if (!arguments.empty() && arguments.front() == "--fake") {
            return run_actions(std::vector<std::string>(arguments.begin() + 1, arguments.end()));
        }
        if (arguments.size() == 1 &&
            (arguments[0] == "-v" || arguments[0] == "--version" || arguments[0] == "--json")) {
            return probe(arguments[0], options);
        }
        if (!arguments.empty() && arguments[0] == "sxt" && !has(arguments, "-o")) {
            return sxt_schema(arguments, options);
        }
        common_start(options, arguments);
        if (options.contains("crash") && !options.contains("sleep")) {
            std::abort();
        }
        if (const auto found = options.find("out_of_memory"); found != options.end()) {
            // As a model runtime says it when the graphics card's memory does not suffice.
            constexpr const char* words =
                "ONNX inference failed: Failed to allocate memory for requested buffer of size "
                "1073741824";
            if (!arguments.empty() &&
                (arguments[0] == "sxt" || arguments[0] == "nxt" || arguments[0] == "bxt")) {
                std::cout << "{\"event\":\"error\",\"message\":" << json_text(words) << "}\n";
            } else {
                std::cerr << words << '\n';
            }
            // out_of_memory=0: ends with exit code 0 and no result, as some runtimes do.
            return found->second == "0" ? 0 : 1;
        }
        if (arguments.size() >= 2 && arguments[1] == "-cli") {
            return play_graxpert(arguments, options);
        }
        if (has(arguments, "--input") && has(arguments, "--model")) {
            return play_deepsnr(arguments, options);
        }
        if (has(arguments, "--input")) {
            return play_starnet(arguments, options);
        }
        if (has(arguments, "-s") && has(arguments, "-d")) {
            return play_siril(arguments, options);
        }
        if (!arguments.empty() &&
            (arguments[0] == "sxt" || arguments[0] == "nxt" || arguments[0] == "bxt")) {
            return play_rc_astro(arguments, options);
        }
        if (!arguments.empty() && arguments[0] == "solve") {
            return play_skyshot(arguments, options);
        }
        std::cerr << "fake tool: arguments not understood\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "fake tool: " << error.what() << '\n';
        return 4;
    }
}

} // namespace

#ifdef _WIN32
// The wide entry point: the C runtime splits the command line into the arguments as they were
// given, whatever the code page of the system.
int wmain(int argc, wchar_t** argv) {
    static_cast<void>(_setmode(_fileno(stdout), _O_BINARY));
    static_cast<void>(_setmode(_fileno(stderr), _O_BINARY));
    self_path = std::filesystem::absolute(std::filesystem::path(argv[0]));
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.push_back(narrow(argv[i]));
    }
    return run(arguments);
}
#else
int main(int argc, char** argv) {
    self_path = std::filesystem::absolute(argv[0]);
    return run(std::vector<std::string>(argv + 1, argv + argc));
}
#endif
