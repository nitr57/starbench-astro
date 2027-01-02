// SPDX-License-Identifier: GPL-3.0-or-later

// Cosmetic correction of frame files: the defects of a master dark, a defect map and a defect
// list made one map, and the defects of each frame found and replaced with correct_defects
// (defects.cpp, which names the published sources of its tests).
//
// The sources a user may combine, a master dark judged by limits in noise units, by an absolute
// level and by the worst share of its pixels, lists of pixels, columns and rows, and detection in
// each frame, follow the publicly documented features of astronomical processing programs, among
// them Siril (https://siril.org, GPL-3.0-or-later; its documentation of cosmetic correction).
// The list format is Starbench's own. The test across the colours of raw CFA data that keeps the
// cores of sharp stars (DefectDetectionOptions::cfa_star_test) follows the idea of the cosmetic
// correction of Seti Astro Suite Pro (https://github.com/setiastro/setiastrosuitepro, GPL-3.0):
// a star lights the pixels of the other colours next to it, a hot pixel does not, and a column
// lights only those above and below.
//
// The line pattern (CosmeticCorrectionOptions::line_pattern) is removed by remove_line_pattern
// (frames/line_pattern.cpp, which names its sources) after the defects, in the same pass over the
// files; the noise keywords are then measured again as calibration measures them (multiscale/
// noise_estimate.h, the multiresolution support), since the integration weighs and rejects by
// them.

#include "io/format.h"
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>

#include "frames/acquisition.h"
#include "frames/master_row_order.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "process/credits.h"
#include "process/first_failure.h"
#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench {

namespace {

std::string lower_case(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

/// A whole number of 0 or more, as the text of a defect list writes it.
std::optional<std::size_t> whole_number(std::string_view word) {
    if (word.empty() || word.size() > 9) {
        return std::nullopt;
    }
    std::size_t value = 0;
    for (const char c : word) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        value = value * 10 + static_cast<std::size_t>(c - '0');
    }
    return value;
}

std::string entry_text(const DefectListEntry& entry) {
    std::string text;
    switch (entry.kind) {
    case DefectListEntry::Kind::pixel:
        return "pixel " + std::to_string(entry.position) + " " + std::to_string(entry.row);
    case DefectListEntry::Kind::column:
        text = "column " + std::to_string(entry.position);
        break;
    case DefectListEntry::Kind::row:
        text = "row " + std::to_string(entry.position);
        break;
    }
    if (entry.range) {
        text +=
            " " + std::to_string(entry.range->first) + " " + std::to_string(entry.range->second);
    }
    return text;
}

Image load_source(const FrameIO& io, const std::filesystem::path& path, const char* what,
                  const ExecutionContext& context) {
    try {
        return io.load(path, detail::reading_context(context));
    } catch (const ImageIoError& error) {
        throw ProcessError(std::string("cannot read the ") + what + " " + detail::path_text(path) +
                           ": " + error.what());
    }
}

void check_source_size(const Image& source, const char* what, const std::filesystem::path& path,
                       std::size_t width, std::size_t height, std::size_t channels) {
    if (source.width() != width || source.height() != height ||
        (source.channels() != 1 && source.channels() != channels)) {
        throw ProcessError(
            std::string("the ") + what + " " + detail::path_text(path) + " is " +
            std::to_string(source.width()) + " x " + std::to_string(source.height()) +
            " pixels with " + std::to_string(source.channels()) + " channels, but the frames are " +
            std::to_string(width) + " x " + std::to_string(height) + " with " +
            std::to_string(channels) + "; it needs their size and 1 channel or " + "theirs");
    }
}

/// Bytes in MiB, rounded up, for messages.
std::string mebibytes_text(std::size_t bytes) {
    constexpr std::size_t mebibyte = std::size_t{1} << 20U;
    return std::to_string((bytes + mebibyte - 1) / mebibyte) + " MiB";
}

/// A message about a frame, with its name unless it names it already.
std::string frame_message(const std::filesystem::path& input, const std::string& message) {
    const std::string name = detail::path_text(input);
    return message.find(name) != std::string::npos ? message : name + ": " + message;
}

bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::exists(a, error) && std::filesystem::exists(b, error)) {
        const bool equivalent = std::filesystem::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    const auto absolute_a = std::filesystem::absolute(a, error).lexically_normal();
    const auto absolute_b = std::filesystem::absolute(b, error).lexically_normal();
    return absolute_a == absolute_b;
}

std::string neighbours_text(DefectNeighbours neighbours) {
    return neighbours == DefectNeighbours::cfa ? "neighbours of the same CFA colour"
                                               : "adjacent neighbours";
}

/// NOISE00, NOISE01, ...: the index of a noise keyword, or nothing.
std::optional<std::size_t> noise_keyword_index(std::string_view name) {
    if (name.size() != 7 || !name.starts_with("NOISE") ||
        std::isdigit(static_cast<unsigned char>(name[5])) == 0 ||
        std::isdigit(static_cast<unsigned char>(name[6])) == 0) {
        return std::nullopt;
    }
    return static_cast<std::size_t>((name[5] - '0') * 10 + (name[6] - '0'));
}

