// SPDX-License-Identifier: GPL-3.0-or-later

#include "transform_preview.h"

#include "background.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <exception>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// How many reductions a cache keeps at most.
constexpr std::size_t kept_reductions = 24;
/// The margin around what the view shows, as a fraction of it on each side.
constexpr double grid_margin = 0.1;
/// How many blocks a grid has at most, in pixels of the view.
constexpr double blocks_per_view_pixel = 2.5;
/// The layer name of the preview's documents; never shown.
constexpr const char* preview_layer_name = "Preview";

/// Runs work(begin, end) over the rows 0 to rows on up to threads threads, the calling one
/// included; rethrows the first exception of a thread.
void parallel_rows(std::size_t rows, unsigned threads,
                   const std::function<void(std::size_t, std::size_t)>& work) {
    const std::size_t count =
        std::clamp<std::size_t>((rows + 7) / 8, 1, std::max<unsigned>(threads, 1U));
    if (count == 1) {
        work(0, rows);
        return;
    }
    const std::size_t per = (rows + count - 1) / count;
    std::vector<std::exception_ptr> failures(count);
    std::vector<std::thread> workers;
    workers.reserve(count - 1);
    const auto run = [&](std::size_t part) {
        try {
            work(std::min(rows, part * per), std::min(rows, (part + 1) * per));
        } catch (...) {
            failures[part] = std::current_exception();
        }
    };
    for (std::size_t part = 1; part < count; ++part) {
        workers.emplace_back(run, part);
    }
    run(0);
    for (std::thread& worker : workers) {
        worker.join();
    }
    for (const std::exception_ptr& failure : failures) {
        if (failure) {
            std::rethrow_exception(failure);
        }
    }
}

/// The image reduced by the mean of step x step blocks from its top left corner, NaN left out
/// (NaN where a block has nothing else).
Image reduce(const Image& image, std::size_t step, unsigned threads) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t columns = (width + step - 1) / step;
    const std::size_t rows = (height + step - 1) / step;
    Image result = Image::uninitialized(columns, rows, image.channels());
    parallel_rows(rows, threads, [&](std::size_t begin, std::size_t end) {
        std::vector<double> sums(columns);
        std::vector<std::size_t> counts(columns);
        for (std::size_t channel = 0; channel < image.channels(); ++channel) {
            const float* source = image.plane(channel).data();
            float* target = result.plane(channel).data();
            for (std::size_t v = begin; v < end; ++v) {
                std::fill(sums.begin(), sums.end(), 0.0);
                std::fill(counts.begin(), counts.end(), 0);
                for (std::size_t y = v * step; y < std::min(height, (v + 1) * step); ++y) {
                    const float* row = source + y * width;
                    for (std::size_t u = 0; u < columns; ++u) {
                        const std::size_t last = std::min(width, (u + 1) * step);
                        for (std::size_t x = u * step; x < last; ++x) {
                            const float sample = row[x];
                            if (!std::isnan(sample)) {
                                sums[u] += static_cast<double>(sample);
                                ++counts[u];
                            }
                        }
                    }
                }
                for (std::size_t u = 0; u < columns; ++u) {
                    target[v * columns + u] =
                        counts[u] > 0 ? static_cast<float>(sums[u] / static_cast<double>(counts[u]))
                                      : std::numeric_limits<float>::quiet_NaN();
                }
            }
        }
    });
    return result;
}

/// The blocks of the grid cut from an image reduced by the grid's step.
Image cut(const Image& reduced, const PreviewGrid& grid) {
    Image result = Image::uninitialized(grid.columns, grid.rows, reduced.channels());
    for (std::size_t channel = 0; channel < reduced.channels(); ++channel) {
        const float* source = reduced.plane(channel).data();
        float* target = result.plane(channel).data();
        for (std::size_t v = 0; v < grid.rows; ++v) {
            const float* row = source + (grid.top + v) * reduced.width() + grid.left;
            std::copy(row, row + grid.columns, target + v * grid.columns);
        }
    }
    return result;
}

/// The image on the grid: reduced (kept in the cache) and cut.
Image on_grid(const std::shared_ptr<const Image>& image, const PreviewGrid& grid,
              PreviewCache& cache, unsigned threads) {
    return cut(*cache.reduced(image, grid.step, threads), grid);
}

