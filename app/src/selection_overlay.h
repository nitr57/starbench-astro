// SPDX-License-Identifier: GPL-3.0-or-later

// The selection overlay: how an image window shows the selection over the image.
//
// The selection's samples are converted for the screen like the image, by the engine
// (starbench/display.h) at the same zoom and position and without a transfer, so each pixel of
// the frame gets the grey of the sample under it; the overlay is composed from the two frames.
// Its cost depends only on the size of the view, not on the size of the image.
//
// - Tint: the protected parts (weight 0) are covered with the tint colour at the tint's opacity
//   (25 % by default), parts between in proportion to how much they are protected (1 - weight).
//   The selected parts (weight 1) are shown unchanged.
// - Selection only: the weights as grey, white where the selection acts fully and black where it
//   protects.

#pragma once

#include <QColor>
#include <QImage>
#include <QtGlobal>

#include <cstdint>

namespace starbench::app {

enum class SelectionOverlay { hidden, tint, selection_only };

/// The opacities of the tint over fully protected pixels that the Selection menu offers, in
/// per cent, and the one in use until another is chosen.
inline constexpr int selection_tint_opacity_choices[] = {25, 50, 75, 100};
inline constexpr int selection_tint_opacity_default = 25;

/// The colour the selection's frame has outside the image: it is not a grey, so it never stands
/// for a weight, and the frame is left unchanged there.
inline constexpr std::uint32_t selection_outside_marker = 0xFF00FF00U;

/// Composes the overlay into frame (Format_RGB32). samples is the selection's samples converted
/// for the screen at the same view (Format_RGB32, the same size): grey, or
/// selection_outside_marker outside the image. inverted says whether the weights are 1 minus the
/// samples. opacity is the tint's opacity in per cent, limited to 0..100. A hidden overlay
/// leaves the frame unchanged.
void compose_selection_overlay(QImage& frame, const QImage& samples, bool inverted,
                               SelectionOverlay overlay, QColor tint,
                               int opacity = selection_tint_opacity_default);

/// The tint colours offered in the Selection menu, the first the default; the names are
/// translated in the context "SelectionOverlay".
struct TintChoice {
    const char* name;
    QRgb colour;
};
inline constexpr TintChoice selection_tint_choices[] = {
    {QT_TRANSLATE_NOOP("SelectionOverlay", "Red"), 0xFFE03030U},
    {QT_TRANSLATE_NOOP("SelectionOverlay", "Blue"), 0xFF3070F0U},
    {QT_TRANSLATE_NOOP("SelectionOverlay", "Green"), 0xFF30C050U},
    {QT_TRANSLATE_NOOP("SelectionOverlay", "Grey"), 0xFF808080U},
};

} // namespace starbench::app