/// The noise of a plane from its multiresolution support, its samples that are not finite left
/// out; 0 for a plane without any finite sample.
double plane_noise(std::span<const float> plane, detail::PlaneSize size,
                   const ExecutionContext& context) {
    const std::vector<std::uint8_t> usable = detail::finite_mask(plane);
    if (size.count() == 0 || (!usable.empty() && std::find(usable.begin(), usable.end(),
                                                           std::uint8_t{1}) == usable.end())) {
        return 0.0;
    }
    return detail::noise_sigma(plane, size, usable, context);
}

/// The noise of each channel as calibration writes it into NOISEnn: for a single-channel frame
/// with a colour filter array the root of the mean of the squares of the noise of the four
/// places of the cell.
std::vector<double> channel_noise(const Image& image, const ExecutionContext& context) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const CfaReading cfa = read_cfa_pattern(image.metadata(), image.channels(), height);
    std::vector<double> noise;
    if (image.channels() == 1 && (cfa.pattern || cfa.unrecognised) && width >= 2 && height >= 2) {
        const auto plane = image.plane(0);
        double sum = 0.0;
        for (std::size_t place = 0; place < 4; ++place) {
            const std::size_t px = place % 2;
            const std::size_t py = place / 2;
            const detail::PlaneSize size{(width - px + 1) / 2, (height - py + 1) / 2};
            std::vector<float> part(size.count());
            for (std::size_t y = 0; y < size.height; ++y) {
                for (std::size_t x = 0; x < size.width; ++x) {
                    part[y * size.width + x] = plane[(2 * y + py) * width + 2 * x + px];
                }
            }
            const double sigma = plane_noise(part, size, context);
            sum += sigma * sigma;
        }
        noise.push_back(std::sqrt(sum / 4.0));
        return noise;
    }
    for (std::size_t c = 0; c < image.channels(); ++c) {
        noise.push_back(plane_noise(image.plane(c), {width, height}, context));
    }
    return noise;
}

/// The neighbours of a frame read from its file, as calibration resolves them: automatic gives
/// cfa for a frame of one channel whose file names a CFA pattern, whichever keywords or XISF
/// element name it (read_cfa_pattern), and otherwise what resolve_defect_neighbours gives.
DefectNeighbours frame_neighbours(DefectNeighbours neighbours, const Image& image,
                                  const ImageFileInfo& info) {
    if (neighbours == DefectNeighbours::automatic && image.channels() == 1 &&
        read_cfa_pattern(image.metadata(), image.channels(), image.height(), &info).pattern) {
        return DefectNeighbours::cfa;
    }
    return resolve_defect_neighbours(neighbours, image);
}

} // namespace

std::vector<DefectListEntry> parse_defect_list(std::string_view text) {
    std::vector<DefectListEntry> entries;
    std::size_t line_number = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        ++line_number;
        if (const std::size_t hash = line.find('#'); hash != std::string_view::npos) {
            line = line.substr(0, hash);
        }
        std::vector<std::string_view> words;
        std::size_t at = 0;
        while (at < line.size()) {
            while (at < line.size() && std::isspace(static_cast<unsigned char>(line[at])) != 0) {
                ++at;
            }
            const std::size_t begin = at;
            while (at < line.size() && std::isspace(static_cast<unsigned char>(line[at])) == 0) {
                ++at;
            }
            if (at > begin) {
                words.push_back(line.substr(begin, at - begin));
            }
        }
        if (words.empty()) {
            if (end == text.size()) {
                break;
            }
            continue;
        }
        const auto fail = [&](const std::string& problem) {
            throw ParameterError("defect_list",
                                 "line " + std::to_string(line_number) + ": " + problem);
        };
        const std::string kind = lower_case(words[0]);
        std::vector<std::size_t> numbers;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const auto number = whole_number(words[i]);
            if (!number) {
                fail("\"" + std::string(words[i]) + "\" is not a whole number of 0 or more");
            }
            numbers.push_back(*number);
        }
        DefectListEntry entry;
        if (kind == "pixel") {
            if (numbers.size() != 2) {
                fail("a pixel needs its column and row: pixel X Y");
            }
            entry.kind = DefectListEntry::Kind::pixel;
            entry.position = numbers[0];
            entry.row = numbers[1];
        } else if (kind == "column" || kind == "row") {
            if (numbers.size() != 1 && numbers.size() != 3) {
                fail("a " + kind + " needs its " + (kind == "column" ? "column" : "row") +
                     ", and optionally the first and last " +
                     (kind == "column" ? "row" : "column") + ": " + kind + " N or " + kind +
                     " N FIRST LAST");
            }
            entry.kind =
                kind == "column" ? DefectListEntry::Kind::column : DefectListEntry::Kind::row;
            entry.position = numbers[0];
            if (numbers.size() == 3) {
                if (numbers[1] > numbers[2]) {
                    fail("the first " + std::string(kind == "column" ? "row" : "column") +
                         " lies after the last");
                }
                entry.range = std::pair{numbers[1], numbers[2]};
            }
        } else {
            fail("\"" + std::string(words[0]) + "\" is not pixel, column or row");
        }
        entries.push_back(entry);
        if (end == text.size()) {
            break;
        }
    }
    return entries;
}

