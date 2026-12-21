// SPDX-License-Identifier: GPL-3.0-or-later

// The quick pass of the preview of a pointwise process (ProcessDeclaration::pointwise): the
// result for only the pixels the view shows, at its zoom, computed in milliseconds whatever the
// size of the image, and drawn by the view until the exact preview of the whole image replaces
// it (see ImageSession::show_preview).
//
// The route from samples to the screen. The view converts an image with render_display
// (starbench/display.h): output pixel i covers the image columns of its span,
// [floor(left + i / scale), floor(left + (i + 1) / scale)) below 1:1 and the one column
// floor(left + (i + 0.5) / scale) at and above 1:1, and likewise for rows; below 1:1 it shows the
// mean of the transferred samples of the span, at and above 1:1 the one sample. The quick pass
// works on the blocks of k by k pixels of the image, k the stride floor(1 / scale) (1 at 50 % and
// above): the blocks that start at the columns and rows that are multiples of k and hold a pixel
// of the part of the image the view shows or of a margin of an eighth of it on each side, cut at
// the image's edges (the grid). The document is reduced to the means of its blocks (block_means,
// of the document's own linear samples, before the process and the display transfer; at k = 1 a
// block is its pixel), the process is applied to that reduced copy and the copy is rendered. Each
// output pixel is the mean of the blocks that start in its span, summed in the order
// render_display sums, or, where none starts in it (a span cut by the image's edge, or a grid
// sparser than the spans), the block that holds the span.
//
// The bound. At and above 1:1, and below it down to 50 % (stride 1), every block is one pixel and
// every sample of each span is on the grid: the quick picture is the exact one, bit for bit. Below
// 50 % applying the process to a block mean can differ from averaging its results. A single
// peak on dark sky can turn a whole block nearly white under a strong stretch. When editing a
// pointwise adjustment in a pointwise stack, split_adjustment_blocks keeps separate means for
// brighter and darker pixels in each block. The reduced document stores these side by side.
// Only after rendering does combine_adjustment_blocks average the two results by pixel count.
// The view still receives one sample per block and marks the result as reduced.
//
// Reduced previews. The quick pass is the reduced preview of the program's preview resolution
// (PreviewResolution): Automatic computes the view's blocks as above; 1/2, 1/4 and 1/8 blocks of
// at least 2, 4 or 8 pixels a side, and larger where the view's stride is larger, so that a
// reduced preview never has more pixels than the view shows. A span that then holds no block's
// start shows the block that holds it, as an enlarged reduced image would. The whole document is
// reduced, its layers, masks and selection alike (Document::reduced_copy), so that the render of
// the copy is that of the document at the grid's pixels (stride 1), or of its blocks' means, while
// every adjustment layer and the process are pointwise (ReducedPreview::exact). A process that
// scales (ReducedPreview::scaled) acts on the means of the blocks of the whole image instead, with
// its lengths scaled (reduced_parameters): about what the full result looks like at that size, no
// bound holds, and the preview says so. Its blocks are no larger than its lengths allow
// (ParameterDeclaration::shortest_reduced, largest_reduction, limited_stride): a blur that would
// hardly reach the neighbouring block shows almost nothing of what it does, so the copy is then
// finer than the view, with more pixels than it shows, and where even blocks of 2 would be too
// coarse there is no quick pass at all.
//
// The cost. Reducing reads every pixel of the grid's blocks of each layer, mask and selection
// once: the part shown and its margin, at full resolution. It is done once for a grid and a state
// of the document. Each request after it processes one or two samples per block. A pan
// within the margin needs nothing new. One beyond it, or a zoom to
// another stride, reduces again.
//
// The display transfer. A preview is shown with the display stretch of the document's state
// (display_stretch.h), which is known before the result is: the quick pass applies those
// transfers to each sample of the reduced copy exactly as render_display does (display_values)
// before the samples are averaged, so that at stride 1 the quick picture is the exact one with the
// display stretch on as well.

#pragma once

#include "preview_resolution.h"

#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace starbench::app {

/// The stride of a reduced preview at the resolution for a view at scale: the larger of the
/// resolution's stride (resolution_stride) and quick_stride(scale).
[[nodiscard]] std::size_t reduced_stride(PreviewResolution resolution, double scale);

/// The stride of a reduced preview that scales (ReducedPreview::scaled) for a view whose own
/// stride is stride (reduced_stride), where the parameters of what scales allow a reduction by
/// at most largest (largest_reduction in starbench/process.h): stride itself where largest allows
/// it, else the largest divisor of stride from 2 on that largest allows, else the largest stride
/// largest allows that is at most a fifth of stride. Below 2 no reduced copy shows the process
/// truly: its preview is the full one.
[[nodiscard]] std::size_t limited_stride(std::size_t stride, double largest);

/// What a view shows: the image point at the top left corner of its output pixel (0, 0), its
/// output pixels per image pixel (DisplayView) and its size in output (device) pixels.
struct ViewArea {
    double left = 0.0;
    double top = 0.0;
    double scale = 1.0;
    std::size_t width = 0;
    std::size_t height = 0;

