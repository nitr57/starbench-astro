// SPDX-License-Identifier: GPL-3.0-or-later

#include "survey_test_support.h"

#include "text/number_text.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <system_error>

namespace starbench::test {

namespace {

constexpr std::size_t record_size = 80;
constexpr std::size_t block_size = 2880;

/// The value of a parameter of a URL's query, percent-decoded ('+' is a space).
std::optional<std::string> query_value(std::string_view url, std::string_view name) {
    const std::size_t question = url.find('?');
    if (question == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view rest = url.substr(question + 1);
    while (!rest.empty()) {
        const std::size_t end = std::min(rest.find('&'), rest.size());
        const std::string_view pair = rest.substr(0, end);
        rest = end < rest.size() ? rest.substr(end + 1) : std::string_view();
        const std::size_t equals = pair.find('=');
        if (equals == std::string_view::npos || pair.substr(0, equals) != name) {
            continue;
        }
        const std::string_view coded = pair.substr(equals + 1);
        std::string value;
        for (std::size_t i = 0; i < coded.size(); ++i) {
            if (coded[i] == '%' && i + 2 < coded.size()) {
                unsigned byte = 0;
                std::from_chars(coded.data() + i + 1, coded.data() + i + 3, byte, 16);
                value.push_back(static_cast<char>(byte));
                i += 2;
            } else {
                value.push_back(coded[i] == '+' ? ' ' : coded[i]);
            }
        }
        return value;
    }
    return std::nullopt;
}

/// The number after "name": in a flat JSON object.
std::optional<double> json_number(std::string_view json, std::string_view name) {
    const std::string key = "\"" + std::string(name) + "\":";
    const std::size_t at = json.find(key);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    std::size_t start = at + key.size();
    std::size_t end = start;
    while (end < json.size() && json[end] != ',' && json[end] != '}') {
        ++end;
    }
    return detail::parse_real(json.substr(start, end - start));
}

/// A record of 80 characters.
std::string record(std::string text) {
    text.resize(record_size, ' ');
    return text;
}

std::string real_text(double value) {
    char buffer[40];
    const auto result =
        std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::scientific, 17);
    std::string text(buffer, result.ptr);
    std::replace(text.begin(), text.end(), 'e', 'E');
    return text;
}

std::string value_record(std::string_view name, const std::string& value) {
    std::string key(name);
    key.resize(8, ' ');
    return record(key + "= " + value);
}

} // namespace

std::optional<HipsGrid> hips2fits_grid(std::string_view url) {
    if (url.find("/hips-image-services/hips2fits?") == std::string_view::npos) {
        return std::nullopt;
    }
    const auto hips = query_value(url, "hips");
    const auto wcs = query_value(url, "wcs");
    if (!hips || !wcs) {
        return std::nullopt;
    }
    const auto width = json_number(*wcs, "NAXIS1");
    const auto height = json_number(*wcs, "NAXIS2");
    const auto ra = json_number(*wcs, "CRVAL1");
    const auto dec = json_number(*wcs, "CRVAL2");
    const auto x = json_number(*wcs, "CRPIX1");
    const auto y = json_number(*wcs, "CRPIX2");
    HipsGrid grid;
    grid.hips = *hips;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string name = "CD" + std::to_string(1 + i / 2) + "_" + std::to_string(1 + i % 2);
        const auto value = json_number(*wcs, name);
        if (!value) {
            return std::nullopt;
        }
        grid.grid.matrix[i] = *value;
    }
    if (!width || !height || !ra || !dec || !x || !y ||
        wcs->find("\"CTYPE1\":\"RA---TAN\"") == std::string::npos ||
        wcs->find("\"CTYPE2\":\"DEC--TAN\"") == std::string::npos) {
        return std::nullopt;
    }
    grid.width = static_cast<std::size_t>(*width);
    grid.height = static_cast<std::size_t>(*height);
    grid.grid.reference = {*ra, *dec};
    // CRPIX counts from 1 at the centre of the first pixel, Starbench from 0 at its corner.
    grid.grid.reference_pixel = {*x - 0.5, *y - 0.5};
    return grid;
}