/// The position of the entry with the identifier in the stack.
std::size_t position_in(const PreviewStack& stack, LayerId id) {
    for (std::size_t i = 0; i < stack.layers.size(); ++i) {
        if (stack.layers[i].id == id) {
            return i;
        }
    }
    throw std::logic_error("transform preview: a group the stack does not have");
}

/// Whether the entry at position lies in the group (at any depth).
bool lies_in(const PreviewStack& stack, std::size_t position, LayerId group) {
    for (LayerId parent = stack.layers[position].parent; parent != LayerId{};
         parent = stack.layers[position_in(stack, parent)].parent) {
        if (parent == group) {
            return true;
        }
    }
    return false;
}

/// Whether the entry at position shows: it is visible, and so are the groups it is in.
bool shows(const PreviewStack& stack, std::size_t position) {
    for (std::size_t at = position;;) {
        if (!stack.layers[at].visible) {
            return false;
        }
        if (stack.layers[at].parent == LayerId{}) {
            return true;
        }
        at = position_in(stack, stack.layers[at].parent);
    }
}

/// The lowest position of what is composed below the active layer: the bottom of the outermost
/// group it is in, or its own position if it is in none.
std::size_t outer_start(const PreviewStack& stack) {
    if (stack.layers[stack.active].parent == LayerId{}) {
        return stack.active;
    }
    std::size_t outer = position_in(stack, stack.layers[stack.active].parent);
    while (stack.layers[outer].parent != LayerId{}) {
        outer = position_in(stack, stack.layers[outer].parent);
    }
    std::size_t start = outer;
    while (start > 0 && lies_in(stack, start - 1, stack.layers[outer].id)) {
        --start;
    }
    return start;
}

/// Puts the newly added entry (at the top of the document, so at its top level) into a group of
/// the document, at the top of the layers in it.
void put_into(Document& document, LayerId id, LayerId group) {
    if (group != LayerId{}) {
        document.move_layer(id, group, document.children(group).size());
    }
}

/// Adds a layer of the stack, on the grid, at the top of the document, into the group.
void add_layer(Document& document, const PreviewLayer& layer, LayerId group,
               const PreviewGrid& grid, PreviewCache& cache, unsigned threads) {
    const std::size_t position = document.layer_count();
    const LayerId id = layer.kind == LayerKind::pixel
                           ? document.add_pixel_layer(on_grid(layer.pixels, grid, cache, threads),
                                                      preview_layer_name, position)
                           : document.add_adjustment_layer(*layer.process, *layer.parameters,
                                                           preview_layer_name, position);
    put_into(document, id, group);
    if (layer.opacity != 1.0) {
        document.set_layer_opacity(id, layer.opacity);
    }
    if (layer.blend_mode != BlendMode::normal) {
        document.set_layer_blend_mode(id, layer.blend_mode);
    }
    if (layer.mask != nullptr) {
        document.set_layer_mask(id, on_grid(layer.mask, grid, cache, threads));
        document.set_layer_mask_enabled(id, layer.mask_enabled);
    }
}

/// Copies entries of the stack into a small document on the grid, with their groups.
struct Mirror {
    const PreviewStack& stack;
    const PreviewGrid& grid;
    PreviewCache& cache;
    unsigned threads;
    /// Where the active layer goes, found while copying.
    LayerId active_group{};
    std::size_t active_index = 0;

    /// Copies the entry at position (a group with everything in it) into the group of the
    /// document; the active layer is not copied but its place noted.
    void copy(Document& document, std::size_t position, LayerId group) {
        const PreviewLayer& layer = stack.layers[position];
        if (position == stack.active) {
            active_group = group;
            active_index = document.children(group).size();
            return;
        }
        const bool holds_active =
            layer.kind == LayerKind::group && lies_in(stack, stack.active, layer.id);
        if (!layer.visible && !holds_active) {
            return;
        }
        if (layer.kind != LayerKind::group) {
            add_layer(document, layer, group, grid, cache, threads);
            return;
        }
        const LayerId id = document.add_group(preview_layer_name, document.layer_count());
        put_into(document, id, group);
        if (!layer.visible) {
            document.set_layer_visible(id, false);
        }
        if (layer.opacity != 1.0) {
            document.set_layer_opacity(id, layer.opacity);
        }
        if (layer.mask != nullptr) {
            document.set_layer_mask(id, on_grid(layer.mask, grid, cache, threads));
            document.set_layer_mask_enabled(id, layer.mask_enabled);
        }
        const std::size_t start = [&] {
            std::size_t at = position;
            while (at > 0 && lies_in(stack, at - 1, layer.id)) {
                --at;
            }
            return at;
        }();
        for (std::size_t i = start; i < position; ++i) {
            if (stack.layers[i].parent == layer.id) {
                copy(document, i, id);
            }
        }
    }