std::string defect_list_text(std::span<const DefectListEntry> entries) {
    std::string text;
    for (const DefectListEntry& entry : entries) {
        text += entry_text(entry);
        text += '\n';
    }
    return text;
}

std::vector<Credit> cosmetic_correction_credits() {
    return {detail::seti_astro_suite_pro_credit(CreditKind::idea, "Cosmetic Correction",
                                                "test across the colours of raw frames")};
}

SeriesDefectOptions series_defect_options(const CosmeticCorrectionOptions& options) {
    SeriesDefectOptions series;
    series.hot_sigma = options.detection.hot_sigma;
    series.cold_sigma = options.detection.cold_sigma;
    series.star_fwhm = options.detection.star_fwhm;
    series.cfa_star_test = options.detection.cfa_star_test;
    return series;
}

SeriesDefects find_series_defects(std::span<const std::filesystem::path> frames,
                                  const SeriesDefectOptions& options, DefectNeighbours neighbours,
                                  std::size_t memory_budget, const ExecutionContext& context,
                                  std::vector<SeriesFrame>* outcome, bool stop_on_error,
                                  const FrameIO& io) {
    check_series_defects(options);
    std::vector<SeriesFrame> result(frames.size());
    SeriesDefectFinder finder(options);
    // With stop_on_error a frame joins, or fails, only once the frames before it are decided,
    // and not after one of them failed: which frames join does not depend on the threads.
    detail::FirstFailure run(frames.size(), stop_on_error);
    const auto add_frame = [&](std::size_t i, const ExecutionContext& inner) {
        if (run.failed_before(i)) {
            run.decide(i, false);
            return;
        }
        detail::FirstFailure::Turn turn(run, i);
        bool waited = false;
        SeriesFrame& frame = result[i];
        try {
            const ImageFileInfo info = io.inspect(frames[i]);
            const Image image = io.load(frames[i], inner);
            // The pattern on the pixel grid of the frame as loaded, whichever keywords or
            // element name it, and the neighbours resolved from it.
            const CfaReading cfa =
                read_cfa_pattern(image.metadata(), image.channels(), image.height(), &info);
            const DefectNeighbours resolved = frame_neighbours(neighbours, image, info);
            const bool added = finder.add(image, resolved, cfa.pattern, inner, [&] {
                waited = true;
                return run.wait_turn(i, inner);
            });
            frame.status = added ? SeriesFrame::Status::added : SeriesFrame::Status::not_started;
            turn.decide(false);
            return;
        } catch (const ProcessCancelled&) {
            throw;
        } catch (const std::bad_alloc&) {
            frame.status = SeriesFrame::Status::failed;
            frame.error = detail::path_text(frames[i]) + ": not enough memory";
        } catch (const std::exception& failure) {
            frame.status = SeriesFrame::Status::failed;
            frame.error = frame_message(frames[i], failure.what());
        }
        // A failure counts only where the frame's turn has come without an earlier failure.
        if (!waited && !run.wait_turn(i, inner)) {
            frame = SeriesFrame();
        }
        turn.decide(frame.status == SeriesFrame::Status::failed);
    };
    // The first frame that joins sets the series' size and pattern, the same with any number of
    // threads; it is read alone, with all the threads.
    ExecutionContext alone;
    alone.cancel = context.cancel;
    alone.thread_limit = context.thread_limit;
    std::size_t first = 0;
    while (first < frames.size() && finder.frames() == 0 && !run.failed_before(first)) {
        add_frame(first, alone);
        ++first;
    }
    // The others as many at once as the budget holds besides the series, each with twice its
    // samples (the frame and what loading it takes) and what measuring it holds.
    std::vector<std::string> warnings;
    std::size_t at_once = 1;
    const unsigned threads = context.thread_count();
    const std::size_t rest = frames.size() - first;
    if (finder.frames() > 0) {
        const std::size_t held = finder.memory_size();
        const std::size_t each =
            2 * (held / series_bytes_per_sample) * sizeof(float) + finder.measuring_memory_size();
        const std::size_t needed = std::max(held + each, finder.finishing_memory_size());
        if (memory_budget < needed) {
            warnings.push_back("the memory budget of " + mebibytes_text(memory_budget) +
                               " is less than the series of defects needs (" +
                               mebibytes_text(needed) + "); its frames are read one at a time");
        }
        const std::size_t room = memory_budget > held ? memory_budget - held : 0;
        at_once =
            std::clamp<std::size_t>(room / std::max<std::size_t>(each, 1), 1,
                                    std::min<std::size_t>(threads, std::max<std::size_t>(rest, 1)));
    }
    ExecutionContext outer = context.part(0.0, 0.8);
    outer.thread_limit = static_cast<unsigned>(at_once);
    ExecutionContext inner;
    inner.cancel = context.cancel;
    inner.thread_limit = std::max(1U, threads / static_cast<unsigned>(at_once));
    detail::parallel_for(rest, 1, outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            add_frame(first + i, inner);
        }
    });
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    for (const SeriesFrame& frame : result) {
        if (frame.status == SeriesFrame::Status::failed && outcome == nullptr) {
            throw ProcessError(frame.error);
        }
    }
    SeriesDefects found = finder.finish(context.part(0.8, 1.0));
    found.report.warnings = std::move(warnings);
    if (outcome != nullptr) {
        *outcome = std::move(result);
    }
    return found;
}

