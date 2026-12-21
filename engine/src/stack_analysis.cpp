// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/stack_analysis.h>

#include "frames/frame_set.h"
#include "frames/integration_frames.h"
#include "frames/integration_pixel.h"
#include "process/parallel.h"

#include <starbench/colour_filter_array.h>
#include <starbench/common_area.h>
#include <starbench/flux_scale.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_weight.h>
#include <starbench/psf_signal.h>
#include <starbench/result_metadata.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>

namespace starbench {

namespace {

constexpr float absent = std::numeric_limits<float>::quiet_NaN();

ImageMetadata stack_header(const detail::FrameSet& frames, std::size_t first, std::size_t step,
                           const std::string& history) {
    std::vector<MetadataSource> sources;
    std::vector<const ImageMetadata*> headers;
    for (auto i = first; i < frames.count(); i += step) {
        const auto& info = frames.reader(i).info();
        headers.push_back(&info.metadata);
        sources.push_back({&info.metadata, std::to_string(i + 1), info.width, info.height});
    }
    auto header = result_metadata(sources, frames.width(), frames.height()).metadata;
    remove_common_area(header);
    remove_flux_scale(header);
    std::erase_if(header.keywords, [](const HeaderKeyword& k) {
        return k.name == "NCOMBINE" || is_weight_keyword(k.name) || is_psf_signal_keyword(k.name) ||
               detail::is_integration_noise_keyword(k.name) ||
               (k.name.starts_with('M') && detail::is_integration_noise_keyword(k.name.substr(1)));
    });
    detail::write_integration_observation(header, headers);
    header.keywords.push_back(
        {"NCOMBINE", static_cast<std::int64_t>(headers.size()), "number of frames combined"});
    header.keywords.push_back({"HISTORY", {}, history});
    return header;
}

// The same median for the star grid and the aligned residuals. With no track the samples
// instead contribute to the two sums separately, counting only finite samples in each.
void combine(const detail::FrameStrip& strip, const detail::FrameSet& frames, Image& first,
             Image* second, const ExecutionContext& context) {
    const auto width = frames.width();
    detail::parallel_for(
        strip.rows() * frames.channels(), 1, context, [&](std::size_t begin, std::size_t end) {
            std::vector<const float*> row(frames.count());
            std::vector<double> samples;
            samples.reserve(frames.count());
            for (auto j = begin; j < end; ++j) {
                const auto c = j / strip.rows();
                const auto r = j % strip.rows();
                for (std::size_t k = 0; k < frames.count(); ++k) {
                    row[k] = strip.row(k, c, r);
                }
                const auto offset = (c * frames.height() + strip.first_row() + r) * width;
                for (std::size_t x = 0; x < width; ++x) {
                    if (!second) {
                        samples.clear();
                        for (const auto* input : row) {
                            if (std::isfinite(input[x])) {
                                samples.push_back(input[x]);
                            }
                        }
                        first.samples()[offset + x] =
                            samples.empty() ? absent
                                            : static_cast<float>(detail::median_in_place(samples));
                    } else {
                        double sums[2]{};
                        std::size_t counts[2]{};
                        for (std::size_t k = 0; k < frames.count(); ++k) {
                            if (std::isfinite(row[k][x])) {
                                sums[k % 2] += row[k][x];
                                ++counts[k % 2];
                            }
                        }
                        const auto mean = [&](std::size_t k) {
                            return counts[k] ? static_cast<float>(sums[k] /
                                                                  static_cast<double>(counts[k]))
                                             : absent;
                        };
                        first.samples()[offset + x] = mean(0);
                        second->samples()[offset + x] = mean(1);
                    }
                }
            }
        });
}

// Read the rows needed by one shifted strip. Subtract the stationary field before bilinear
// sampling so even a sharp star crossing the path contributes only its variation. Do not mix
// in missing neighbours with zero weight, including at the last row and column.
void residuals(const detail::FrameSet& frames, const Image& stars, const CometTrack& track,
               std::size_t k, std::size_t top, std::size_t rows, std::span<float> out,
               const ExecutionContext& context) {
    // Divide last. A round-off error at an integral shift must not introduce a
    // second sample of negligible weight, which could be missing or outside the frame.
    const auto displacement = [k, last = static_cast<double>(frames.count() - 1)](double delta) {
        const double shift = delta * (static_cast<double>(k) - 0.5 * last) / last;
        const double nearest = std::round(shift);
        const double tolerance =
            4 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::abs(delta));
        return std::abs(shift - nearest) <= tolerance ? nearest : shift;
    };
    const auto w = static_cast<std::ptrdiff_t>(frames.width());
    const auto h = static_cast<std::ptrdiff_t>(frames.height());
    const double dx = displacement(track.last_x - track.first_x);
    const double dy = displacement(track.last_y - track.first_y);
    const auto ix = static_cast<std::ptrdiff_t>(std::floor(dx));
    const auto iy = static_cast<std::ptrdiff_t>(std::floor(dy));
    const double fx = dx - std::floor(dx);
    const double fy = dy - std::floor(dy);
    const auto start = static_cast<std::ptrdiff_t>(top) + iy;
    const auto first = std::max<std::ptrdiff_t>(0, start);
    const auto last = std::min(h, start + static_cast<std::ptrdiff_t>(rows) + (fy > 0));
    std::ranges::fill(out, absent);
    if (last <= first) {
        return;
    }
    const auto length = static_cast<std::size_t>(last - first) * frames.width();
    std::vector<float> input(length * frames.channels());
    frames.read_rows(k, static_cast<std::size_t>(first), static_cast<std::size_t>(last - first),
                     input);
    for (std::size_t c = 0; c < frames.channels(); ++c) {
        const auto* raw = input.data() + c * length;
        const auto* fixed = stars.plane(c).data() + first * w;
        const auto pixel = [&](std::ptrdiff_t pos) {
            return static_cast<double>(raw[pos]) - fixed[pos];
        };
        const auto line = [&](std::ptrdiff_t pos) {
            return fx > 0 ? (1 - fx) * pixel(pos) + fx * pixel(pos + 1) : pixel(pos);
        };
        for (std::size_t r = 0; r < rows; ++r) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const auto y = start + static_cast<std::ptrdiff_t>(r);
            if (y < first || y + (fy > 0) >= last) {
                continue;
            }
            auto* target = out.data() + (c * rows + r) * frames.width();
            for (auto x = std::max<std::ptrdiff_t>(0, -ix); x < std::min(w, w - ix - (fx > 0));
                 ++x) {
                const auto pos = (y - first) * w + x + ix;
                target[x] = static_cast<float>(fy > 0 ? (1 - fy) * line(pos) + fy * line(pos + w)
                                                      : line(pos));
            }
        }
    }
}

