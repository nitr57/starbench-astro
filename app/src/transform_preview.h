// SPDX-License-Identifier: GPL-3.0-or-later

// The live preview of the Free Transform window (transform_window.h): the image as it would look
// after Apply, computed on a worker thread at the resolution the view shows and drawn by the view
// in place of the image (ImageView::set_stand_in). Previewing adds nothing to the history, and
// taking the preview away shows the image exactly as before.
//
// The grid. The preview is computed on a grid of blocks of k x k image pixels, aligned to the top
// left corner of the image: k is the number of whole image pixels per pixel of the screen (1 when
// zoomed in to 100 % or more), made larger if the blocks would be more than 2.5 times the pixels
// of the view. It covers the part of the image the view shows and a margin of a tenth of it on
// each side, so that a small scroll needs nothing new; a zoom to another k, or a scroll beyond
// the margin, computes the preview again.
//
// The computation. Each layer's pixels and mask are reduced to the grid by the mean of each
// block, leaving NaN out (reductions are kept while their image is the same, so a new request
// reduces nothing). The layers below the transformed one are composed once (Document::render on
// a small document of the reduced layers) for as long as they stay the same. With groups, the
// small documents have the same groups (visibility, opacity and mask reduced like a layer's), and
// what is composed once is what lies below the outermost group the transformed layer is in (below
// the layer itself if it is in none): a group mixes its layers' result with what lies below it,
// so the layers below the transformed one in its groups stay as layers, in their groups, and are
// rendered with it. Hidden layers and hidden groups are left out, except a hidden group the
// transformed layer is in, which stays hidden. For each request the
// transformed layer is sampled for every block: the point of the layer under the block's centre
// (the inverse of the transform, starbench/layer_transform.h) is read from the layer reduced by
// k, or by a multiple of k when the transform scales it down, bilinearly (nearest neighbour if
// that is the chosen interpolation); its coverage by the moved frame is estimated from the
// distance of that point to the layer's edges. The coverage then acts as the engine's rule says:
// a layer with a mask gets its transformed mask times the coverage, a pixel layer above the
// bottom one without a mask gets the coverage as its mask, the bottom pixel layer (position 0 of
// the stack, in a group or not) without a mask has its pixels multiplied by it, and uncovered
// pixels become 0. The transformed layer (with its opacity and blend mode) is put into its place
// in the small document, in its group, and the whole is rendered by the engine (adjustment
// layers and groups included); the view converts it with the display stretch of the image.
//
// Where it differs from the image after Apply:
// - interpolation: block means read bilinearly instead of the chosen interpolation at full
//   resolution, so stars look a little softer, Nearest neighbour smoother when zoomed out, and
//   Bicubic and Lanczos-3 a little less sharp than they will be; edges are estimated;
// - adjustment layers are computed on the grid and on the part of the image the preview covers:
//   a process that works over a radius in pixels, or that measures the image (an automatic
//   stretch), can look different after Apply (the window says so when the image has adjustment
//   layers above the transformed one);
// - the display stretch is that of the image before the transform; after Apply it is measured
//   again on the result (see display_stretch.h), which matters only where the transform changes
//   the statistics of the image much.
//
// Requests. One computation runs at a time. A request made while one runs waits, and a newer
// request replaces the one waiting, so that dragging never queues work: the result of the
// running computation is still shown when it arrives (it is close to what the pointer shows),
// then the newest request is computed. Until a result is there the view shows the image and the
// frame; while a newer one computes, the last result stays, marked as updating. A result is
// dropped if the document or the active layer changed, the preview was taken away, or the image
// was closed meanwhile; the computation owns what it reads through shared pointers, so closing the
// image while it runs is safe.