void add_series_defects(Image& map, const Image& series) {
    if (series.empty()) {
        return;
    }
    if (map.empty()) {
        map = Image(series.width(), series.height(), series.channels());
    }
    if (map.width() != series.width() || map.height() != series.height() ||
        map.channels() != series.channels()) {
        return;
    }
    // A sample of the map as correct_defects reads it: NaN and others below the cold code mark
    // nothing.
    const auto code = [](float sample) {
        return sample >= 0.75F ? defect_map_hot : sample >= 0.25F ? defect_map_cold : 0.0F;
    };
    for (std::size_t c = 0; c < map.channels(); ++c) {
        const auto marks = series.plane(c);
        auto target = map.plane(c);
        for (std::size_t i = 0; i < target.size(); ++i) {
            target[i] = std::max(code(target[i]), code(marks[i]));
        }
    }
}

void check_cosmetic_correction(const CosmeticCorrectionOptions& options) {
    DefectCorrectionOptions correction;
    correction.detect = options.detect;
    correction.detection = options.detection;
    check_defect_correction(correction);
    if (options.line_pattern) {
        check_line_pattern(*options.line_pattern);
    }
    if (options.dark_hot_level &&
        (!std::isfinite(*options.dark_hot_level) || *options.dark_hot_level <= 0.0)) {
        throw ParameterError("dark_hot_level", detail::number_text(*options.dark_hot_level) +
                                                   " is not a level above 0");
    }
}

void check_cosmetic_sources(const CosmeticCorrectionOptions& options) {
    if (!options.detect && !options.master_dark && !options.defect_map && !options.defect_list &&
        !options.line_pattern) {
        throw ProcessError("nothing to correct: choose a master dark, a defect map, a defect list "
                           "or detection in the frames");
    }
}

CosmeticDefects cosmetic_defects(const CosmeticCorrectionOptions& options, std::size_t width,
                                 std::size_t height, std::size_t channels,
                                 const ExecutionContext& context, const Image* loaded_dark) {
    check_cosmetic_correction(options);
    CosmeticDefects defects;
    if (!options.master_dark && !options.defect_map && !options.defect_list) {
        return defects;
    }
    defects.map = Image(width, height, channels);
    const auto mark = [&](std::size_t channel, std::size_t index, float code) {
        float& sample = defects.map.plane(channel)[index];
        sample = std::max(sample, code);
    };
    const std::size_t pixels = width * height;
    if (options.master_dark) {
        std::optional<Image> read;
        if (loaded_dark == nullptr) {
            read = load_source(options.io, *options.master_dark, "master dark", context);
        }
        const Image& dark = loaded_dark != nullptr ? *loaded_dark : *read;
        check_source_size(dark, "master dark", *options.master_dark, width, height, channels);
        DefectMapOptions dark_options = options.dark;
        dark_options.neighbours = options.neighbours;
        const DefectMap made =
            make_defect_map(dark, dark_options, detail::path_text(*options.master_dark), context);
        for (std::size_t c = 0; c < made.report.hot.size(); ++c) {
            defects.dark_hot += made.report.hot[c];
            defects.dark_cold += made.report.cold[c];
            defects.dark_columns += made.report.hot_columns[c] + made.report.cold_columns[c];
        }
        defects.warnings.insert(defects.warnings.end(), made.report.warnings.begin(),
                                made.report.warnings.end());
        for (std::size_t c = 0; c < channels; ++c) {
            const auto marks = made.image.plane(made.image.channels() == 1 ? 0 : c);
            const auto samples = dark.plane(dark.channels() == 1 ? 0 : c);
            for (std::size_t i = 0; i < pixels; ++i) {
                mark(c, i, marks[i]);
                if (options.dark_hot_level && samples[i] > *options.dark_hot_level &&
                    marks[i] < 0.75F) {
                    mark(c, i, defect_map_hot);
                    if (c < dark.channels()) {
                        ++defects.dark_hot;
                        if (marks[i] == defect_map_cold) {
                            --defects.dark_cold;
                        }
                    }
                }
            }
        }
    }
    if (options.defect_map) {
        const Image map = load_source(options.io, *options.defect_map, "defect map", context);
        check_source_size(map, "defect map", *options.defect_map, width, height, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            const auto marks = map.plane(map.channels() == 1 ? 0 : c);
            for (std::size_t i = 0; i < pixels; ++i) {
                const float code = marks[i] >= 0.75F   ? defect_map_hot
                                   : marks[i] >= 0.25F ? defect_map_cold
                                                       : 0.0F;
                if (code > 0.0F) {
                    mark(c, i, code);
                    if (c < map.channels()) {
                        ++defects.from_map;
                    }
                }
            }
        }
    }
    if (options.defect_list) {
        std::ifstream file(*options.defect_list, std::ios::binary);
        if (!file) {
            throw ProcessError("cannot read the defect list " +
                               detail::path_text(*options.defect_list));
        }
        std::ostringstream text;
        text << file.rdbuf();
        const std::vector<DefectListEntry> entries = parse_defect_list(text.str());
        std::vector<std::uint8_t> listed(pixels, 0);
        for (const DefectListEntry& entry : entries) {
            const bool vertical = entry.kind == DefectListEntry::Kind::column;
            const std::size_t across = entry.kind == DefectListEntry::Kind::row ? height : width;
            const std::size_t along = entry.kind == DefectListEntry::Kind::row ? width : height;
            const auto outside = [&](const std::string& what) {
                throw ProcessError("the defect list " + detail::path_text(*options.defect_list) +
                                   " names " + entry_text(entry) + ", " + what + " the frames of " +
                                   std::to_string(width) + " x " + std::to_string(height) +
                                   " pixels");
            };
            if (entry.kind == DefectListEntry::Kind::pixel) {
                if (entry.position >= width || entry.row >= height) {
                    outside("outside");
                }
                listed[entry.row * width + entry.position] = 1;
                continue;
            }
            if (entry.position >= across) {
                outside("outside");
            }
            std::size_t first = 0;
            std::size_t last = along - 1;
            if (entry.range) {
                if (entry.range->second >= along) {
                    outside("reaching beyond");
                }
                first = entry.range->first;
                last = entry.range->second;
            }
            for (std::size_t k = first; k <= last; ++k) {
                listed[vertical ? k * width + entry.position : entry.position * width + k] = 1;
            }
        }
        for (std::size_t i = 0; i < pixels; ++i) {
            if (listed[i] == 0) {
                continue;
            }
            ++defects.listed;
            for (std::size_t c = 0; c < channels; ++c) {
                // Cold: correct_defects replaces it also in a star.
                defects.map.plane(c)[i] = defect_map_cold;
            }
        }
    }
    return defects;
}