void stack_comet(const detail::FrameSet& frames, const Image& stars, Image& comet,
                 const CometTrack& track, std::size_t capacity, const ExecutionContext& context) {
    const auto count = frames.count();
    const auto height = frames.height();
    const auto width = frames.width();
    const auto channels = frames.channels();
    for (std::size_t top = 0; top < height; top += capacity) {
        const auto rows = std::min(capacity, height - top);
        const auto length = rows * channels * width;
        const auto part =
            context.part(static_cast<double>(top) / static_cast<double>(height),
                         static_cast<double>(top + rows) / static_cast<double>(height));
        std::vector<float> shifted(length * count);
        detail::parallel_for(count, 1, part.part(0, 0.6), [&](std::size_t begin, std::size_t end) {
            for (auto k = begin; k < end; ++k) {
                residuals(frames, stars, track, k, top, rows,
                          std::span(shifted).subspan(k * length, length), context);
            }
        });
        combine({shifted.data(), top, rows, rows, width, channels}, frames, comet, nullptr,
                part.part(0.6, 1));
    }
}

} // namespace

AnalysedStack analyse_stack(std::span<const std::filesystem::path> paths,
                            std::optional<CometTrack> track, const ExecutionContext& context,
                            const FrameIO& io) {
    if (paths.size() < (track ? 3U : 2U)) {
        throw ProcessError(track ? "Choose at least three registered lights for a comet."
                                 : "Choose at least two registered lights for a split.");
    }
    namespace fs = std::filesystem;
    std::set<fs::path> unique;
    std::vector<fs::path> linked;
    for (const auto& path : paths) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        auto key = path;
        if (!io.images.contains(path)) {
            std::error_code error;
            const auto resolved = fs::canonical(path, error);
            if (!error)
                key = resolved;
            // Canonical paths resolve symbolic links. Only files with multiple hard links
            // need the more expensive pairwise identity check.
            if (fs::hard_link_count(path, error) > 1 && !error) {
                for (const auto& other : linked) {
                    if (fs::equivalent(path, other, error) && !error)
                        throw ProcessError("Choose each registered light only once.");
                }
                linked.push_back(path);
            }
        }
        if (!unique.insert(key).second) {
            throw ProcessError("Choose each registered light only once.");
        }
    }
    detail::FrameSet frames(paths, io);
    const auto w = frames.width();
    const auto h = frames.height();
    const auto channels = frames.channels();
    if (track) {
        const auto inside = [](double value, std::size_t size) {
            return value >= 0 && value <= static_cast<double>(size - 1);
        };
        if (!inside(track->first_x, w) || !inside(track->first_y, h) || !inside(track->last_x, w) ||
            !inside(track->last_y, h) ||
            (track->first_x == track->last_x && track->first_y == track->last_y)) {
            throw ProcessError("Choose two different comet positions inside the registered image.");
        }
    }
    std::vector<MetadataSource> sources;
    for (std::size_t k = 0; k < frames.count(); ++k) {
        const auto& info = frames.reader(k).info();
        sources.push_back({&info.metadata, std::to_string(k + 1), w, h});
        const auto cfa = read_cfa_pattern(info.metadata, channels, h, &info);
        if (cfa.pattern || cfa.unrecognised || info.format == FileFormat::raw) {
            throw ProcessError("Debayer colour lights and register them before stacking.");
        }
    }
    const auto solution = carried_solution(sources, w, h);
    for (const auto& note : solution.notes) {
        if (!solution.source)
            throw ProcessError(note);
        context.report_caution(note);
    }
    // Leave room for all three outputs and the extra row of each bilinear read.
    const auto budget = default_frame_memory_budget();
    const auto strips = std::min(budget / 4, std::size_t{256} << 20U);
    if (w > (budget - strips) / (3 * sizeof(float)) / h / channels ||
        w > strips / (3 * sizeof(float)) / frames.count() / channels) {
        throw ProcessError("The stack exceeds the memory budget. Crop the registered frames.");
    }
    const auto capacity = strips / (3 * sizeof(float)) / frames.count() / channels / w;
    frames.decode_indirect_frames({}, budget, context.part(0, 0.1));
    AnalysedStack output{Image::uninitialized(w, h, channels), Image::uninitialized(w, h, channels),
                         Image::uninitialized(w, h, channels)};
    {
        detail::BackgroundTasks tasks;
        detail::FrameStackClock clock;
        std::vector<std::size_t> indices(frames.count());
        std::iota(indices.begin(), indices.end(), std::size_t{0});
        detail::read_strips(
            frames, {indices, 0, h, capacity}, context.part(0.1, track ? 0.45 : 0.9), tasks, [] {},
            [&](const detail::FrameStrip& strip, const ExecutionContext& part) {
                combine(strip, frames, output.first, track ? nullptr : &output.second, part);
            },
            clock);
    }
    if (track) {
        stack_comet(frames, output.first, output.second, *track, capacity, context.part(0.45, 0.9));
        output.first.metadata() = stack_header(frames, 0, 1, "Star-aligned median");
        output.second.metadata() = stack_header(frames, 0, 1, "Comet-aligned median residual");
        output.result.metadata() = stack_header(frames, 0, 1, "Stars plus comet at mid-track");
    } else {
        output.first.metadata() = stack_header(frames, 0, 2, "Mean of odd frames");
        output.second.metadata() = stack_header(frames, 1, 2, "Mean of even frames");
        output.result.metadata() =
            stack_header(frames, 0, 1, "Mean of odd minus mean of even frames");
        // A signed residual is not an exposure. Do not feed the total observing time of
        // both halves back to tools that interpret it as the integration time of a light.
        std::erase_if(output.result.metadata().keywords, [](const HeaderKeyword& k) {
            return k.name == "EXPTIME" || k.name == "TEXPTIME" || k.name == "EXPOSURE" ||
                   k.name == "DIT" || k.name == "DARKTIME";
        });
    }
    double squares = 0;
    std::size_t valid = 0;
    for (std::size_t i = 0; i < output.result.sample_count(); ++i) {
        if (i % 65536 == 0) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            context.report_progress(0.9 + 0.1 * static_cast<double>(i) /
                                              static_cast<double>(output.result.sample_count()));
        }
        const float a = output.first.samples()[i];
        const float b = output.second.samples()[i];
        const float value = track ? a + (std::isfinite(b) ? b : 0.0F) : a - b;
        output.result.samples()[i] = value;
        if (std::isfinite(a) && std::isfinite(b)) {
            ++valid;
            if (!track) {
                squares += static_cast<double>(value) * value;
            }
        }
    }
    if (!valid) {
        throw ProcessError("The stacks have no finite samples in common.");
    }
    output.rms = std::sqrt(squares / static_cast<double>(valid));
    context.report_progress(1.0);
    return output;
}

} // namespace starbench
