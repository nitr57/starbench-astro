// SPDX-License-Identifier: GPL-3.0-or-later

#include "layer_input.h"

#include "compute_devices.h"
#include "image_session.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <QThreadPool>

#include <functional>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

QString no_input_text() {
    return LayerInput::tr("No layer below the adjustment layer is shown, so its process receives "
                          "only black.");
}

/// Whether the input is computed with the fast variants where a process allows them: on a
/// device with GpuAccuracy::fast, as the session renders.
bool asks_fast(const ComputeChoice& device) {
    return device.gpu_index.has_value() && device.accuracy == GpuAccuracy::fast;
}

} // namespace

LayerInput::LayerInput(std::shared_ptr<GpuDevicePool> devices, QObject* parent)
    : QObject(parent), devices_(std::move(devices)) {}

LayerInput::~LayerInput() { cancel(); }

void LayerInput::cancel() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
    fetching_ = false;
}

void LayerInput::follow(const ImageSession* session, LayerId layer) {
    std::vector<std::uint64_t> key;
    QString missing;
    ComputeChoice device = ComputeDevices::cpu();
    if (session == nullptr) {
        missing = tr("No image.");
    } else {
        const Document& document = session->document();
        if (!document.contains(layer) || document.layer(layer).kind() != LayerKind::adjustment) {
            missing = tr("The adjustment layer is not part of the image now.");
        } else {
            // The render cache holds the composites as the session renders them: with the fast
            // variants where its device asks for them.
            device = session->render_device();
            key = document.adjustment_input_key(layer, asks_fast(device));
            if (key.empty()) {
                missing = no_input_text();
            }
        }
    }
    if (followed_ && session == session_ && layer == layer_ && key == key_ && missing == missing_) {
        return;
    }
    followed_ = true;
    session_ = session;
    layer_ = layer;
    key_ = key;
    cancel();
    ++generation_;
    if (!missing.isEmpty()) {
        image_ = nullptr;
        missing_ = missing;
        emit changed();
        return;
    }
    missing_.clear();
    fetching_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    // A copy of the session's document for the pool's thread: it shares every image and the
    // render cache, and the session's document stays on this thread.
    auto copy = std::make_shared<Document>(session->document().copy_of_current_state());
    const std::uint64_t generation = generation_;
    run_in_background<Fetched>(
        *QThreadPool::globalInstance(), this,
        [copy = std::move(copy), layer, device, devices = devices_,
         cancel = cancel_](const std::function<void(double)>& /*progress*/) {
            ExecutionContext base;
            base.cancel = cancel.get();
            Fetched fetched;
            const auto work = [&](const ExecutionContext& context) {
                GpuUse use;
                ExecutionContext watched = context;
                watched.gpu.use = &use;
                fetched.image = copy->adjustment_input(layer, watched);
                fetched.reusable = !use.fast_fallback.load();
            };
            // Without a device pool the input is computed on the CPU, with the reference.
            bool fast = devices != nullptr && asks_fast(device);
            if (devices) {
                // As the session renders: on its device, or on the CPU where the device fails,
                // with the reference then.
                if (run_on_device(device.gpu_index, device.accuracy, *devices, base, work)) {
                    fast = false;
                }
            } else {
                work(base);
            }
            // The key of what was computed: after a fall back to the reference, that of the
            // reference, so that the next follow obtains the input again where the session's
            // render asks for the fast variants.
            if (fetched.reusable) {
                fetched.key = copy->adjustment_input_key(layer, fast);
            }
            return fetched;
        },
        [this, generation](Outcome<Fetched> outcome) { finished(generation, outcome); });
    emit changed();
}

void LayerInput::finished(std::uint64_t generation, const Outcome<Fetched>& outcome) {
    if (generation != generation_) {
        // Superseded: a newer input is obtained, or none is needed.
        return;
    }
    fetching_ = false;
    cancel_.reset();
    if (const auto* fetched = std::get_if<Fetched>(&outcome)) {
        image_ = fetched->image;
        // What the image holds: the reference where the device failed.
        followed_ = fetched->reusable;
        key_ = fetched->key;
        missing_ = image_ ? QString() : no_input_text();
    } else {
        image_ = nullptr;
        missing_ = failure_message(std::get<Failure>(outcome));
        // The key is not what the image holds: the next follow tries again.
        followed_ = false;
    }
    emit changed();
}

} // namespace starbench::app