    friend bool operator==(const ViewArea&, const ViewArea&) = default;
};

/// The image pixels [begin, end) along one axis that an output pixel shows, clipped to the
/// image; empty if it lies outside.
struct PixelSpan {
    std::size_t begin = 0;
    std::size_t end = 0;

    [[nodiscard]] bool empty() const noexcept { return begin >= end; }
};

/// Spans in the quick result, with the same coverage and enlargement rules as convert_quick.
[[nodiscard]] std::vector<PixelSpan> quick_spans(const std::vector<PixelSpan>& spans,
                                                 const std::vector<std::size_t>& values,
                                                 std::size_t low, std::size_t high);

/// The spans of count output pixels along one axis of an image limit pixels long, for a view
/// whose output pixel 0 starts at origin, at scale: exactly those of render_display.
[[nodiscard]] std::vector<PixelSpan> view_spans(std::size_t count, double origin, double scale,
                                                std::size_t limit);

/// The stride of the grid for a view at scale: the whole number of image pixels of a span,
/// floor(1 / scale) with a rounding margin, so that it is k at the view's whole ratio 1:k (a span
/// of the view is then one block), and 1 from 50 % on.
[[nodiscard]] std::size_t quick_stride(double scale);

/// The blocks of stride by stride pixels of the image that the quick pass computes: they start at
/// the columns and rows given, multiples of stride, and cover the rectangle
/// [left, right) x [top, bottom) of the image, cut at its edges. At stride 1 each block is a pixel.
struct QuickGrid {
    std::size_t stride = 1;
    std::size_t left = 0;
    std::size_t right = 0;
    std::size_t top = 0;
    std::size_t bottom = 0;
    std::vector<std::size_t> columns;
    std::vector<std::size_t> rows;

    [[nodiscard]] bool empty() const noexcept { return columns.empty() || rows.empty(); }
    friend bool operator==(const QuickGrid&, const QuickGrid&) = default;
};

/// The grid for what a view shows of an image of width x height pixels: the stride of its scale,
/// the blocks that hold a pixel of the part of the image it shows or of a margin of an eighth of
/// that part on each side (see the top of this file). Empty if the view shows nothing of the
/// image.
/// With a stride given (not 0), the grid has that stride instead.
[[nodiscard]] QuickGrid quick_grid(const ViewArea& area, std::size_t width, std::size_t height,
                                   std::size_t stride = 0);

/// The grid of the blocks of stride by stride pixels of the whole image: the columns and rows
/// that are multiples of stride, the first of each block.
[[nodiscard]] QuickGrid block_grid(std::size_t width, std::size_t height, std::size_t stride);

/// Whether the grid serves the view: it has the view's stride (or the stride given, if not 0)
/// and every span of the view that shows the image lies within the grid's rectangle.
[[nodiscard]] bool grid_serves(const QuickGrid& grid, const ViewArea& area, std::size_t width,
                               std::size_t height, std::size_t stride = 0);

/// The pixels of image at the columns and rows, as an image of their own with image's metadata;
/// on several threads.
[[nodiscard]] Image pick_pixels(const Image& image, std::span<const std::size_t> columns,
                                std::span<const std::size_t> rows,
                                const ExecutionContext& context = {});

/// The means of the blocks of stride by stride pixels that start at the columns and rows, cut at
/// the image's edges, as an image of their own with image's metadata; a pixel without a value
/// (NaN) takes no part, and a block without any has none. On several threads.
[[nodiscard]] Image block_means(const Image& image, std::span<const std::size_t> columns,
                                std::span<const std::size_t> rows, std::size_t stride,
                                const ExecutionContext& context = {});

/// For a pointwise adjustment at stride > 1, two adjacent pixels per block. The first is
/// the mean of pixels at or below the block's mean brightness in guide, the second the mean
/// of the rest. Fractions gives the share of the latter in each block, by channel then row.
[[nodiscard]] Document split_adjustment_blocks(const Document& document, const QuickGrid& grid,
                                               const HistoryStorage& storage, const Image& guide,
                                               std::vector<float>& fractions,
                                               const ExecutionContext& context = {});

/// Recombine each pair after rendering, so a bright peak contributes only its share.
[[nodiscard]] Image combine_adjustment_blocks(const Image& rendered,
                                              std::span<const float> fractions,
                                              const ExecutionContext& context = {});

/// What a preview acts on, taken from the document on the GUI thread: a copy of its current
/// state (Document::copy_of_current_state), which shares its images.
struct QuickSource {
    std::shared_ptr<const Document> document;

    /// Whether the copy shows the same state as other: the same layers, selection, metadata and
    /// target.
    [[nodiscard]] bool same(const Document& other) const;
};

/// The unedited render of one reduction. Its identity includes the grid, the measurements
/// and whether the reduction split bright and dark pixels within each block.
struct ComparisonGrid {
    std::weak_ptr<const Document> reduction;
    std::shared_ptr<const Image> blocks;
};

