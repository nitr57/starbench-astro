// SPDX-License-Identifier: GPL-3.0-or-later

// .npy files, the format numpy saves single arrays in (numpy's "NEP 1": a magic string, a
// version, the length of a header, a header that is the text of a Python dict with the keys
// 'descr', 'fortran_order' and 'shape', and the samples), for the images Starbench exchanges with
// scripts.

#include "scripts/script_internal.h"

#include <bit>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace starbench::detail {

static_assert(std::endian::native == std::endian::little,
              "the .npy files of scripts are written as little-endian float32");

namespace {

constexpr std::string_view magic = "\x93NUMPY";

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

/// The value of a key of the header dict, up to the next comma at the top level (a tuple counts
/// as one value).
std::optional<std::string> dict_value(std::string_view header, std::string_view key) {
    const std::string quoted = "'" + std::string(key) + "'";
    const auto found = header.find(quoted);
    if (found == header.npos) {
        return std::nullopt;
    }
    auto position = header.find(':', found + quoted.size());
    if (position == header.npos) {
        return std::nullopt;
    }
    ++position;
    while (position < header.size() && header[position] == ' ') {
        ++position;
    }
    int depth = 0;
    std::size_t end = position;
    for (; end < header.size(); ++end) {
        const char c = header[end];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
        } else if ((c == ',' || c == '}') && depth == 0) {
            break;
        }
    }
    std::string value(header.substr(position, end - position));
    while (!value.empty() && value.back() == ' ') {
        value.pop_back();
    }
    return value;
}

/// The numbers of a tuple such as "(3, 400, 600)" or "(400, 600)".
std::optional<std::vector<std::uint64_t>> tuple_numbers(std::string_view text) {
    if (text.size() < 2 || text.front() != '(' || text.back() != ')') {
        return std::nullopt;
    }
    std::vector<std::uint64_t> numbers;
    std::uint64_t current = 0;
    bool digits = false;
    for (const char c : text.substr(1, text.size() - 2)) {
        if (c >= '0' && c <= '9') {
            if (current > (std::numeric_limits<std::uint64_t>::max() - 9) / 10) {
                return std::nullopt;
            }
            current = current * 10 + static_cast<std::uint64_t>(c - '0');
            digits = true;
        } else if (c == ',') {
            if (!digits) {
                return std::nullopt;
            }
            numbers.push_back(current);
            current = 0;
            digits = false;
        } else if (c != ' ' && c != 'L') {
            return std::nullopt;
        }
    }
    if (digits) {
        numbers.push_back(current);
    }
    return numbers;
}

} // namespace

void write_npy(const Image& image, const std::filesystem::path& file) {
    std::string header = "{'descr': '<f4', 'fortran_order': False, 'shape': (" +
                         std::to_string(image.channels()) + ", " + std::to_string(image.height()) +
                         ", " + std::to_string(image.width()) + "), }";
    // Magic (6), version (2) and length (2) come first; the whole is padded with spaces to a
    // multiple of 64 bytes and ends with a line feed.
    const std::size_t unpadded = magic.size() + 2 + 2 + header.size() + 1;
    header.append((64 - unpadded % 64) % 64, ' ');
    header += '\n';
    std::ofstream out(file, std::ios::binary);
    out.write(magic.data(), static_cast<std::streamsize>(magic.size()));
    const char version[2] = {1, 0};
    out.write(version, 2);
    const auto length = static_cast<std::uint16_t>(header.size());
    const char length_bytes[2] = {static_cast<char>(length & 0xFFU),
                                  static_cast<char>((length >> 8U) & 0xFFU)};
    out.write(length_bytes, 2);
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    const std::span<const float> samples = image.samples();
    out.write(reinterpret_cast<const char*>(samples.data()),
              static_cast<std::streamsize>(samples.size_bytes()));
    out.close();
    if (!out) {
        throw ProcessError("The image for the script could not be written to " + path_text(file) +
                           " (is the disk full?).");
    }
}

Image read_npy(const std::filesystem::path& file, const Image& input, std::string_view who) {
    const std::string prefix(who);
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw ProcessError(prefix + " wrote no result.");
    }
    char start[10] = {};
    in.read(start, 10);
    if (!in || std::string_view(start, 6) != magic) {
        throw ProcessError(prefix + " wrote a result that is not a .npy file.");
    }
    const int major = static_cast<unsigned char>(start[6]);
    std::size_t length = 0;
    if (major == 1) {
        length = static_cast<unsigned char>(start[8]) |
                 (static_cast<std::size_t>(static_cast<unsigned char>(start[9])) << 8U);
    } else if (major == 2 || major == 3) {
        char more[2] = {};
        in.read(more, 2);
        length = static_cast<unsigned char>(start[8]) |
                 (static_cast<std::size_t>(static_cast<unsigned char>(start[9])) << 8U) |
                 (static_cast<std::size_t>(static_cast<unsigned char>(more[0])) << 16U) |
                 (static_cast<std::size_t>(static_cast<unsigned char>(more[1])) << 24U);
    } else {
        throw ProcessError(prefix + " wrote a .npy file of an unknown version.");
    }
    if (length > 1U << 20U) {
        throw ProcessError(prefix + " wrote a .npy file with a header that is too long.");
    }
    std::string header(length, '\0');
    in.read(header.data(), static_cast<std::streamsize>(length));
    if (!in) {
        throw ProcessError(prefix + " wrote a .npy file that ends in its header.");
    }
    const auto descr = dict_value(header, "descr");
    const auto order = dict_value(header, "fortran_order");
    const auto shape_text = dict_value(header, "shape");
    if (!descr || (*descr != "'<f4'" && *descr != "'=f4'") || !order || *order != "False" ||
        !shape_text) {
        throw ProcessError(prefix + " wrote a .npy file that does not hold float32 samples in C "
                                    "order.");
    }
    const auto shape = tuple_numbers(*shape_text);
    const bool fits = shape && ((shape->size() == 3 && (*shape)[0] == input.channels() &&
                                 (*shape)[1] == input.height() && (*shape)[2] == input.width()) ||
                                (shape->size() == 2 && input.channels() == 1 &&
                                 (*shape)[0] == input.height() && (*shape)[1] == input.width()));
    if (!fits) {
        throw ProcessError(prefix + " gave back an image of shape " + *shape_text +
                           ", not the shape of its input (" + std::to_string(input.channels()) +
                           ", " + std::to_string(input.height()) + ", " +
                           std::to_string(input.width()) + ").");
    }
    Image result = Image::uninitialized(input.width(), input.height(), input.channels());
    const std::span<float> samples = result.samples();
    in.read(reinterpret_cast<char*>(samples.data()),
            static_cast<std::streamsize>(samples.size_bytes()));
    if (!in) {
        throw ProcessError(prefix + " wrote a .npy file that is shorter than its shape says.");
    }
    result.metadata() = input.metadata();
    return result;
}

} // namespace starbench::detail