#pragma once

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app {

class ImageView;
class ImageWindow;

/// One layer of the stack (or group) as the preview needs it, taken on the GUI thread.
struct PreviewLayer {
    LayerId id{};
    /// The group the layer is in; LayerId{} at the top level.
    LayerId parent{};
    LayerKind kind = LayerKind::pixel;
    bool visible = true;
    double opacity = 1.0;
    BlendMode blend_mode = BlendMode::normal;
    std::shared_ptr<const Image> pixels;
    std::shared_ptr<const Image> mask;
    /// Whether the mask is switched on (Layer::mask_enabled); a mask that is off weighs nothing.
    bool mask_enabled = true;
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
};

/// The layers of a document, from the bottom, and the position of the transformed one.
struct PreviewStack {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    std::vector<PreviewLayer> layers;
    std::size_t active = 0;
};

/// The stack of the document with layer as the transformed one, which the document has.
[[nodiscard]] PreviewStack preview_stack(const Document& document, LayerId layer);

/// Whether an adjustment layer that shows (visible, in no hidden group) lies above the layer: the
/// preview computes it on the grid.
[[nodiscard]] bool adjustment_above(const PreviewStack& stack);

/// The blocks of step x step image pixels that a preview covers: columns x rows of them from the
/// block (left, top) on, counted in blocks from the top left corner of the image. The blocks at
/// the right and bottom edges may reach beyond the image.
struct PreviewGrid {
    std::size_t step = 1;
    std::size_t left = 0;
    std::size_t top = 0;
    std::size_t columns = 0;
    std::size_t rows = 0;

    [[nodiscard]] bool empty() const noexcept { return columns == 0 || rows == 0; }
    friend bool operator==(const PreviewGrid&, const PreviewGrid&) = default;
};

/// The grid for what the view shows now of an image of width x height pixels (see the top of this
/// file); empty if the view shows nothing of the image.
[[nodiscard]] PreviewGrid preview_grid(const ImageView& view, std::size_t width,
                                       std::size_t height);

/// The reductions of images to grids, shared by the computations of one preview and safe to use
/// from any thread. It keeps the images it reduced as long as it keeps their reductions, and at
/// most a few of them.
class PreviewCache {
  public:
    /// The image reduced by the mean of step x step blocks (the image itself for step 1).
    [[nodiscard]] std::shared_ptr<const Image> reduced(const std::shared_ptr<const Image>& image,
                                                       std::size_t step, unsigned threads);
    /// Forgets every reduction.
    void clear();

  private:
    struct Entry {
        std::shared_ptr<const Image> source;
        std::shared_ptr<const Image> reduced;
        std::uint64_t used = 0;
    };
    std::mutex mutex_;
    std::map<std::pair<const Image*, std::size_t>, Entry> entries_;
    std::uint64_t uses_ = 0;
};

/// The composite of the stack with its active layer transformed, on the grid (see the top of this
/// file): one pixel per block. The layers below the active one are composed once per stack and
/// grid and kept in below (computed if its key differs). Runs on the calling thread with the
/// threads of the context. Requires a transform without problem and a grid that is not empty.
struct PreviewBelow {
    std::uint64_t stack = 0;
    PreviewGrid grid;
    /// A document of the composite below as its bottom layer and the layers above the active one
    /// (with the groups around it and the layers below it in them, see the top of this file).
    std::shared_ptr<const Document> document;
    /// The place of the transformed layer in that document: its group (LayerId{} for the top
    /// level) and the index among the layers directly in it.
    LayerId group{};
    std::size_t index = 1;
};
/// Both the composite and the active layer's overlay use the transformed mask on the grid.
struct TransformFrame {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const Image> mask;
};
[[nodiscard]] TransformFrame
compute_transform_preview(const PreviewStack& stack, std::uint64_t stack_number,
                          const LayerTransform& transform, Interpolation interpolation,
                          const PreviewGrid& grid, PreviewCache& cache, PreviewBelow& below,
                          const HistoryStorage& storage, const ExecutionContext& context);

/// The preview of one Free Transform window: requests, the computation on a worker thread of its
/// own, and the stand-in on the view of the image.
class TransformPreview : public QObject {
    Q_OBJECT

  public:
    explicit TransformPreview(QObject* parent = nullptr);
    ~TransformPreview() override;

    TransformPreview(const TransformPreview&) = delete;
    TransformPreview& operator=(const TransformPreview&) = delete;
    TransformPreview(TransformPreview&&) = delete;
    TransformPreview& operator=(TransformPreview&&) = delete;

    /// Shows the active layer of window's image transformed on its view (see the top of this
    /// file). Requires a transform the window would apply: without problem, not the identity, on
    /// a layer that transform_problem accepts.
    void show(ImageWindow& window, const LayerTransform& transform, Interpolation interpolation);
    /// Takes the preview away from the view and drops the computations: the view shows the image
    /// exactly as before.
    void clear();
    /// The document of the image changed (a step, undo, another active layer): results of the
    /// state before are dropped, and the next request reads the layers again.
    void document_changed();

    /// Whether a computation runs.
    [[nodiscard]] bool busy() const noexcept { return running_; }
    /// The transform of the result shown on the view, if one is.
    [[nodiscard]] const std::optional<LayerTransform>& shown_transform() const noexcept {
        return shown_;
    }
    /// The number of computations started, and the time from the request to the shown result of
    /// the last one, in milliseconds. For tests and measurements.
    [[nodiscard]] int computations() const noexcept { return computations_; }
    [[nodiscard]] double last_milliseconds() const noexcept { return last_ms_; }
    /// The words of the preview marker on the view.
    [[nodiscard]] static QString marker_text(bool updating);

  signals:
    /// A result was shown on the view, or the preview was taken away.
    void updated();

  private:
    struct Request {
        LayerTransform transform;
        Interpolation interpolation = Interpolation::bilinear;
        PreviewGrid grid;
        std::chrono::steady_clock::time_point made;
    };
    struct Result {
        TransformFrame frame;
        PreviewBelow below;
    };

    void start(Request request);
    /// Shows the result of the request, which belongs to the current generation.
    void finished(const Request& request, Result result);
    /// The view moved or zoomed: computes again if the result no longer covers it.
    void view_changed();
    void release_view();

    QThreadPool pool_;
    HistoryStorage storage_;
    std::shared_ptr<PreviewCache> cache_;
    PreviewBelow below_;
    QPointer<ImageWindow> window_;
    QPointer<ImageView> view_;
    QMetaObject::Connection view_connection_;
    /// The layers of the document, read at the first request after a change; its number counts
    /// the changes, so that the layers below are composed again.
    std::shared_ptr<const PreviewStack> stack_;
    std::uint64_t stack_number_ = 0;
    /// Counts requests that make earlier results useless: a change of the document, clear.
    std::uint64_t generation_ = 0;
    bool running_ = false;
    std::optional<Request> waiting_;
    std::optional<Request> last_;
    std::optional<LayerTransform> shown_;
    int computations_ = 0;
    double last_ms_ = 0.0;
};

} // namespace starbench::app
