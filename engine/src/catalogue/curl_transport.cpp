// SPDX-License-Identifier: GPL-3.0-or-later

// The transport of the command-line program: each request runs the curl program of the system
// (https://curl.se/docs/manpage.html), which brings HTTPS with the system's certificates and
// honours the usual proxy variables, so that the engine needs no TLS library of its own. curl is
// part of Windows 10 and later and of macOS, and is on nearly every Linux system. It runs through
// the layer that runs external tools (external/subprocess.h): with an argument vector, never a
// shell, stopped on cancellation.
//
// The command line: --disable first (so that no .curlrc adds options such as another user agent),
// --silent --show-error, --connect-timeout and --max-time, --speed-limit 1 with --speed-time for
// the longest silence (curl stops a transfer slower than a byte a second for that long, which
// covers an answer whose first byte does not come), --user-agent, the Content-Type header, the
// form as --data-raw (which takes it literally, also a leading @), --output into a temporary
// folder, and --write-out "%{http_code} %{content_type}" for the status. curl follows no
// redirection unless asked to. It is not asked for compressed answers (--compressed), which a
// curl built without zlib refuses; neither the archive nor VizieR compresses its answers.
//
// A part of a file (get_part) is a GET with --range first-last, --max-filesize at the length of
// the part (so that a server that ignored the range and sends the whole file is stopped before
// its body comes) and --dump-header into the temporary folder, whose Content-Range gives the
// length of the whole file.
//
// A page (get), such as a cutout of an all-sky survey whose parameters are in the URL, is a GET
// with the same options and no data.

#include "catalogue/gaia_archive.h"
#include "catalogue/service_chain.h"
#include "external/exchange.h"
#include "external/subprocess.h"
#include "frames/acquisition.h"
#include "text/number_text.h"

#include <starbench/process.h>
#include <starbench/star_catalogue.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace starbench {

namespace {

/// The longest a request may take, including a slow answer of the archive to a dense tile, when
/// the request sets no limits of its own.
constexpr int request_seconds = 300;

/// Whole seconds of a limit, at least one; fallback for none.
int limit_seconds(std::chrono::milliseconds limit, int fallback) {
    if (limit.count() <= 0) {
        return fallback;
    }
    return static_cast<int>(std::max<long long>(1, (limit.count() + 999) / 1000));
}

/// The text of what curl wrote to its error output last, without its prefix "curl: (28) ".
std::string curl_message(const std::vector<std::string>& lines) {
    if (lines.empty()) {
        return {};
    }
    std::string text = lines.back();
    if (text.starts_with("curl: (")) {
        const auto end = text.find(") ");
        text = end == std::string::npos ? text : text.substr(end + 2);
    }
    return text;
}

std::filesystem::path environment_path(const char* name) {
#if defined(_WIN32)
    std::wstring wide(name, name + std::char_traits<char>::length(name));
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(wide.c_str());
    return found != nullptr && *found != L'\0' ? std::filesystem::path(found)
                                               : std::filesystem::path();
#else
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, wide.c_str()) != 0 || value == nullptr) {
        return {};
    }
    std::filesystem::path result(value);
    std::free(value);
    return result;
#endif
#else
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
#endif
}

bool executable(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return false;
    }
#if defined(_WIN32)
    return true;
#else
    const auto permissions = std::filesystem::status(path, error).permissions();
    using std::filesystem::perms;
    return !error && (permissions & (perms::owner_exec | perms::group_exec | perms::others_exec)) !=
                         perms::none;
#endif
}

/// The length of the whole file from the headers that curl wrote (--dump-header): the
/// Content-Range of the last answer, "bytes 0-99/1234"; none without one.
std::optional<std::uint64_t> file_size_in_headers(const std::filesystem::path& headers) {
    std::ifstream stream(headers, std::ios::binary);
    std::optional<std::uint64_t> size;
    std::string line;
    while (std::getline(stream, line)) {
        std::string lower;
        for (const char c : line) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (lower.starts_with("http/")) {
            size.reset();
            continue;
        }
        if (!lower.starts_with("content-range:")) {
            continue;
        }
        const auto slash = line.rfind('/');
        if (slash == std::string::npos) {
            continue;
        }
        std::string digits = line.substr(slash + 1);
        while (!digits.empty() && (digits.back() == '\r' || digits.back() == ' ')) {
            digits.pop_back();
        }
        if (const auto value = detail::parse_integer(digits); value && *value >= 0) {
            size = static_cast<std::uint64_t>(*value);
        }
    }
    return size;
}