namespace {

/// The defects of the sources, after settling which way up the dark and the map lie if their files
/// do not say it (detail::settle_row_orders), in options.io. The defects of the map are looked up
/// as the hot pixels of a dark are. frames are paths or one image; called names them.
template <typename Frames>
CosmeticDefects settled_defects(CosmeticCorrectionOptions& options, const Frames& frames,
                                std::size_t width, std::size_t height, std::size_t channels,
                                const std::string& called, const ExecutionContext& context) {
    const std::array<detail::MasterRows, 2> masters{
        {{options.master_dark, "the master dark"}, {options.defect_map, "the defect map"}}};
    const auto rows = detail::settle_row_orders(options.io, masters, frames,
                                                detail::HotPixelsIn::calibrated_frames, context);
    CosmeticDefects defects = cosmetic_defects(options, width, height, channels, context);
    if (rows) {
        const std::vector<std::string> warnings = detail::row_order_warnings(*rows, called);
        defects.warnings.insert(defects.warnings.begin(), warnings.begin(), warnings.end());
    }
    return defects;
}

} // namespace

CosmeticDefects cosmetic_defects(CosmeticCorrectionOptions& options, const Image& image,
                                 const ExecutionContext& context) {
    return settled_defects(options, image, image.width(), image.height(), image.channels(),
                           "the image", context);
}

