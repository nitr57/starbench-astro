// SPDX-License-Identifier: GPL-3.0-or-later

#include "selection_overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace starbench::app {

void compose_selection_overlay(QImage& frame, const QImage& samples, bool inverted,
                               SelectionOverlay overlay, QColor tint, int opacity) {
    if (overlay == SelectionOverlay::hidden || frame.size() != samples.size() ||
        frame.format() != QImage::Format_RGB32 || samples.format() != QImage::Format_RGB32) {
        return;
    }
    // The share of the tint, in 1/256, for each weight in 1/255: fixed point keeps the loop fast.
    std::array<std::uint32_t, 256> share{};
    const double strength = static_cast<double>(std::clamp(opacity, 0, 100)) / 100.0;
    for (std::size_t weight = 0; weight < share.size(); ++weight) {
        const double protection = 1.0 - static_cast<double>(weight) / 255.0;
        share[weight] = static_cast<std::uint32_t>(std::lround(strength * protection * 256.0));
    }
    const QRgb tint_rgb = tint.rgb();
    const std::uint32_t tint_channels[3] = {(tint_rgb >> 16) & 0xFFU, (tint_rgb >> 8) & 0xFFU,
                                            tint_rgb & 0xFFU};
    for (int y = 0; y < frame.height(); ++y) {
        auto* out = reinterpret_cast<std::uint32_t*>(frame.scanLine(y));
        const auto* in = reinterpret_cast<const std::uint32_t*>(samples.constScanLine(y));
        for (int x = 0; x < frame.width(); ++x) {
            const std::uint32_t sample = in[x];
            if (sample == selection_outside_marker) {
                continue;
            }
            // A grey pixel: the three channels are equal.
            std::uint32_t weight = sample & 0xFFU;
            if (inverted) {
                weight = 255U - weight;
            }
            if (overlay == SelectionOverlay::selection_only) {
                out[x] = 0xFF000000U | (weight << 16) | (weight << 8) | weight;
                continue;
            }
            const std::uint32_t a = share[weight];
            if (a == 0) {
                continue;
            }
            const std::uint32_t pixel = out[x];
            std::uint32_t result = 0xFF000000U;
            for (int c = 0; c < 3; ++c) {
                const int shift = 16 - 8 * c;
                const std::uint32_t value = (pixel >> shift) & 0xFFU;
                const std::uint32_t mixed = (value * (256U - a) + tint_channels[c] * a + 128U) >> 8;
                result |= mixed << shift;
            }
            out[x] = result;
        }
    }
}

} // namespace starbench::app