class CurlTransport final : public HttpTransport {
  public:
    explicit CurlTransport(std::filesystem::path program) : program_(std::move(program)) {}

    HttpResponse post(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        try {
            const detail::ExchangeFolder folder("catalogue");
            const std::filesystem::path output = folder.file("response");
            HttpResponse response = run(
                request.url,
                {"--header", "Content-Type: " + request.content_type, "--data-raw", request.body},
                {request.connect_limit, request.silence_limit, request.time_limit}, output, cancel);
            read_body(output, response.body);
            return response;
        } catch (const ProcessError& error) {
            // The temporary folder could not be made.
            throw CatalogueError("cannot ask " + detail::url_host(request.url) + ": " +
                                 error.what());
        }
    }

    HttpResponse get(const HttpRequest& request, const std::atomic<bool>* cancel) override {
        try {
            const detail::ExchangeFolder folder("catalogue");
            const std::filesystem::path output = folder.file("response");
            HttpResponse response = run(
                request.url, {}, {request.connect_limit, request.silence_limit, request.time_limit},
                output, cancel);
            read_body(output, response.body);
            return response;
        } catch (const ProcessError& error) {
            throw CatalogueError("cannot ask " + detail::url_host(request.url) + ": " +
                                 error.what());
        }
    }

    [[nodiscard]] bool fetches_files() const override { return true; }

    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
             const std::function<void(const TransferProgress&)>& received) override {
        try {
            const detail::ExchangeFolder folder("catalogue");
            const std::filesystem::path output = folder.file("response");
            const std::filesystem::path headers = folder.file("headers");
            const std::uint64_t last =
                request.first + std::max<std::uint64_t>(request.length, 1) - 1;
            const HttpResponse status =
                run(request.url,
                    {"--range", std::to_string(request.first) + "-" + std::to_string(last),
                     "--max-filesize", std::to_string(std::max<std::uint64_t>(request.length, 1)),
                     "--dump-header", detail::path_text(headers)},
                    {request.connect_limit, request.silence_limit, request.time_limit}, output,
                    cancel, true);
            HttpPartResponse response{status.status, status.content_type, {}, {}};
            read_body(output, response.body);
            response.file_size = file_size_in_headers(headers);
            if (received) {
                received({response.body.size(), response.body.size()});
            }
            return response;
        } catch (const ProcessError& error) {
            throw CatalogueError("cannot ask " + detail::url_host(request.url) + ": " +
                                 error.what());
        }
    }

  private:
    struct Limits {
        std::chrono::milliseconds connect;
        std::chrono::milliseconds silence;
        std::chrono::milliseconds whole;
    };

    static void read_body(const std::filesystem::path& output, std::string& body) {
        std::ifstream stream(output, std::ios::binary);
        if (stream) {
            body.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        }
    }

    /// Runs curl for the URL with the options of the request, the answer's body into output;
    /// the status and content type.
    HttpResponse run(const std::string& url, const std::vector<std::string>& options,
                     const Limits& limits, const std::filesystem::path& output,
                     const std::atomic<bool>* cancel, bool part = false) {
        const std::string host = detail::url_host(url);
        const int whole = limit_seconds(limits.whole, request_seconds);
        detail::SubprocessRequest subprocess;
        subprocess.program = program_;
        subprocess.arguments = {"--disable", "--silent", "--show-error", "--max-time",
                                std::to_string(whole)};
        if (limits.connect.count() > 0) {
            subprocess.arguments.insert(
                subprocess.arguments.end(),
                {"--connect-timeout", std::to_string(limit_seconds(limits.connect, 0))});
        }
        if (limits.silence.count() > 0) {
            subprocess.arguments.insert(subprocess.arguments.end(),
                                        {"--speed-limit", "1", "--speed-time",
                                         std::to_string(limit_seconds(limits.silence, 0))});
        }
        subprocess.arguments.insert(subprocess.arguments.end(),
                                    {"--user-agent", catalogue_user_agent()});
        subprocess.arguments.insert(subprocess.arguments.end(), options.begin(), options.end());
        subprocess.arguments.insert(subprocess.arguments.end(),
                                    {"--output", detail::path_text(output), "--write-out",
                                     "%{http_code} %{content_type}", url});
        subprocess.time_limit = std::chrono::seconds(whole + 30);
        subprocess.cancel = cancel;
        detail::SubprocessResult result;
        try {
            result = detail::run_subprocess(subprocess);
        } catch (const detail::SubprocessError& error) {
            throw CatalogueError("cannot run curl to ask " + host + ": " + error.what());
        }
        if (result.end == detail::SubprocessEnd::cancelled) {
            throw CatalogueCancelled();
        }
        // curl's exit code 28 is one of its time limits (--connect-timeout, --max-time or
        // --speed-time); its message says which.
        constexpr int curl_timed_out = 28;
        if (result.end == detail::SubprocessEnd::time_limit ||
            (result.end == detail::SubprocessEnd::exited && result.exit_code == curl_timed_out)) {
            const std::string said = curl_message(result.error_lines);
            throw CatalogueTimeout("no answer from " + host + " in time" +
                                   (said.empty() ? " (within " + std::to_string(whole) + " seconds)"
                                                 : " (" + said + ")"));
        }
        // Exit code 63: the answer is longer than --max-filesize, a whole file where a part was
        // asked for.
        constexpr int curl_too_large = 63;
        if (part && result.end == detail::SubprocessEnd::exited &&
            result.exit_code == curl_too_large) {
            throw CatalogueError(host + " sent more than the part of the file asked for");
        }
        if (result.end != detail::SubprocessEnd::exited || result.exit_code != 0) {
            const std::string said = curl_message(result.error_lines);
            throw CatalogueError(
                "cannot reach " + host + ": " +
                (said.empty() ? "curl ended with exit code " + std::to_string(result.exit_code)
                              : said));
        }
        HttpResponse response;
        const std::string status_line =
            result.output_lines.empty() ? std::string() : result.output_lines.back();
        const auto space = status_line.find(' ');
        const auto status = detail::parse_integer(status_line.substr(0, space));
        if (!status) {
            throw CatalogueError("curl did not report the HTTP status of the answer of " + host);
        }
        response.status = static_cast<int>(*status);
        if (space != std::string::npos) {
            response.content_type = status_line.substr(space + 1);
        }
        return response;
    }

    std::filesystem::path program_;
};

} // namespace

