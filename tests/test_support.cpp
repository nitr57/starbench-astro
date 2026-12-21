// SPDX-License-Identifier: GPL-3.0-or-later

#include "test_support.h"

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>
#include <variant>

#ifndef STARBENCH_TEST_OUTPUT_DIR
#error "STARBENCH_TEST_OUTPUT_DIR must name a directory below the build directory"
#endif

namespace starbench::test {

namespace {

constexpr std::size_t block_size = 2880;
constexpr std::size_t record_size = 80;

void fill_block(std::string& bytes, char fill) {
    const std::size_t used = bytes.size() % block_size;
    if (used != 0) {
        bytes.append(block_size - used, fill);
    }
}

} // namespace

std::filesystem::path fresh_directory(std::string_view name) {
    const std::filesystem::path directory =
        std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / std::string(name);
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    return directory;
}

void write_file(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        throw std::runtime_error("test could not write a file");
    }
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("test could not read a file");
    }
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::string without_written_date(std::string bytes) {
    constexpr std::size_t record_size = 80;
    constexpr std::string_view start_of_date = "DATE    = '";
    for (std::size_t record = 0; record + record_size <= bytes.size(); record += record_size) {
        const std::string_view text(bytes.data() + record, record_size);
        if (text.starts_with(start_of_date)) {
            const std::size_t value = record + start_of_date.size();
            const std::size_t end = std::min(bytes.find('\'', value), record + record_size);
            std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(value),
                      bytes.begin() + static_cast<std::ptrdiff_t>(end), '-');
            break;
        }
        if (text.starts_with("END") && text.find_first_not_of(' ', 3) == std::string_view::npos) {
            break;
        }
    }
    return bytes;
}

std::vector<std::string> directory_entries(const std::filesystem::path& directory) {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        std::string name;
        for (const char8_t c : entry.path().filename().u8string()) {
            name.push_back(static_cast<char>(c));
        }
        names.push_back(std::move(name));
    }
    std::sort(names.begin(), names.end());
    return names;
}

Image varied_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(-0.1F, 1.1F);
    std::uniform_int_distribution<int> special(0, 99);
    for (float& sample : image.samples()) {
        sample = special(generator) == 0 ? std::numeric_limits<float>::quiet_NaN()
                                         : distribution(generator);
    }
    image.metadata().keywords = {
        {"OBJECT", std::string("NGC 7000"), "test target"},
        {"EXPTIME", 300.0, "[s]"},
        {"HISTORY", {}, "made by the tests"},
    };
    image.metadata().icc_profile = {std::byte{1}, std::byte{2}, std::byte{3}};
    return image;
}

bool identical(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           (a.samples().empty() || std::memcmp(a.samples().data(), b.samples().data(),
                                               a.samples().size() * sizeof(float)) == 0) &&
           a.metadata() == b.metadata();
}

void add_special_values(Image& image, unsigned seed) {
    constexpr std::array<std::uint32_t, 14> specials{
        0x7FC00000U, // quiet NaN
        0xFFC00001U, // negative quiet NaN with a payload
        0x7F800001U, // signalling NaN
        0x7F800000U, // +infinity
        0xFF800000U, // -infinity
        0x00000000U, // +0
        0x80000000U, // -0
        0x00000001U, // smallest subnormal
        0x007FFFFFU, // largest subnormal
        0x80000001U, // negative subnormal
        0x7F7FFFFFU, // largest float
        0xFF7FFFFFU, // most negative float
        0x41200000U, // 10
        0xC1200000U, // -10
    };
    std::mt19937 generator(seed);
    std::uniform_int_distribution<std::size_t> position(0, image.sample_count() - 1);
    // Each special value at least once, and about one sample in 50 special.
    const std::size_t count = std::max(specials.size(), image.sample_count() / 50);
    for (std::size_t i = 0; i < count; ++i) {
        image.samples()[position(generator)] = std::bit_cast<float>(specials[i % specials.size()]);
    }
}

std::string environment(const char* name) {
#ifdef _MSC_VER
    // getenv is deprecated in the Microsoft runtime.
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return {};
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
#endif
}

bool require_gpu() { return environment("STARBENCH_REQUIRE_GPU") == "1"; }
bool require_validation() { return environment("STARBENCH_REQUIRE_VALIDATION") == "1"; }

const GpuDeviceList& device_list() {
    static const GpuDeviceList list = list_gpu_devices();
    return list;
}

std::size_t device_under_test() {
    const GpuDeviceList& list = device_list();
    if (list.devices.empty()) {
        if (require_gpu()) {
            FAIL("STARBENCH_REQUIRE_GPU=1, but there is no usable GPU device: " << list.problem);
        }
        SKIP("no usable GPU device: " << list.problem);
    }
    return GENERATE_COPY(Catch::Generators::range(std::size_t{0}, list.devices.size()));
}

GpuDeviceOptions ValidationMessages::options() const {
    GpuDeviceOptions options;
    options.validation =
        require_validation() ? GpuValidation::required : GpuValidation::if_available;
    options.validation_message_handler = [collected = collected_](const std::string& text) {
        const std::lock_guard lock(collected->mutex);
        collected->messages.push_back(text);
    };
    return options;
}