CosmeticCorrection cosmetic_correct_image(Image& image, const Image* map,
                                          const CosmeticCorrectionOptions& options, Image* replaced,
                                          const ExecutionContext& context) {
    check_cosmetic_correction(options);
    DefectCorrectionOptions correction;
    correction.detect = options.detect;
    correction.detection = options.detection;
    correction.neighbours = options.neighbours;
    CosmeticCorrection result;
    result.neighbours = resolve_defect_neighbours(options.neighbours, image);
    Image before;
    if (replaced != nullptr) {
        before = image;
    }
    result.defects = correct_defects(image, map, correction, context);
    if (replaced != nullptr) {
        Image marks(image.width(), image.height(), image.channels());
        for (std::size_t c = 0; c < image.channels(); ++c) {
            const auto old_values = before.plane(c);
            const auto new_values = image.plane(c);
            auto target = marks.plane(c);
            for (std::size_t i = 0; i < new_values.size(); ++i) {
                if (std::bit_cast<std::uint32_t>(old_values[i]) ==
                    std::bit_cast<std::uint32_t>(new_values[i])) {
                    continue;
                }
                target[i] = new_values[i] > old_values[i] ? defect_map_cold : defect_map_hot;
            }
        }
        marks.metadata().keywords.push_back(
            {"HISTORY", std::monostate{},
             std::string("Starbench cosmetic correction: the samples replaced, 1 lowered, 0.5 "
                         "raised")});
        *replaced = std::move(marks);
    }
    const DefectCorrection& d = result.defects;
    const bool corrected = map != nullptr || options.detect;
    if (corrected) {
        std::erase_if(image.metadata().keywords, [](const HeaderKeyword& keyword) {
            return keyword.name == "DEFHOT" || keyword.name == "DEFCOLD" ||
                   keyword.name == "DEFNAN";
        });
    }
    const auto add_history = [&image](std::string text) {
        image.metadata().keywords.push_back({"HISTORY", std::monostate{}, std::move(text)});
    };
    std::string entry =
        "Starbench cosmetic correction: " + std::to_string(d.replaced + d.without_neighbours) +
        " samples replaced (" + std::to_string(d.from_map) + " marked by the defect sources, " +
        std::to_string(d.found) + " found in the image), " + neighbours_text(result.neighbours);
    add_history(std::move(entry));
    // The sources and the limits, in the words of the correction within a calibration.
    if (map != nullptr) {
        if (options.master_dark) {
            const DefectMapOptions& limits = options.dark;
            add_history("master dark " + detail::path_text(options.master_dark->filename()) +
                        detail::row_order_note(options.io, *options.master_dark));
            std::string text = "dark limits: hot " + detail::number_text(limits.hot_sigma) +
                               " sigma, cold " + detail::number_text(limits.cold_sigma) + " sigma";
            if (limits.hot_share > 0.0 || limits.cold_share > 0.0) {
                text += ", worst " + detail::number_text(limits.hot_share) + " and " +
                        detail::number_text(limits.cold_share);
            }
            if (options.dark_hot_level) {
                text += ", above " + detail::number_text(*options.dark_hot_level);
            }
            add_history(std::move(text));
        }
        if (options.defect_map) {
            add_history("defect map " + detail::path_text(options.defect_map->filename()) +
                        detail::row_order_note(options.io, *options.defect_map));
        }
        if (options.defect_list) {
            add_history("defect list " + detail::path_text(options.defect_list->filename()));
        }
    }
    if (options.detect) {
        const DefectDetectionOptions& detection = options.detection;
        add_history("limits in the frame: hot " + detail::number_text(detection.hot_sigma) +
                    " sigma, cold " + detail::number_text(detection.cold_sigma) + " sigma");
        if (detection.cfa_star_test && result.neighbours == DefectNeighbours::cfa) {
            add_history("stars tested across the CFA colours");
        }
    }
    if (d.star_width.source != StarWidthSource::none) {
        image.metadata().keywords.push_back(
            {"HISTORY", std::monostate{}, "sharpest stars kept: " + star_width_text(d.star_width)});
    }
    if (d.kept_in_stars > 0) {
        image.metadata().keywords.push_back(
            {"HISTORY", std::monostate{},
             std::to_string(d.kept_in_stars) + " hot pixels of the sources kept in stars"});
    }
    if (d.without_neighbours > 0) {
        image.metadata().keywords.push_back({"HISTORY", std::monostate{},
                                             std::to_string(d.without_neighbours) +
                                                 " defects without a valid neighbour set to NaN"});
    }
    if (corrected) {
        auto& keywords = image.metadata().keywords;
        keywords.push_back({"DEFHOT", static_cast<std::int64_t>(d.hot), "hot pixels replaced"});
        keywords.push_back({"DEFCOLD", static_cast<std::int64_t>(d.cold), "cold pixels replaced"});
        keywords.push_back({"DEFNAN", static_cast<std::int64_t>(d.without_neighbours),
                            "defective pixels without neighbours, set to NaN"});
    }
    if (options.line_pattern) {
        result.line_pattern = remove_line_pattern(image, *options.line_pattern, nullptr, context);
        auto& keywords = image.metadata().keywords;
        keywords.push_back(
            {"HISTORY", std::monostate{},
             "Starbench line pattern removal: " + line_pattern_summary(*result.line_pattern)});
        const bool has_noise =
            std::any_of(keywords.begin(), keywords.end(), [](const HeaderKeyword& keyword) {
                return noise_keyword_index(keyword.name).has_value();
            });
        if (result.line_pattern->changed() && has_noise) {
            ExecutionContext quiet = context;
            quiet.progress = {};
            const std::vector<double> noise = channel_noise(image, quiet);
            for (HeaderKeyword& keyword : keywords) {
                const auto index = noise_keyword_index(keyword.name);
                if (index && *index < noise.size()) {
                    keyword.value = noise[*index];
                }
            }
            keywords.push_back({"HISTORY", std::monostate{},
                                std::string("noise NOISEnn: measured again after the line pattern "
                                            "was removed (multiresolution support)")});
        }
    }
    return result;
}

