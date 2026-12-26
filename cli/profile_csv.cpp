// SPDX-License-Identifier: GPL-3.0-or-later

#include "profile_csv.h"

#include "cli_support.h"

#include <starbench/image_io.h>
#include <starbench/publication.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <deque>
#include <fstream>
#include <locale>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace starbench::cli {

namespace fs = std::filesystem;

std::vector<std::string> profile_columns(std::size_t channels, bool angular) {
    std::vector<std::string> names{"distance_px"};
    if (angular) {
        names.emplace_back("distance_arcsec");
    }
    names.insert(names.end(), {"x", "y", "count"});
    if (channels == 1) {
        names.emplace_back("grey");
    } else if (channels == 3) {
        names.insert(names.end(), {"red", "green", "blue"});
    } else {
        for (std::size_t i = 0; i < channels; ++i) {
            names.push_back("channel_" + std::to_string(i + 1));
        }
    }
    return names;
}

namespace {

std::string number(double value) {
    if (std::isnan(value)) {
        return "nan";
    }
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return {buffer.data(), end.ptr};
}

// As in the engine's parameter_set.cpp, reject overlong encodings, surrogates and values
// above U+10FFFF. A byte that starts no valid sequence has length zero.
std::size_t utf8_sequence_length(std::string_view text) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const auto lead = byte(0);
    if (lead < 0x80) {
        return 1;
    }
    if (lead < 0xC2 || lead > 0xF4) {
        return 0;
    }
    const std::size_t length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (text.size() < length) {
        return 0;
    }
    if ((lead == 0xE0 && byte(1) < 0xA0) || (lead == 0xED && byte(1) > 0x9F) ||
        (lead == 0xF0 && byte(1) < 0x90) || (lead == 0xF4 && byte(1) > 0x8F)) {
        return 0;
    }
    for (std::size_t i = 1; i < length; ++i) {
        if (byte(i) < 0x80 || byte(i) > 0xBF) {
            return 0;
        }
    }
    return length;
}

std::string one_line(const fs::path& name) {
    std::string text = path_text(name);
    std::replace(text.begin(), text.end(), '\r', ' ');
    std::replace(text.begin(), text.end(), '\n', ' ');
    std::string result;
    std::string_view rest(text);
    while (!rest.empty()) {
        const auto length = utf8_sequence_length(rest);
        if (length == 0) {
            result += "\xEF\xBF\xBD"; // U+FFFD
            rest.remove_prefix(1);
        } else {
            result += rest.substr(0, length);
            rest.remove_prefix(length);
        }
    }
    return result;
}

void write_csv(std::ostream& out, const fs::path& input, const ProfileCsv& file, double width,
               std::optional<double> scale) {
    const LineProfile& profile = file.profile;
    out.imbue(std::locale::classic());
    out << "# Starbench line profile\n"
        << "# Image: " << one_line(input.stem()) << '\n'
        << "# File: " << one_line(input.filename()) << '\n'
        << "# Line: ";
    for (std::size_t i = 0; i < file.path.size(); ++i) {
        const auto point = file.path[i];
        out << (i == 0 ? "" : " to ") << number(point.x) << ", " << number(point.y);
    }
    out << "\n# Width: " << number(width) << " px\n"
        << "# Spacing: " << number(profile.spacing) << " px\n"
        << "# Length: " << number(profile.length) << " px\n";
    if (scale) {
        out << "# Pixel scale: " << number(*scale) << " arcsec/px\n";
    }
    const auto columns = profile_columns(profile.samples.front().values.size(), scale.has_value());
    for (std::size_t i = 0; i < columns.size(); ++i) {
        out << (i == 0 ? "" : ",") << columns[i];
    }
    out << '\n';
    for (const ProfileSample& sample : profile.samples) {
        out << number(sample.distance);
        if (scale) {
            out << ',' << number(sample.distance * *scale);
        }
        out << ',' << number(sample.point.x) << ',' << number(sample.point.y) << ','
            << sample.count;
        for (const double value : sample.values) {
            out << ',' << number(value);
        }
        out << '\n';
    }
}

// Compare existing files by identity (including hard links), and new names through any links
// in their parent folders.
bool same_destination(const fs::path& a, const fs::path& b) {
    if (fs::exists(a) && fs::exists(b)) {
        return fs::equivalent(a, b);
    }
    return fs::weakly_canonical(fs::absolute(a)) == fs::weakly_canonical(fs::absolute(b));
}