    /// Copies the entries at the top level from the position from upwards, below the position
    /// to.
    void copy_top_level(Document& document, std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
            if (stack.layers[i].parent == LayerId{}) {
                copy(document, i, LayerId{});
            }
        }
    }
};

/// The document of the composite below the active layer (below the outermost group it is in) as
/// its bottom layer, and the layers above it, with the groups around it and the layers below it
/// in them; the place of the active layer in it is noted in the result.
PreviewBelow below_document(const PreviewStack& stack, std::uint64_t stack_number,
                            const PreviewGrid& grid, PreviewCache& cache,
                            const HistoryStorage& storage, const ExecutionContext& context) {
    const unsigned threads = context.thread_count();
    const std::size_t start = outer_start(stack);
    Mirror mirror{.stack = stack, .grid = grid, .cache = cache, .threads = threads};
    Image bottom(grid.columns, grid.rows, stack.channels);
    bool any_below = false;
    for (std::size_t i = 0; i < start; ++i) {
        any_below = any_below || shows(stack, i);
    }
    if (any_below) {
        Document lower(Image(grid.columns, grid.rows, stack.channels), storage);
        mirror.copy_top_level(lower, 0, start);
        bottom = *lower.render(context);
    }
    auto document = std::make_shared<Document>(std::move(bottom), storage);
    mirror.copy_top_level(*document, start, stack.layers.size());
    return PreviewBelow{.stack = stack_number,
                        .grid = grid,
                        .document = std::move(document),
                        .group = mirror.active_group,
                        .index = mirror.active_index};
}

/// A sample of a reduced image at the point (x, y) of its index coordinates (the centre of
/// pixel (i, j) at x = i, y = j), bilinear or nearest, clamped to the edge. Samples with a weight
/// of 0 do not count, so a NaN beside the point stays out.
float sample_at(const float* plane, std::size_t width, std::size_t height, double x, double y,
                bool nearest) {
    const auto last_x = static_cast<double>(width - 1);
    const auto last_y = static_cast<double>(height - 1);
    if (nearest) {
        const auto i = static_cast<std::size_t>(std::clamp(std::floor(x + 0.5), 0.0, last_x));
        const auto j = static_cast<std::size_t>(std::clamp(std::floor(y + 0.5), 0.0, last_y));
        return plane[j * width + i];
    }
    const double x0 = std::floor(x);
    const double y0 = std::floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    const auto i0 = static_cast<std::size_t>(std::clamp(x0, 0.0, last_x));
    const auto i1 = static_cast<std::size_t>(std::clamp(x0 + 1.0, 0.0, last_x));
    const auto j0 = static_cast<std::size_t>(std::clamp(y0, 0.0, last_y));
    const auto j1 = static_cast<std::size_t>(std::clamp(y0 + 1.0, 0.0, last_y));
    double value = 0.0;
    const auto add = [&](double weight, std::size_t i, std::size_t j) {
        if (weight > 0.0) {
            value += weight * static_cast<double>(plane[j * width + i]);
        }
    };
    add((1.0 - fx) * (1.0 - fy), i0, j0);
    add(fx * (1.0 - fy), i1, j0);
    add((1.0 - fx) * fy, i0, j1);
    add(fx * fy, i1, j1);
    return static_cast<float>(value);
}

