// SPDX-License-Identifier: GPL-3.0-or-later

// What the process of an adjustment layer receives in the render of its image
// (Document::adjustment_input), for a process window bound to the layer: the input histogram of
// the stretch editors, the "find from the sky" buttons and the row "Clipped to black" measure
// it, not the image the image window shows, which holds the layer's own effect and the layers
// above it.
//
// It follows the image: follow, called whenever the image may have changed (a step, undo or
// redo, another layer shown or hidden), compares what the input depends on
// (Document::adjustment_input_key, cheap, on the GUI thread) with the input it holds, and
// obtains the input again only where that differs: a change below the layer, a move of it,
// clipping or releasing it. A change of the layer's own parameters, visibility or opacity, or
// of a layer above it, leaves the input as it is, and nothing is obtained or measured again.
//
// Threads. The input is obtained on a thread of the global pool, from a copy of the session's
// document made on the GUI thread (copy_of_current_state, which shares every image and the
// render cache), as the session computes its previews: the session's document is never used
// off the GUI thread. Usually the render cache holds the input, and nothing is computed;
// otherwise it is computed as the session renders, on its render device. Where the device fails
// and the input is computed on the CPU with the reference instead (run_on_device), it is held
// with the key of the reference, so that the next follow where the session's render asks for the
// fast variants obtains it again. A newer state cancels the running work, whose result is not
// taken.

#pragma once

#include "background.h"

#include <starbench/image.h>
#include <starbench/layer.h>

#include <QObject>
#include <QString>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace starbench::app {

class GpuDevicePool;
class ImageSession;

class LayerInput : public QObject {
    Q_OBJECT

  public:
    /// devices opens the session's render device where the input must be computed; null for the
    /// CPU.
    explicit LayerInput(std::shared_ptr<GpuDevicePool> devices, QObject* parent = nullptr);
    ~LayerInput() override;

    LayerInput(const LayerInput&) = delete;
    LayerInput& operator=(const LayerInput&) = delete;
    LayerInput(LayerInput&&) = delete;
    LayerInput& operator=(LayerInput&&) = delete;

    /// Follows the input of the adjustment layer of the session's image; null for none.
    void follow(const ImageSession* session, LayerId layer);

    /// The input, as far as it is known; null while there is none (see missing) and before the
    /// first one is there. While a new one is obtained it is the one before.
    [[nodiscard]] const std::shared_ptr<const Image>& image() const noexcept { return image_; }
    /// Why there is no input, for a tooltip; empty where there is one or one is obtained.
    [[nodiscard]] const QString& missing() const noexcept { return missing_; }
    /// Whether an input is being obtained.
    [[nodiscard]] bool fetching() const noexcept { return fetching_; }

  signals:
    /// image, missing or fetching changed.
    void changed();

  private:
    /// What the work on the pool's thread obtained: the input, and the key of the execution that
    /// gave it (with the fast variants, or with the reference after the device failed).
    struct Fetched {
        bool reusable = true;
        std::shared_ptr<const Image> image;
        std::vector<std::uint64_t> key;
    };

    void finished(std::uint64_t generation, const Outcome<Fetched>& outcome);
    /// Stops the work that runs; its result is not taken.
    void cancel();

    std::shared_ptr<GpuDevicePool> devices_;
    /// What the input held or obtained depends on: the session, the layer and the key, which
    /// describes the execution that gave the input held once it is there.
    const ImageSession* session_ = nullptr;
    LayerId layer_{};
    std::vector<std::uint64_t> key_;
    bool followed_ = false;

    std::shared_ptr<const Image> image_;
    QString missing_;
    bool fetching_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    /// Counts the inputs asked for; a result of an older one is not taken.
    std::uint64_t generation_ = 0;
};

} // namespace starbench::app
