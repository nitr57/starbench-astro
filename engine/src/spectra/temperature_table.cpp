// SPDX-License-Identifier: GPL-3.0-or-later

// User-supplied BP-RP versus effective temperature. Only the two columns used by Starbench
// are retained, never the source file, its path or its comments.

#include <starbench/star_colour.h>

#include "io/format.h"
#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <locale>
#include <mutex>
#include <sstream>
#include <system_error>

namespace starbench {
namespace {

constexpr std::size_t maximum_bytes = 1024 * 1024;
constexpr std::size_t maximum_rows = 10000;

TemperatureScale read_table(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        throw CurveError("Select a local colour-temperature table file");
    }
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto length = static_cast<std::streamoff>(input.tellg());
    if (length <= 0 || length > static_cast<std::streamoff>(maximum_bytes)) {
        throw CurveError("Cannot read the table or its size is outside 1 byte to 1 MiB");
    }
    std::string text(static_cast<std::size_t>(length), '\0');
    if (!input.seekg(0).read(text.data(), static_cast<std::streamsize>(length))) {
        throw CurveError("Cannot read the colour-temperature table");
    }
    return TemperatureScale::parse(text);
}

struct Selection {
    std::mutex mutex;
    std::shared_ptr<const TemperatureScale> scale = std::make_shared<TemperatureScale>();
    std::string problem;

    Selection() {
        const auto file = temperature_table_file();
        std::error_code error;
        if (!file.empty() && std::filesystem::exists(file, error)) {
            try {
                scale = std::make_shared<TemperatureScale>(read_table(file));
            } catch (const CurveError& e) {
                problem = e.what();
            }
        }
        if (error) {
            problem = error.message();
        }
    }
};

Selection& selection() {
    static Selection state;
    return state;
}

} // namespace

TemperatureScale TemperatureScale::parse(std::string_view text) {
    if (text.size() > maximum_bytes || text.find('\0') != std::string_view::npos) {
        throw CurveError("Expected a text table up to 1 MiB");
    }
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    TemperatureScale scale;
    auto& rows = scale.rows_;
    bool sequence = false;
    bool complete = false;
    bool header = false;
    std::istringstream input{std::string(text)};
    input.imbue(std::locale::classic());
    std::string line;
    std::size_t number = 0;
    while (std::getline(input, line)) {
        ++number;
        const auto start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos) {
            continue;
        }
        line.erase(0, start);
        // Original dwarf-sequence format: identify the heading before skipping comments.
        if (line.starts_with("#SpT") && !sequence && rows.empty() && !header) {
            std::istringstream heading(line);
            heading.imbue(std::locale::classic());
            std::string column;
            for (int i = 0; i <= 11; ++i) {
                if (!(heading >> column) || (i == 1 && column != "Teff") ||
                    (i == 11 && column != "Bp-Rp")) {
                    throw CurveError("Expected Teff and Bp-Rp in columns 2 and 12", number);
                }
            }
            sequence = true;
            continue;
        }
        if (const auto comment = line.find('#'); comment != std::string::npos) {
            line.resize(comment);
        }
        if (line.empty()) {
            continue;
        }
        if (!sequence) {
            if (std::count_if(line.begin(), line.end(),
                              [](char c) { return c == ',' || c == ';'; }) > 1) {
                throw CurveError("Expected two columns", number);
            }
            std::replace(line.begin(), line.end(), ',', ' ');
            std::replace(line.begin(), line.end(), ';', ' ');
        }
        std::istringstream fields(line);
        fields.imbue(std::locale::classic());
        std::string colour, kelvin, token;
        if (sequence) {
            fields >> token;
            if (rows.empty() && token != "B9V") {
                continue;
            }
            complete = token == "M8V";
            fields >> kelvin;
            for (int i = 2; i < 11; ++i) {
                fields >> token;
            }
            fields >> colour;
        } else {
            if (!(fields >> colour >> kelvin) || fields >> token) {
                throw CurveError("Expected BP-RP and temperature in kelvin", number);
            }
            if (!header && rows.empty() && (colour == "BP-RP" || colour == "Bp-Rp") &&
                kelvin == "Teff") {
                header = true;
                continue;
            }
        }
        const auto x = detail::parse_real(colour);
        const auto t = detail::parse_real(kelvin);
        if (!x || !t || !std::isfinite(*x) || !std::isfinite(*t) || *x < bluest_bp_rp ||
            *x > reddest_bp_rp || *t < coolest_bp_rp_temperature ||
            *t > hottest_bp_rp_temperature) {
            throw CurveError("Invalid or out-of-range BP-RP or temperature", number);
        }
        if (!rows.empty() && (*x <= rows.back().bp_rp || *t >= rows.back().temperature ||
                              std::log(*t) >= std::log(rows.back().temperature))) {
            throw CurveError("BP-RP must increase and temperature must decrease", number);
        }
        if (rows.size() >= maximum_rows) {
            throw CurveError("Too many colour-temperature rows", number);
        }
        rows.push_back({*x, *t});
        if (complete) {
            break;
        }
    }
    if (sequence && (!complete || rows.size() != 60)) {
        throw CurveError("Expected 60 dwarf sequence rows from B9V to M8V");
    }
    if (rows.size() < 2 || rows.front().bp_rp != bluest_bp_rp ||
        rows.back().bp_rp != reddest_bp_rp ||
        rows.front().temperature != hottest_bp_rp_temperature ||
        rows.back().temperature != coolest_bp_rp_temperature) {
        throw CurveError("The table must run from (-0.12, 10700 K) to (4.86, 2570 K)");
    }
    return scale;
}

std::string TemperatureScale::text() const {
    std::string result = "BP-RP,Teff\n";
    for (const auto& row : rows_) {
        result += detail::shortest_real_text(row.bp_rp) + "," +
                  detail::shortest_real_text(row.temperature) + "\n";
    }
    return result;
}

std::shared_ptr<const TemperatureScale> temperature_scale(std::string* problem) {
    auto& state = selection();
    const std::lock_guard lock(state.mutex);
    if (problem) {
        *problem = state.problem;
    }
    return state.scale;
}

void import_temperature_table(const std::filesystem::path& file) {
    const auto scale = std::make_shared<TemperatureScale>(read_table(file));
    const auto target = temperature_table_file();
    if (target.empty()) {
        throw CurveError("No user data folder for the colour-temperature table");
    }
    auto& state = selection();
    const std::lock_guard lock(state.mutex);
    std::filesystem::create_directories(target.parent_path());
    detail::save_through_temporary_file(target, [&](const std::filesystem::path& temp) {
        std::ofstream output(temp, std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output << scale->text();
        output.close();
    });
    state.scale = scale;
    state.problem.clear();
}

void reset_temperature_table() {
    auto& state = selection();
    const std::lock_guard lock(state.mutex);
    const auto target = temperature_table_file();
    auto formula = std::make_shared<TemperatureScale>();
    if (!target.empty()) {
        std::filesystem::remove(target);
    }
    state.scale = std::move(formula);
    state.problem.clear();
}

} // namespace starbench