/// The cosine and the sine of an angle in degrees, exact at multiples of 90 degrees.
std::pair<double, double> turn_of(double degrees) {
    double angle = std::fmod(degrees, 360.0);
    if (angle < 0.0) {
        angle += 360.0;
    }
    if (angle == 0.0 || angle >= 360.0) {
        return {1.0, 0.0};
    }
    if (angle == 90.0) {
        return {0.0, 1.0};
    }
    if (angle == 180.0) {
        return {-1.0, 0.0};
    }
    if (angle == 270.0) {
        return {0.0, -1.0};
    }
    const double radians = angle * std::numbers::pi / 180.0;
    return {std::cos(radians), std::sin(radians)};
}

/// The blocks of the view in an image of width x height pixels with a margin of fraction of what
/// the view shows on each side, for the given step or (without one) the step the view needs.
PreviewGrid grid_of(const ImageView& view, std::size_t width, std::size_t height, double margin,
                    std::optional<std::size_t> fixed_step) {
    const QPointF from = view.image_point_at(QPointF(0.0, 0.0));
    const QPointF to = view.image_point_at(QPointF(view.width(), view.height()));
    const double margin_x = (to.x() - from.x()) * margin;
    const double margin_y = (to.y() - from.y()) * margin;
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    const double left = std::clamp(from.x() - margin_x, 0.0, w);
    const double right = std::clamp(to.x() + margin_x, 0.0, w);
    const double top = std::clamp(from.y() - margin_y, 0.0, h);
    const double bottom = std::clamp(to.y() + margin_y, 0.0, h);
    if (right <= left || bottom <= top || view.scale() <= 0.0) {
        return {};
    }
    const double ratio = view.devicePixelRatioF();
    const double view_pixels =
        std::max(1.0, static_cast<double>(view.width()) * static_cast<double>(view.height()) *
                          ratio * ratio);
    std::size_t step = fixed_step.value_or(
        std::max<std::size_t>(1, static_cast<std::size_t>(std::floor(1.0 / view.scale() + 1e-9))));
    for (;;) {
        PreviewGrid grid;
        grid.step = step;
        const auto blocks = [&](double from_point, double to_point, std::size_t size) {
            const auto s = static_cast<double>(step);
            const auto first = static_cast<std::size_t>(std::floor(from_point / s));
            const std::size_t end = std::min(static_cast<std::size_t>(std::ceil(to_point / s)),
                                             (size + step - 1) / step);
            return std::pair{first, end > first ? end - first : 0};
        };
        std::tie(grid.left, grid.columns) = blocks(left, right, width);
        std::tie(grid.top, grid.rows) = blocks(top, bottom, height);
        const auto count = static_cast<double>(grid.columns) * static_cast<double>(grid.rows);
        if (fixed_step || count <= std::max(blocks_per_view_pixel * view_pixels, 65536.0) ||
            step >= std::max(width, height)) {
            return grid;
        }
        ++step;
    }
}

/// Whether the grid holds every block of other (of the same step).
bool contains(const PreviewGrid& grid, const PreviewGrid& other) {
    return grid.step == other.step && other.left >= grid.left && other.top >= grid.top &&
           other.left + other.columns <= grid.left + grid.columns &&
           other.top + other.rows <= grid.top + grid.rows;
}

HistoryStorage preview_storage() {
    // The preview's documents keep nothing of their histories: they are dropped at once.
    HistorySettings settings;
    settings.memory_budget = 0;
    return HistoryStorage(settings);
}

double milliseconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

} // namespace

PreviewStack preview_stack(const Document& document, LayerId layer) {
    PreviewStack stack;
    stack.width = document.width();
    stack.height = document.height();
    stack.channels = document.channels();
    stack.active = document.position_of(layer);
    stack.layers.reserve(document.layer_count());
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        const Layer& source = document.layer_at(i);
        stack.layers.push_back(PreviewLayer{.id = source.id(),
                                            .parent = source.parent(),
                                            .kind = source.kind(),
                                            .visible = source.visible(),
                                            .opacity = source.opacity(),
                                            .blend_mode = source.blend_mode(),
                                            .pixels = source.pixels(),
                                            .mask = source.mask(),
                                            .mask_enabled = source.mask_enabled(),
                                            .process = source.process(),
                                            .parameters = source.parameters()});
    }
    return stack;
}

bool adjustment_above(const PreviewStack& stack) {
    for (std::size_t i = stack.active + 1; i < stack.layers.size(); ++i) {
        if (stack.layers[i].kind == LayerKind::adjustment && shows(stack, i)) {
            return true;
        }
    }
    return false;
}