std::string survey_fits(const HipsGrid& grid, const SurveySky& sky) {
    std::string bytes;
    bytes += record("SIMPLE  =                    T");
    bytes += record("BITPIX  =                  -32");
    bytes += record("NAXIS   =                    2");
    bytes += value_record("NAXIS1", std::to_string(grid.width));
    bytes += value_record("NAXIS2", std::to_string(grid.height));
    bytes += value_record("CTYPE1", "'RA---TAN'");
    bytes += value_record("CTYPE2", "'DEC--TAN'");
    bytes += value_record("CRVAL1", real_text(grid.grid.reference.ra));
    bytes += value_record("CRVAL2", real_text(grid.grid.reference.dec));
    bytes += value_record("CRPIX1", real_text(grid.grid.reference_pixel.x + 0.5));
    bytes += value_record("CRPIX2", real_text(grid.grid.reference_pixel.y + 0.5));
    for (std::size_t i = 0; i < 4; ++i) {
        bytes += value_record("CD" + std::to_string(1 + i / 2) + "_" + std::to_string(1 + i % 2),
                              real_text(grid.grid.matrix[i]));
    }
    bytes += record("END");
    bytes.resize((bytes.size() + block_size - 1) / block_size * block_size, ' ');
    for (std::size_t y = 0; y < grid.height; ++y) {
        for (std::size_t x = 0; x < grid.width; ++x) {
            const double value = sky(grid.grid.pixel_to_sky(
                {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
            const auto bits = std::bit_cast<std::uint32_t>(static_cast<float>(value));
            for (int shift = 24; shift >= 0; shift -= 8) {
                bytes.push_back(static_cast<char>((bits >> static_cast<unsigned>(shift)) & 0xFFU));
            }
        }
    }
    bytes.resize((bytes.size() + block_size - 1) / block_size * block_size, '\0');
    return bytes;
}

double plain_survey_sky(const SkyPosition& at) {
    struct Clump {
        SkyPosition at;
        double peak = 0.0;
        double sigma = 0.0;
    };
    const SkyPosition centre{83.8, 22.0};
    const double cosine = std::cos(centre.dec * std::numbers::pi / 180.0);
    // Clumps over 10 x 8 degrees, each from a hash of its index (SplitMix64).
    static const std::vector<Clump> clumps = [&] {
        const auto uniform = [](std::uint64_t index) {
            std::uint64_t z = index + 0x9e3779b97f4a7c15ULL;
            z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
            z ^= z >> 31U;
            return static_cast<double>(z >> 11U) * 0x1.0p-53;
        };
        std::vector<Clump> made;
        for (std::uint64_t k = 0; k < 1200; ++k) {
            const double east = (uniform(4 * k) - 0.5) * 10.0;
            const double north = (uniform(4 * k + 1) - 0.5) * 8.0;
            made.push_back({{centre.ra + east / cosine, centre.dec + north},
                            2.0 + 6.0 * uniform(4 * k + 2),
                            240.0 + 240.0 * uniform(4 * k + 3)});
        }
        return made;
    }();
    const double beam = 360.0 / 2.3548;
    const auto gaussian = [&](const SkyPosition& where, double peak, double sigma) {
        const double spread2 = sigma * sigma + beam * beam;
        const double distance = angular_distance(at, where) * 3600.0;
        return peak * sigma * sigma / spread2 * std::exp(-0.5 * distance * distance / spread2);
    };
    double value = 3.0 + gaussian({centre.ra + 0.3 / cosine, centre.dec - 0.2}, 10.0, 3600.0);
    for (const Clump& clump : clumps) {
        if (std::abs(clump.at.dec - at.dec) < 0.5 && std::abs(clump.at.ra - at.ra) * cosine < 0.6) {
            value += gaussian(clump.at, clump.peak, clump.sigma);
        }
    }
    return value;
}

HttpResponse FakeSurvey::post(const HttpRequest& request, const std::atomic<bool>* /*cancel*/) {
    throw CatalogueError("the fake hips2fits takes no POST (" + request.url + ")");
}

HttpResponse FakeSurvey::get(const HttpRequest& request, const std::atomic<bool>* cancel) {
    {
        const std::lock_guard lock(mutex_);
        urls_.push_back(request.url);
    }
    const bool mirror = request.url.starts_with("https://alaskybis.cds.unistra.fr/");
    switch (mode_) {
    case Mode::answer:
        break;
    case Mode::first_host_down:
        if (!mirror) {
            return {503, "text/html", "<html>Service Unavailable</html>"};
        }
        break;
    case Mode::both_down:
        return {503, "text/html", "<html>Service Unavailable</html>"};
    case Mode::refuse:
        return {400, "application/json",
                "{\"title\": \"Bad request\", \"description\": \"The request was refused.\"}"};
    case Mode::cancel:
        if (flag_ != nullptr) {
            flag_->store(true);
        }
        if (cancel != nullptr && cancel->load()) {
            throw CatalogueCancelled();
        }
        throw CatalogueError("the fake hips2fits was to be cancelled, and no flag was given");
    }
    const auto grid = hips2fits_grid(request.url);
    if (!grid) {
        return {400, "application/json",
                "{\"title\": \"Bad request\", \"description\": \"Not a hips2fits request.\"}"};
    }
    return {200, "application/fits", survey_fits(*grid, sky_)};
}

std::vector<std::string> FakeSurvey::urls() const {
    const std::lock_guard lock(mutex_);
    return urls_;
}

} // namespace starbench::test