void ValidationMessages::check_none() const {
    const std::lock_guard lock(collected_->mutex);
    for (const std::string& message : collected_->messages) {
        UNSCOPED_INFO(message);
    }
    CHECK(collected_->messages.empty());
}

GpuDevice open_test_device(std::size_t index, const ValidationMessages& messages) {
    GpuDevice device = open_gpu_device(index, messages.options());
    if (!device.validation_enabled()) {
        static std::once_flag warned;
        std::call_once(warned, [] {
            WARN("The Vulkan validation layer is not installed; the GPU tests run without it.");
        });
    }
    return device;
}

void on_each_device(const std::function<void(GpuDevice& device)>& body) {
    const std::size_t index = device_under_test();
    INFO("device " << index << ": " << device_list().devices[index].name);
    ValidationMessages messages;
    {
        GpuDevice device = open_test_device(index, messages);
        body(device);
    }
    messages.check_none();
}

void on_each_float64_way(const std::function<void(GpuDevice& device)>& body) {
    using starbench::detail::Float64Arithmetic;
    using starbench::detail::Float64Way;
    on_each_device([&](GpuDevice& device) {
        const Float64Way with = detail::float64_way(device, Float64Arithmetic::with_division);
        const Float64Way without = detail::float64_way(device, Float64Arithmetic::without_division);
        if (with != Float64Way::emulation || without != Float64Way::emulation) {
            INFO("the exact kernels' 64-bit arithmetic: "
                 << detail::float64_way_name(with) << " with division, "
                 << detail::float64_way_name(without) << " without");
            body(device);
        }
        // Forced for the rest of the body, and no longer when it ends, also by an exception.
        struct Forced {
            GpuDevice& device;
            explicit Forced(GpuDevice& forced) : device(forced) {
                detail::force_float64_emulation(device, true);
            }
            Forced(const Forced&) = delete;
            Forced& operator=(const Forced&) = delete;
            ~Forced() { detail::force_float64_emulation(device, false); }
        };
        const Forced forced(device);
        INFO("the exact kernels' 64-bit arithmetic: emulation");
        body(device);
    });
}

FitsBuilder& FitsBuilder::record(std::string_view text) {
    if (text.size() > record_size) {
        throw std::logic_error("FITS header record longer than 80 characters");
    }
    bytes_ += text;
    bytes_.append(record_size - text.size(), ' ');
    return *this;
}

FitsBuilder& FitsBuilder::end_header() {
    record("END");
    fill_block(bytes_, ' ');
    return *this;
}

FitsBuilder& FitsBuilder::big_endian(std::uint64_t bits, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        const auto shift = static_cast<unsigned>(8 * (size - 1 - i));
        bytes_.push_back(static_cast<char>((bits >> shift) & 0xFFU));
    }
    return *this;
}

FitsBuilder& FitsBuilder::u8(std::uint8_t value) { return big_endian(value, 1); }

FitsBuilder& FitsBuilder::i16(std::int16_t value) {
    return big_endian(static_cast<std::uint16_t>(value), 2);
}

FitsBuilder& FitsBuilder::i32(std::int32_t value) {
    return big_endian(static_cast<std::uint32_t>(value), 4);
}

FitsBuilder& FitsBuilder::i64(std::int64_t value) {
    return big_endian(static_cast<std::uint64_t>(value), 8);
}

FitsBuilder& FitsBuilder::f32(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return big_endian(bits, 4);
}

FitsBuilder& FitsBuilder::f64(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return big_endian(bits, 8);
}

FitsBuilder& FitsBuilder::end_data() {
    fill_block(bytes_, '\0');
    return *this;
}

FitsBuilder& FitsBuilder::raw(std::string_view data) {
    bytes_ += data;
    return *this;
}

void FitsBuilder::write(const std::filesystem::path& path) const { write_file(path, bytes_); }

std::vector<const Process*> builtin_processes() {
    std::vector<const Process*> result;
    for (const Process* process : all_processes()) {
        if (process->declaration().external_tool.empty() &&
            !process->declaration().needs_solution) {
            result.push_back(process);
        }
    }
    return result;
}

ParameterSet defaults_without_catalogue(const Process& process) {
    const auto needs_more = [&process](const ParameterSet& parameters) {
        return process.needs_catalogue(parameters) || process.needs_images(parameters);
    };
    ParameterSet defaults = process.default_parameters();
    if (!needs_more(defaults)) {
        return defaults;
    }
    // The settled form first: the option "given" (factors or functions found before).
    for (const bool given_only : {true, false}) {
        for (const ParameterDeclaration& parameter : process.declaration().parameters) {
            if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
                for (const ChoiceOption& option : choice_options(*choice)) {
                    if (given_only && option.identifier != "given") {
                        continue;
                    }
                    ParameterSet changed = defaults;
                    changed.set(parameter.identifier, option.identifier);
                    if (!needs_more(changed)) {
                        return changed;
                    }
                }
            }
        }
    }
    throw std::logic_error(process.declaration().identifier +
                           ": every choice asks the star catalogue or another image");
}

} // namespace starbench::test