PreviewGrid preview_grid(const ImageView& view, std::size_t width, std::size_t height) {
    return grid_of(view, width, height, grid_margin, std::nullopt);
}

std::shared_ptr<const Image> PreviewCache::reduced(const std::shared_ptr<const Image>& image,
                                                   std::size_t step, unsigned threads) {
    if (step <= 1) {
        return image;
    }
    const std::pair key{image.get(), step};
    {
        const std::lock_guard lock(mutex_);
        if (const auto found = entries_.find(key); found != entries_.end()) {
            found->second.used = ++uses_;
            return found->second.reduced;
        }
    }
    auto result = std::make_shared<const Image>(reduce(*image, step, threads));
    const std::lock_guard lock(mutex_);
    if (entries_.size() >= kept_reductions) {
        // The one used longest ago goes.
        entries_.erase(
            std::min_element(entries_.begin(), entries_.end(), [](const auto& a, const auto& b) {
                return a.second.used < b.second.used;
            }));
    }
    entries_[key] = Entry{image, result, ++uses_};
    return result;
}

void PreviewCache::clear() {
    const std::lock_guard lock(mutex_);
    entries_.clear();
}

TransformFrame compute_transform_preview(const PreviewStack& stack, std::uint64_t stack_number,
                                         const LayerTransform& transform,
                                         Interpolation interpolation, const PreviewGrid& grid,
                                         PreviewCache& cache, PreviewBelow& below,
                                         const HistoryStorage& storage,
                                         const ExecutionContext& context) {
    const unsigned threads = context.thread_count();
    if (below.document == nullptr || below.stack != stack_number || below.grid != grid) {
        below = below_document(stack, stack_number, grid, cache, storage, context);
    }
    const PreviewLayer& layer = stack.layers[stack.active];
    const bool pixel_layer = layer.kind == LayerKind::pixel;
    // The rule of the engine for what the layer no longer covers (starbench/layer_transform.h);
    // the bottom layer is the one at position 0 of the stack, in a group or not, as there.
    const bool bottom_without_mask = pixel_layer && stack.active == 0 && layer.mask == nullptr;
    const bool coverage_mask = pixel_layer && !bottom_without_mask && layer.mask == nullptr;
    const bool makes_mask = layer.mask != nullptr || coverage_mask;

    // Read from the layer reduced so far that a block of the grid covers about one of its pixels.
    const double largest_scale = std::max(std::abs(transform.scale_x), std::abs(transform.scale_y));
    const std::size_t more =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::floor(1.0 / largest_scale)));
    const std::size_t source_step = grid.step * more;
    const auto source_of = [&](const std::shared_ptr<const Image>& image) {
        return cache.reduced(cache.reduced(image, grid.step, threads), more, threads);
    };
    const std::shared_ptr<const Image> pixels = pixel_layer ? source_of(layer.pixels) : nullptr;
    const std::shared_ptr<const Image> mask =
        layer.mask != nullptr ? source_of(layer.mask) : nullptr;

    std::optional<Image> new_pixels;
    if (pixel_layer) {
        new_pixels = Image::uninitialized(grid.columns, grid.rows, stack.channels);
    }
    std::optional<Image> new_mask;
    if (makes_mask) {
        new_mask = Image::uninitialized(grid.columns, grid.rows, 1);
    }

    const ShapePoint pivot = transform_pivot(transform, stack.width, stack.height);
    const auto [cos, sin] = turn_of(transform.rotation);
    const auto width = static_cast<double>(stack.width);
    const auto height = static_cast<double>(stack.height);
    const auto step = static_cast<double>(grid.step);
    const auto source = static_cast<double>(source_step);
    const double reach_x = std::abs(transform.scale_x) / step;
    const double reach_y = std::abs(transform.scale_y) / step;
    const bool nearest = interpolation == Interpolation::nearest;
    std::atomic<bool> uncovered{false};
    parallel_rows(grid.rows, threads, [&](std::size_t begin, std::size_t end) {
        bool any_uncovered = false;
        for (std::size_t v = begin; v < end; ++v) {
            const double py = (static_cast<double>(grid.top + v) + 0.5) * step;
            for (std::size_t u = 0; u < grid.columns; ++u) {
                const double px = (static_cast<double>(grid.left + u) + 0.5) * step;
                // q = c + S^-1 R(-a) (p - c - d)
                const double rx = px - pivot.x - transform.dx;
                const double ry = py - pivot.y - transform.dy;
                const double qx = pivot.x + (rx * cos + ry * sin) / transform.scale_x;
                const double qy = pivot.y + (-rx * sin + ry * cos) / transform.scale_y;
                // The coverage from the distance to the nearest edge, in blocks.
                const double cover_x =
                    std::clamp(0.5 + std::min(qx, width - qx) * reach_x, 0.0, 1.0);
                const double cover_y =
                    std::clamp(0.5 + std::min(qy, height - qy) * reach_y, 0.0, 1.0);
                const double cover = cover_x * cover_y;
                const std::size_t index = v * grid.columns + u;
                any_uncovered = any_uncovered || cover < 1.0;
                const double x = qx / source - 0.5;
                const double y = qy / source - 0.5;
                if (new_pixels) {
                    for (std::size_t channel = 0; channel < stack.channels; ++channel) {
                        float value = 0.0F;
                        if (cover > 0.0) {
                            value = sample_at(pixels->plane(channel).data(), pixels->width(),
                                              pixels->height(), x, y, nearest);
                            if (bottom_without_mask) {
                                value = static_cast<float>(static_cast<double>(value) * cover);
                            }
                        }
                        new_pixels->plane(channel)[index] = value;
                    }
                }
                if (new_mask) {
                    double weight = cover;
                    if (mask != nullptr && cover > 0.0) {
                        const double kept = std::clamp(
                            static_cast<double>(sample_at(mask->samples().data(), mask->width(),
                                                          mask->height(), x, y, nearest)),
                            0.0, 1.0);
                        weight = std::isnan(kept) ? 0.0 : kept * cover;
                    }
                    new_mask->samples()[index] = static_cast<float>(weight);
                }
            }
        }
        if (any_uncovered) {
            uncovered.store(true);
        }
    });

    Document document = *below.document;
    // Directly above the composite below if the layer is in no group (the composite is all that
    // lies below it then); otherwise at the top, then into its place in its group.
    const std::size_t position = below.group == LayerId{} ? below.index : document.layer_count();
    const LayerId id =
        pixel_layer ? document.add_pixel_layer(std::move(*new_pixels), preview_layer_name, position)
                    : document.add_adjustment_layer(*layer.process, *layer.parameters,
                                                    preview_layer_name, position);
    if (below.group != LayerId{}) {
        document.move_layer(id, below.group, below.index);
    }
    if (layer.opacity != 1.0) {
        document.set_layer_opacity(id, layer.opacity);
    }
    if (layer.blend_mode != BlendMode::normal) {
        document.set_layer_blend_mode(id, layer.blend_mode);
    }
    if (new_mask && (layer.mask != nullptr || uncovered.load())) {
        document.set_layer_mask(id, std::move(*new_mask));
        // As transform_layer leaves it: a mask the layer had keeps its switch, and the coverage
        // it gets is on.
        document.set_layer_mask_enabled(id, layer.mask == nullptr || layer.mask_enabled);
    }
    return {document.render(context), document.layer(id).mask()};
}

