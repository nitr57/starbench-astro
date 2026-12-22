// SPDX-License-Identifier: GPL-3.0-or-later

// Checks the result of a command-line test that applies a process on a GPU device: it has the
// size and the header keywords of the CPU result, every sample without a value (NaN) is so in
// both, and every other sample differs from the CPU result by at most the tolerance that the
// process declares for its GPU implementation, or for its fast variant with "<process>:fast"
// (--gpu-accuracy fast). With "integrate", "combine" or "register" instead of a process, the
// result of that command on a GPU device: every sample has the bits of the CPU's.
//
// When the GPU output does not exist because there was no usable device, the program prints
// "GPU test skipped" and succeeds, unless STARBENCH_REQUIRE_GPU=1 is set in the environment.
//
// Usage: compare_cli_results <process>|<process>:fast|integrate|combine|register <CPU output>
//     <GPU output>

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace {

/// The value of an environment variable, or empty if it is not set. getenv is deprecated in the
/// Microsoft runtime.
std::optional<std::string> environment_value(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return std::nullopt;
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value == nullptr ? std::nullopt : std::optional<std::string>(value);
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 4) {
        std::cerr << "Usage: compare_cli_results <process> <CPU output> <GPU output>\n";
        return EXIT_FAILURE;
    }
    try {
        std::string_view name = argv[1];
        const bool integrate = name == "integrate" || name == "combine" || name == "register";
        const bool fast = name.ends_with(":fast");
        if (fast) {
            name.remove_suffix(std::string_view(":fast").size());
        }
        const starbench::Process* process = integrate ? nullptr : starbench::find_process(name);
        if (!integrate && (process == nullptr || !process->declaration().gpu ||
                           (fast && !process->declaration().fast_gpu))) {
            std::cerr << "compare_cli_results: '" << argv[1]
                      << "' is not a process with a GPU implementation\n";
            return EXIT_FAILURE;
        }
        if (!std::filesystem::exists(argv[3])) {
            if (environment_value("STARBENCH_REQUIRE_GPU") != std::optional<std::string>("1")) {
                std::cout << "GPU test skipped: there is no GPU output\n";
                return EXIT_SUCCESS;
            }
            std::cerr << "compare_cli_results: there is no GPU output " << argv[3] << '\n';
            return EXIT_FAILURE;
        }
        const double tolerance = integrate ? 0.0
                                 : fast    ? process->declaration().fast_gpu->tolerance
                                           : process->declaration().gpu->tolerance;
        const starbench::Image cpu = starbench::load_image(argv[2]);
        const starbench::Image gpu = starbench::load_image(argv[3]);

        if (gpu.width() != cpu.width() || gpu.height() != cpu.height() ||
            gpu.channels() != cpu.channels()) {
            std::cerr << "compare_cli_results: the GPU output has another size than the CPU "
                         "output\n";
            return EXIT_FAILURE;
        }
        if (gpu.metadata().keywords != cpu.metadata().keywords) {
            std::cerr << "compare_cli_results: the header keywords differ\n";
            return EXIT_FAILURE;
        }
        double largest = 0.0;
        for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
            const float a = cpu.samples()[i];
            const float b = gpu.samples()[i];
            if (integrate && std::bit_cast<std::uint32_t>(a) != std::bit_cast<std::uint32_t>(b)) {
                std::cerr << "compare_cli_results: sample " << i << " is " << a
                          << " on the CPU and " << b << " on the GPU\n";
                return EXIT_FAILURE;
            }
            if (std::isnan(a) || std::isnan(b)) {
                if (!(std::isnan(a) && std::isnan(b))) {
                    std::cerr << "compare_cli_results: sample " << i << " is " << a
                              << " on the CPU and " << b << " on the GPU\n";
                    return EXIT_FAILURE;
                }
                continue;
            }
            largest = std::max(largest, std::abs(static_cast<double>(a) - static_cast<double>(b)));
        }
        if (!(largest <= tolerance)) {
            std::cerr << "compare_cli_results: a sample differs by " << largest
                      << ", more than the tolerance " << tolerance << '\n';
            return EXIT_FAILURE;
        }
        if (integrate) {
            std::cout << "compare_cli_results: " << cpu.sample_count()
                      << " samples equal bit for bit\n";
        } else {
            std::cout << "compare_cli_results: " << cpu.sample_count()
                      << " samples within the tolerance " << tolerance << ", largest difference "
                      << largest << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "compare_cli_results: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