std::filesystem::path cosmetic_output_path(const std::filesystem::path& input,
                                           const CosmeticOutput& output) {
    FileFormat format = FileFormat::fits;
    if (output.format) {
        format = *output.format;
    } else if (const auto from_input = format_from_extension(input);
               from_input && format_keeps_header(*from_input)) {
        format = *from_input;
    }
    std::u8string suffix;
    for (const char c : output.suffix) {
        suffix.push_back(static_cast<char8_t>(c));
    }
    std::filesystem::path name = input.stem();
    name += std::filesystem::path(suffix);
    name += format == FileFormat::xisf ? ".xisf" : ".fits";
    return output.directory / name;
}

CosmeticReport cosmetic_correct_frames(std::span<const std::filesystem::path> frames,
                                       const CosmeticCorrectionOptions& given,
                                       const CosmeticOutput& output,
                                       const ExecutionContext& context) {
    if (frames.empty()) {
        throw ProcessError("the list of frames is empty");
    }
    check_cosmetic_correction(given);
    CosmeticCorrectionOptions options = given;
    if (output.suffix.empty() || output.suffix.find_first_of("/\\") != std::string::npos) {
        throw ProcessError("the suffix of the results must not be empty and must not contain a "
                           "path separator");
    }
    if (output.format && !format_keeps_header(*output.format)) {
        throw ProcessError("results are written as FITS or XISF, not " +
                           std::string(format_name(*output.format)));
    }
    if (output.sample_format != SampleFormat::float32 &&
        output.sample_format != SampleFormat::uint16 &&
        output.sample_format != SampleFormat::uint32) {
        throw ProcessError("results are written as 32-bit floating point or as 16-bit or 32-bit "
                           "unsigned integers, not as " +
                           std::string(sample_format_name(output.sample_format)));
    }
    const FrameIO& io = options.io;
    io.check_destination();
    if (io.write_files && output.directory.empty()) {
        throw ProcessError("no folder for the results is given");
    }
    // The limits of the series, also where it is the only reader of them.
    if (options.series) {
        check_series_defects(series_defect_options(options));
    }
    check_cosmetic_sources(options);

    CosmeticReport report;
    report.frames.resize(frames.size());
    std::map<std::filesystem::path, std::size_t> outputs;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        report.frames[i].input = frames[i];
        report.frames[i].output = cosmetic_output_path(frames[i], output);
        if (!io.write_files) {
            report.frames[i].output.clear();
            continue;
        }
        const auto& result = report.frames[i].output;
        const auto [entry, inserted] = outputs.emplace(result.lexically_normal(), i);
        if (!inserted) {
            throw ProcessError("the inputs " + detail::path_text(frames[entry->second]) + " and " +
                               detail::path_text(frames[i]) + " would both be written to " +
                               detail::path_text(result));
        }
        for (const auto& input : frames) {
            if (!io.images.contains(input) && same_file(result, input)) {
                throw ProcessError("the result of " + detail::path_text(frames[i]) +
                                   " would be written over the input " + detail::path_text(input) +
                                   "; choose another folder or suffix");
            }
        }
    }

    // The sources, for the size of the first frame.
    ImageFileInfo first;
    try {
        first = io.inspect(frames.front());
    } catch (const ImageIoError& error) {
        throw ProcessError("cannot read " + detail::path_text(frames.front()) + ": " +
                           error.what());
    }
    ExecutionContext sources_context = context.part(0.0, 0.1);
    report.sources = settled_defects(options, frames, first.width, first.height, first.channels,
                                     "the frames", sources_context);
    Image map = std::move(report.sources.map);
    report.sources.map = Image();
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // The defects that recur in the series, with one more pass over the frames; a frame that
    // cannot join the series fails, and with stop_on_error the frames after it are left out.
    std::vector<SeriesFrame> series_frames;
    double main_start = 0.1;
    // A single frame is no series: nothing is said about it.
    if (options.series && frames.size() > 1) {
        if (frames.size() >= fewest_series_frames) {
            SeriesDefects series = find_series_defects(
                frames, series_defect_options(options), options.neighbours, output.memory_budget,
                context.part(0.1, 0.4), &series_frames, output.stop_on_error, io);
            add_series_defects(map, series.map);
            report.sources.warnings.insert(report.sources.warnings.end(),
                                           series.report.warnings.begin(),
                                           series.report.warnings.end());
            report.series = std::move(series.report);
            main_start = 0.4;
        } else {
            report.series = SeriesDefectReport{};
            report.series->frames = frames.size();
        }
    }
    const std::string series_entry =
        report.series && report.series->judged
            ? "Starbench cosmetic correction: defects of " + series_defects_text(*report.series)
            : std::string();
    if (io.write_files) {
        std::error_code error;
        std::filesystem::create_directories(output.directory, error);
        if (error || !std::filesystem::is_directory(output.directory)) {
            throw ProcessError("cannot make the folder " + detail::path_text(output.directory) +
                               " for the results" + (error ? ": " + error.message() : std::string()));
        }
    }

    const std::size_t frame_bytes = first.width * first.height * first.channels * sizeof(float);
    const std::size_t bytes_each =
        std::max<std::size_t>((options.line_pattern ? 8 : 4) * frame_bytes, 1);
    const unsigned threads = context.thread_count();
    const std::size_t at_once = std::clamp<std::size_t>(
        output.memory_budget / bytes_each, 1, std::min<std::size_t>(threads, frames.size()));
    ExecutionContext outer = context.part(main_start, 1.0);
    outer.thread_limit = static_cast<unsigned>(at_once);
    ExecutionContext inner;
    inner.cancel = context.cancel;
    inner.thread_limit = std::max(1U, threads / static_cast<unsigned>(at_once));

    SaveOptions save_options;
    save_options.replace_existing = output.overwrite;
    save_options.sample_format = output.sample_format;
    const bool integer_output = io.write_files && output.sample_format != SampleFormat::float32;
    // With stop_on_error a frame is written, or fails, only once the frames before it are
    // decided, and not after one of them failed here: the results do not depend on the threads.
    detail::FirstFailure run(frames.size(), output.stop_on_error);
    // The frames the series' pass did not take: one that failed in it fails, and those it left
    // out after a failure (stop_on_error) are not started.
    std::vector<char> passed_over(frames.size(), 0);
    for (std::size_t i = 0; i < series_frames.size(); ++i) {
        if (series_frames[i].status == SeriesFrame::Status::failed) {
            report.frames[i].status = CosmeticFrame::Status::failed;
            report.frames[i].error = series_frames[i].error;
            passed_over[i] = 1;
        } else if (series_frames[i].status == SeriesFrame::Status::not_started) {
            passed_over[i] = 1;
        }
    }
    context.report_progress(main_start);
    detail::parallel_for(frames.size(), 1, outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            CosmeticFrame& frame = report.frames[i];
            if (run.failed_before(i) || passed_over[i] != 0) {
                run.decide(i, false);
                continue;
            }
            detail::FirstFailure::Turn turn(run, i);
            bool waited = false;
            try {
                if (io.write_files && !output.overwrite && std::filesystem::exists(frame.output)) {
                    throw ProcessError("the result " + detail::path_text(frame.output) +
                                       " exists already; allow overwriting to replace it");
                }
                const ImageFileInfo info = io.inspect(frame.input);
                Image image = io.load(frame.input, inner);
                if (!map.empty() &&
                    (image.width() != map.width() || image.height() != map.height())) {
                    throw ProcessError(
                        detail::path_text(frame.input) + " is " + std::to_string(image.width()) +
                        " x " + std::to_string(image.height()) +
                        " pixels, but the defect sources are " + std::to_string(map.width()) +
                        " x " + std::to_string(map.height()));
                }
                // The neighbours as the series resolved them for the frame.
                CosmeticCorrectionOptions for_frame = options;
                for_frame.neighbours = frame_neighbours(options.neighbours, image, info);
                // From here on the header names the pattern of the pixels by itself, as in the
                // result; the description of the file must not be counted in again.
                name_cfa_pattern_as_loaded(image, info);
                frame.correction = cosmetic_correct_image(image, map.empty() ? nullptr : &map,
                                                          for_frame, nullptr, inner);
                if (!series_entry.empty()) {
                    image.metadata().keywords.push_back(
                        {"HISTORY", std::monostate{}, series_entry});
                }
                if (integer_output) {
                    image.metadata().keywords.push_back(
                        {"HISTORY", std::monostate{},
                         std::string("stored as integers: values limited to 0 to 1, NaN "
                                     "stored as 0")});
                }
                if (context.cancel_requested()) {
                    throw ProcessCancelled();
                }
                SaveOptions for_file = save_options;
                for_file.format =
                    frame.output.extension() == ".xisf" ? FileFormat::xisf : FileFormat::fits;
                waited = true;
                if (!run.wait_turn(i, context)) {
                    frame.correction = {};
                    turn.decide(false);
                    continue;
                }
                if (io.write_files) {
                    frame.limited =
                        detail::save_frame(output.before_publish, image, frame.output, for_file)
                            .limited;
                }
                if (io.receive) {
                    io.receive(i, cosmetic_output_path(frame.input, output), std::move(image));
                }
                frame.status = CosmeticFrame::Status::corrected;
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const std::bad_alloc&) {
                frame.status = CosmeticFrame::Status::failed;
                frame.error = detail::path_text(frame.input) + ": not enough memory";
            } catch (const std::exception& failure) {
                frame.status = CosmeticFrame::Status::failed;
                frame.error = frame_message(frame.input, failure.what());
            }
            // A failure counts only where the frame's turn has come without an earlier one.
            if (frame.status == CosmeticFrame::Status::failed && !waited &&
                !run.wait_turn(i, context)) {
                frame.status = CosmeticFrame::Status::not_started;
                frame.error.clear();
                frame.correction = {};
            }
            turn.decide(frame.status == CosmeticFrame::Status::failed);
        }
    });
    for (const CosmeticFrame& frame : report.frames) {
        report.corrected += frame.status == CosmeticFrame::Status::corrected ? 1U : 0U;
        report.failed += frame.status == CosmeticFrame::Status::failed ? 1U : 0U;
    }
    return report;
}

} // namespace starbench