// --- TransformPreview ---------------------------------------------------------------------------

TransformPreview::TransformPreview(QObject* parent)
    : QObject(parent), storage_(preview_storage()), cache_(std::make_shared<PreviewCache>()) {
    // One computation at a time; it uses all cores itself.
    pool_.setMaxThreadCount(1);
}

TransformPreview::~TransformPreview() {
    if (view_ != nullptr) {
        view_->clear_stand_in();
    }
    pool_.waitForDone();
}

QString TransformPreview::marker_text(bool updating) {
    const QString text = tr("Preview of the transform: not applied");
    return updating ? tr("%1 (updating)").arg(text) : text;
}

void TransformPreview::show(ImageWindow& window, const LayerTransform& transform,
                            Interpolation interpolation) {
    if (window_ != &window) {
        clear();
        window_ = &window;
        view_ = &window.view();
        view_connection_ =
            connect(view_.data(), &ImageView::view_changed, this, &TransformPreview::view_changed);
    }
    const Document& document = window.session().document();
    Request request;
    request.transform = transform;
    // The preview reads bilinearly unless nearest neighbour is chosen.
    request.interpolation =
        interpolation == Interpolation::nearest ? Interpolation::nearest : Interpolation::bilinear;
    request.grid = preview_grid(*view_, document.width(), document.height());
    request.made = std::chrono::steady_clock::now();
    if (request.grid.empty()) {
        return;
    }
    if (last_ && last_->transform == request.transform &&
        last_->interpolation == request.interpolation && last_->grid == request.grid) {
        return;
    }
    last_ = request;
    if (running_) {
        waiting_ = request;
        if (view_ != nullptr) {
            view_->set_stand_in_marker(marker_text(true));
        }
        return;
    }
    start(request);
}

