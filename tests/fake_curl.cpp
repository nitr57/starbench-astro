// SPDX-License-Identifier: GPL-3.0-or-later

// A stand-in for the curl program in the tests of the command-line transport of the star
// catalogue (curl_transport) and of 'starbench-cli catalogue'. It understands the command line
// that the transport builds, as the curl manual describes those options, and answers like the
// Gaia archive from the made-up sky of fake_curl_sky (catalogue_test_support.h), without a
// network. Some host names make it behave otherwise:
//     https://echo.invalid/         the answer is the arguments it received, one per line
//     https://unreachable.invalid/  fails as curl does when it cannot resolve the host
//     https://silent.invalid/       fails as curl does when --speed-time passes without a byte
//     https://slow.invalid/         waits for a minute (to be stopped by cancellation)
//     https://whole.invalid/        ignores --range and sends a body of 100 bytes
// Other hosts answer as the fake archive does: the Gaia archive's URLs and VizieR's, and with
// --range those of the files of Gaia DR3 for bulk download, whose answer headers go where
// --dump-header says, with Content-Range. A body longer than --max-filesize fails as curl does.
// A request of hips2fits is answered with the cutout of the sky of plain_survey_sky
// (survey_test_support.h).

#include "catalogue_test_support.h"
#include "survey_test_support.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

int main(int argc, char* argv[]) {
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    std::string body;
    std::string output;
    std::string write_out;
    std::string url;
    std::string range;
    std::string headers;
    std::uint64_t max_size = 0;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        const bool has_value = i + 1 < arguments.size();
        if (argument == "--data-raw" && has_value) {
            body = arguments[++i];
        } else if (argument == "--output" && has_value) {
            output = arguments[++i];
        } else if (argument == "--write-out" && has_value) {
            write_out = arguments[++i];
        } else if (argument == "--range" && has_value) {
            range = arguments[++i];
        } else if (argument == "--dump-header" && has_value) {
            headers = arguments[++i];
        } else if (argument == "--max-filesize" && has_value) {
            max_size = std::stoull(arguments[++i]);
        } else if ((argument == "--max-time" || argument == "--connect-timeout" ||
                    argument == "--speed-limit" || argument == "--speed-time" ||
                    argument == "--user-agent" || argument == "--header") &&
                   has_value) {
            ++i;
        } else if (!argument.starts_with("--")) {
            url = argument;
        }
    }
    if (url.starts_with("https://unreachable.invalid/")) {
        std::cerr << "curl: (6) Could not resolve host: unreachable.invalid\n";
        return 6;
    }
    if (url.starts_with("https://silent.invalid/")) {
        std::cerr << "curl: (28) Operation too slow. Less than 1 bytes/sec transferred the last "
                     "20 seconds\n";
        return 28;
    }
    if (url.starts_with("https://slow.invalid/")) {
        std::this_thread::sleep_for(std::chrono::minutes(1));
        return 0;
    }
    starbench::HttpResponse response;
    std::string header_text;
    if (!range.empty()) {
        const auto dash = range.find('-');
        const std::uint64_t first = std::stoull(range.substr(0, dash));
        const std::uint64_t last = std::stoull(range.substr(dash + 1));
        starbench::HttpPartResponse part;
        if (url.starts_with("https://whole.invalid/")) {
            part = {200, "application/octet-stream", std::string(100, 'x'), std::nullopt};
        } else {
            starbench::test::FakeArchive archive(starbench::test::fake_curl_sky());
            archive.serve_files(true);
            starbench::HttpPartRequest request;
            request.url = url;
            request.first = first;
            request.length = last - first + 1;
            part = archive.get_part(request, nullptr, {});
        }
        header_text = "HTTP/1.1 " + std::to_string(part.status) + "\r\n";
        if (part.file_size) {
            header_text += "Content-Range: bytes " + std::to_string(first) + "-" +
                           std::to_string(first + part.body.size() - 1) + "/" +
                           std::to_string(*part.file_size) + "\r\n";
        }
        header_text += "\r\n";
        if (max_size > 0 && part.body.size() > max_size) {
            std::cerr << "curl: (63) Maximum file size exceeded\n";
            return 63;
        }
        response = {part.status, part.content_type, part.body};
    } else if (url.starts_with("https://echo.invalid/")) {
        response.status = 200;
        response.content_type = "text/plain";
        for (const std::string& argument : arguments) {
            response.body += argument + "\n";
        }
    } else if (const auto grid = starbench::test::hips2fits_grid(url)) {
        response = {200, "application/fits",
                    starbench::test::survey_fits(*grid, starbench::test::plain_survey_sky)};
    } else {
        starbench::test::FakeArchive archive(starbench::test::fake_curl_sky());
        starbench::HttpRequest request;
        request.url = url;
        request.body = body;
        response = archive.post(request, nullptr);
    }
    if (output.empty() || write_out != "%{http_code} %{content_type}") {
        std::cerr << "curl: the fake curl expects --output and the --write-out of the transport\n";
        return 2;
    }
    if (!headers.empty()) {
        std::ofstream header_file(headers, std::ios::binary);
        header_file << header_text;
    }
    std::ofstream file(output, std::ios::binary);
    file << response.body;
    if (!file.flush()) {
        std::cerr << "curl: (23) Failure writing output to destination\n";
        return 23;
    }
    // curl writes the --write-out text without a line end.
    std::cout << response.status << ' ' << response.content_type << std::flush;
    return 0;
}