bool has_raw_header(const fs::path& path) {
    try {
        return inspect_image_header(path).format == FileFormat::raw;
    } catch (const ImageIoError&) {
        // An ordinary CSV has no image header. A recognised signature with an unreadable
        // header, e.g. a truncated CR2 or a build without raw support, must still be refused.
        check_replaces_one_image(path);
        return false;
    }
}

/// Keep replacements beside their destinations and new files in memory for write_new_file.
/// If the second publication fails, remove the first file or restore its original.
class PendingCsv {
  public:
    PendingCsv(const ProfileCsv& file, bool replace) : file_(file), replace_(replace) {}

    PendingCsv(const PendingCsv&) = delete;
    PendingCsv& operator=(const PendingCsv&) = delete;

    ~PendingCsv() {
        std::error_code error;
        if (undo_ == Undo::restore) {
            // If putting the original back fails, keep it in the temporary folder.
            fs::rename(previous_, file_.destination, error);
        } else if (undo_ == Undo::remove) {
            fs::remove(file_.destination, error);
        }
        if (created_) {
            if (undo_ != Undo::restore) {
                fs::remove(previous_, error);
            }
            fs::remove(temporary_, error);
            fs::remove(folder_, error);
        }
    }

    void prepare(const fs::path& input, double width, std::optional<double> scale) {
        if (!replace_) {
            std::ostringstream out;
            out.exceptions(std::ios::badbit | std::ios::failbit);
            write_csv(out, input, file_, width, scale);
            contents_ = std::move(out).str();
            return;
        }
        const auto& path = file_.destination;
        folder_ =
            path.parent_path() / (".starbench-profile-" + std::to_string(std::random_device{}()));
        temporary_ = folder_ / "profile";
        previous_ = folder_ / "previous";
        created_ = fs::create_directory(folder_);
        if (!created_) {
            throw std::runtime_error(path_text(path) + ": cannot create a temporary folder");
        }
        std::ofstream out(temporary_, std::ios::binary);
        write_csv(out, input, file_, width, scale);
        out.close();
        if (!out) {
            throw std::runtime_error(path_text(path) + " could not be written");
        }
    }

    void publish(bool last) {
        if (replace_) {
            if (!last) {
                fs::rename(file_.destination, previous_);
                undo_ = Undo::restore;
            }
            fs::rename(temporary_, file_.destination);
        } else {
            // Fails if another writer took the name after the checks.
            write_new_file(file_.destination, contents_);
            undo_ = Undo::remove;
        }
    }

    void finish() noexcept { undo_ = Undo::none; }

  private:
    const ProfileCsv& file_;
    bool replace_;
    std::string contents_;
    fs::path folder_;
    fs::path temporary_;
    fs::path previous_;
    bool created_ = false;
    enum class Undo { none, restore, remove };
    Undo undo_ = Undo::none;
};

} // namespace

void write_profile_csv(const fs::path& input, std::span<const ProfileCsv> files, double width,
                       std::optional<double> scale, bool overwrite) {
    if (files.size() == 2 && same_destination(files[0].destination, files[1].destination)) {
        throw UsageError("--csv and --cross-csv must name different files");
    }
    std::deque<PendingCsv> pending;
    for (const auto& file : files) {
        const auto& path = file.destination;
        if (same_destination(input, path)) {
            throw UsageError("the output " + path_text(path) + " is the input image");
        }
        const bool exists = fs::exists(fs::symlink_status(path));
        if (exists && !overwrite) {
            throw std::runtime_error(path_text(path) +
                                     ": the file exists already; use --overwrite to replace it");
        }
        if (exists && !fs::is_regular_file(path)) {
            throw std::runtime_error(path_text(path) + " is not a regular file");
        }
        if (format_from_extension(path) == FileFormat::raw || (exists && has_raw_header(path))) {
            throw ImageIoError(path, "camera raw files are never written or replaced");
        }
        if (path.has_parent_path() && !fs::is_directory(path.parent_path())) {
            throw std::runtime_error(path_text(path.parent_path()) + " is not a folder");
        }
        pending.emplace_back(file, exists);
    }
    for (auto& file : pending) {
        file.prepare(input, width, scale);
    }
    for (std::size_t i = 0; i < pending.size(); ++i) {
        pending[i].publish(i + 1 == pending.size());
    }
    for (auto& file : pending) {
        file.finish();
    }
}

} // namespace starbench::cli