std::optional<std::filesystem::path> find_curl_program() {
    if (const std::filesystem::path named = environment_path("STARBENCH_CURL"); !named.empty()) {
        return executable(named) ? std::optional(std::filesystem::absolute(named)) : std::nullopt;
    }
    const std::filesystem::path path = environment_path("PATH");
#if defined(_WIN32)
    const std::wstring text = path.wstring();
    const wchar_t separator = L';';
    const std::filesystem::path name = L"curl.exe";
#else
    const std::string text = path.string();
    const char separator = ':';
    const std::filesystem::path name = "curl";
#endif
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(separator, start), text.size());
        if (end > start) {
            const std::filesystem::path candidate =
                std::filesystem::path(text.substr(start, end - start)) / name;
            if (candidate.is_absolute() && executable(candidate)) {
                return candidate;
            }
        }
        start = end + 1;
    }
    return std::nullopt;
}

std::shared_ptr<HttpTransport> curl_transport(std::filesystem::path program) {
    if (program.empty()) {
        const auto found = find_curl_program();
        if (!found) {
            throw CatalogueError(
                "online queries from the command line need the curl program, and none was found "
                "(set STARBENCH_CURL to its path, or put it on PATH); a local catalogue works "
                "without it");
        }
        program = *found;
    }
    return std::make_shared<CurlTransport>(std::move(program));
}

} // namespace starbench