void TransformPreview::clear() {
    ++generation_;
    waiting_.reset();
    last_.reset();
    const bool had = shown_.has_value();
    shown_.reset();
    if (view_ != nullptr) {
        view_->clear_stand_in();
    }
    release_view();
    if (had) {
        emit updated();
    }
}

void TransformPreview::release_view() {
    disconnect(view_connection_);
    window_ = nullptr;
    view_ = nullptr;
    stack_.reset();
}

void TransformPreview::document_changed() {
    ++generation_;
    stack_.reset();
    last_.reset();
    waiting_.reset();
    if (shown_) {
        shown_.reset();
        if (view_ != nullptr) {
            view_->clear_stand_in();
        }
        emit updated();
    }
}

void TransformPreview::start(Request request) {
    if (window_ == nullptr) {
        return;
    }
    if (stack_ == nullptr) {
        const Document& document = window_->session().document();
        stack_ =
            std::make_shared<const PreviewStack>(preview_stack(document, document.active_layer()));
        ++stack_number_;
    }
    running_ = true;
    ++computations_;
    if (view_ != nullptr && shown_) {
        view_->set_stand_in_marker(marker_text(true));
    }
    const std::uint64_t generation = generation_;
    run_in_background<Result>(
        pool_, this,
        [stack = stack_, number = stack_number_, cache = cache_, below = below_, storage = storage_,
         request](const std::function<void(double)>& /*progress*/) mutable {
            const ExecutionContext context;
            TransformFrame frame =
                compute_transform_preview(*stack, number, request.transform, request.interpolation,
                                          request.grid, *cache, below, storage, context);
            return Result{std::move(frame), std::move(below)};
        },
        [this, generation, request](Outcome<Result> outcome) {
            running_ = false;
            auto* result = std::get_if<Result>(&outcome);
            if (result != nullptr && generation == generation_) {
                finished(request, std::move(*result));
            }
            if (waiting_) {
                const Request next = *waiting_;
                waiting_.reset();
                start(next);
            }
        });
}

void TransformPreview::finished(const Request& request, Result result) {
    if (view_ == nullptr || result.frame.image == nullptr) {
        return;
    }
    below_ = std::move(result.below);
    shown_ = request.transform;
    last_ms_ = milliseconds_since(request.made);
    const auto step = static_cast<double>(request.grid.step);
    view_->set_stand_in(ImageView::StandIn{
        .image = std::move(result.frame.image),
        .mask = std::move(result.frame.mask),
        .origin = QPointF(static_cast<double>(request.grid.left) * step,
                          static_cast<double>(request.grid.top) * step),
        .step = step,
        .marker = marker_text(waiting_.has_value()),
    });
    emit updated();
}

void TransformPreview::view_changed() {
    if (!last_ || window_ == nullptr || view_ == nullptr) {
        return;
    }
    const Document& document = window_->session().document();
    const PreviewGrid wanted = preview_grid(*view_, document.width(), document.height());
    if (wanted.empty()) {
        return;
    }
    const PreviewGrid seen = grid_of(*view_, document.width(), document.height(), 0.0, wanted.step);
    if (last_->grid.step == wanted.step && contains(last_->grid, seen)) {
        return;
    }
    Request request = *last_;
    request.grid = wanted;
    request.made = std::chrono::steady_clock::now();
    last_ = request;
    if (running_) {
        waiting_ = request;
        return;
    }
    start(request);
}

} // namespace starbench::app