/// The source reduced to the grid (Document::reduced_copy) on storage: the means of its blocks
/// (block_means), with the lengths of every adjustment layer that scales
/// (ReducedPreview::scaled) scaled by the grid's stride (reduced_parameters); at stride 1 its
/// pixels at the grid's columns and rows (pick_pixels), which are the same. Applying a pointwise
/// process to the copy at stride 1 with Document::apply, or setting the parameters of an
/// adjustment layer, and rendering it gives exactly what the document gives at those pixels
/// while every adjustment layer is pointwise, the mixing with the selection, masks and layers
/// included; at a larger stride it gives what the document of the blocks' means gives.
[[nodiscard]] std::shared_ptr<const Document> quick_document(const QuickSource& source,
                                                             const QuickGrid& grid,
                                                             const HistoryStorage& storage,
                                                             const ExecutionContext& context = {});
/// The picked copy of the source at the columns and rows.
[[nodiscard]] std::shared_ptr<const Document> quick_document(const QuickSource& source,
                                                             std::span<const std::size_t> columns,
                                                             std::span<const std::size_t> rows,
                                                             const HistoryStorage& storage);

/// What a quick result is of, besides the process and its parameters.
struct QuickRequest {
    /// The adjustment layer that gets the parameters; nothing for the process applied.
    std::optional<LayerId> adjustment;
    /// Whether the process acts on all pixel layers (Document::apply_to_all_layers) rather than
    /// on the target.
    bool all_layers = false;
    /// The measurements the adjustment layers that measure run with in the render
    /// (ExecutionContext::measured); null for none.
    const LayerMeasurements* measured = nullptr;
};

/// The render of document (a copy of a quick_document) with the process applied to its target
/// or to all its pixel layers, or with the parameters given to the adjustment layer, and with
/// the adjustment layers that measure run with the measurements of the request: the result at
/// the document's pixels. Throws what Document::apply, Document::apply_to_all_layers and
/// Document::set_adjustment_parameters throw.
[[nodiscard]] std::shared_ptr<const Image> quick_result(Document& document, const Process& process,
                                                        const ParameterSet& parameters,
                                                        const QuickRequest& request,
                                                        const ExecutionContext& context);

/// The bytes of the images of a document made by quick_document, counted once each.
[[nodiscard]] std::size_t quick_document_memory(const Document& document);

/// Whether the exact pass of a preview waits to be asked for, given the seconds the last exact
/// pass of the process took on the image and the budget an exact pass may take to start on its
/// own. Where the user had to ask for that pass (asked), asking was a single request and not a
/// change of the rule: the pass follows on its own from then on only if it proved to take no
/// more than a quarter of the budget, so that an estimate far too high is corrected and a pass
/// just under the budget does not run after every change from then on.
[[nodiscard]] bool full_preview_waits(double seconds, double budget, bool asked) noexcept;

/// A result of the quick pass: the process's result on the grid of an image of width x height
/// pixels, for the preview request number generation of its session.
struct QuickPreview {
    QuickGrid grid;
    std::size_t width = 0;
    std::size_t height = 0;
    std::shared_ptr<const Image> result;
    std::uint64_t generation = 0;
    /// exact: the process and the adjustment layers are pointwise on the reduced copy: at stride
    /// 1 the result's samples are those of the exact result at the grid's pixels, at a larger
    /// stride the result of one or two means per block. A scaled preview uses the means of
    /// the grid's blocks with the lengths scaled.
    ReducedPreview kind = ReducedPreview::exact;
    /// Whether an adjustment layer that measures the image ran with what it measured in the
    /// last render of the document while the request can change what it measures (it lies
    /// above what the request changes): the result is then an approximation, also where kind is
    /// exact, and is marked as one that scales is.
    bool approximate = false;

    /// Whether the quick picture of a view at this grid is the exact one (stride 1). Only then
    /// is the result exact at its pixels: at a larger stride it is of the blocks' means, exact
    /// nowhere, and the marks say "reduced".
    [[nodiscard]] bool exact_on_screen() const noexcept {
        return grid.stride == 1 && kind == ReducedPreview::exact && !approximate;
    }
    /// Whether the samples the readers take while it is shown (ImageSession::shown_samples) are
    /// not the step's: it scales (they are the blocks' samples) or is approximate (layers ran
    /// with what they measured before the change). The readout says "reduced preview" then. A
    /// pointwise result of blocks' means is not: the readers compute the step's samples at the
    /// pixels they ask for.
    [[nodiscard]] bool reduced() const noexcept {
        return kind == ReducedPreview::scaled || approximate;
    }
};

/// Converts the quick result for the view into pixels (0xffRRGGBB, rows stride pixels apart, as
/// render_display writes them with transfers: none, which clips the samples to 0..1, or one per
/// shown channel), by the route of the top of this file. Only the output pixels whose spans lie
/// within the grid's rectangle are written, a span in which no block starts with the block that
/// holds it; the others (outside the image, or beyond the grid's rectangle) stay as they are.
/// Returns the number of output pixels on the image that were not written; all of them when the
/// transfers do not fit the result.
std::size_t convert_quick(const QuickPreview& quick, const ViewArea& area,
                          std::span<std::uint32_t> pixels, std::size_t stride,
                          std::span<const DisplayTransfer> transfers = {});

} // namespace starbench::app
