// SPDX-License-Identifier: GPL-3.0-or-later

// Layers of a document, the target of a process within a document, and the selection. The
// document itself, and the rules that hold for all of them, are in document.h.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

namespace detail {
struct DocumentAccess;
} // namespace detail

/// Identifier of a layer within its document.
///
/// A layer keeps its identifier when it is moved, renamed or changed in any other way, and undo
/// and redo give it back the identifier it had. A document never gives the same identifier to two
/// layers, not even after a layer was removed, so an identifier that a user interface holds can
/// never come to mean another layer. Identifiers are not 0. Copies of a document (and documents
/// made from the same image) number their layers independently.
enum class LayerId : std::uint64_t {};

/// The largest identifier a document takes from outside (Document::assemble): 2^63 - 1, so that
/// the identifiers it gives new layers above it never run out and never come round to 0.
inline constexpr std::uint64_t largest_layer_id = (std::uint64_t{1} << 63U) - 1U;

/// What a layer holds.
enum class LayerKind {
    /// Samples of its own, with the document's size and number of channels.
    pixel,
    /// A process that is computed live on the composite of the layers below it. It has no
    /// samples of its own.
    adjustment,
    /// A group of layers (and of other groups): the layers inside it act on what lies below the
    /// group as if they were not grouped, and the group then mixes their result with what lay
    /// below it by its opacity and mask (see "Groups" at the top of document.h). It has no
    /// samples of its own and no blend mode of its own.
    group,
};

/// How a layer is combined with the composite below it. With b the sample below and s the
/// layer's sample (for an adjustment layer, the process's result on the composite below), the
/// mode gives the blended sample B(b, s), which opacity and mask then weigh: out = b + (B - b) a
/// (see the top of document.h, which also says how samples outside 0 to 1, infinities and NaN
/// are treated). The separable modes act on each channel alone:
/// - normal: s;
/// - multiply: b s (darkens samples from 0 to 1);
/// - screen: b + s - b s (lightens them);
/// - overlay: hard light with the two samples swapped, so b decides between multiply and screen;
/// - soft_light: for s <= 1/2, b - (1 - 2 s) b (1 - b), otherwise b + (2 s - 1) (D(b) - b) with
///   D(b) = ((16 b - 12) b + 4) b for b <= 1/4 and the square root of b above;
/// - hard_light: for s <= 1/2, multiply with 2 s, otherwise screen with 2 s - 1;
/// - darken: the smaller of b and s (b if they are equal); lighten: the larger (b if equal);
/// - add: b + s; subtract: b - s; difference: |b - s|;
/// - divide: b / s, the inverse of multiply: a layer that holds a model of what dims the image
///   (such as vignetting) divides it out. A divisor of 0 gives an infinity of the sign of b
///   (with the sign of the zero), 0 / 0 gives NaN, and a negative divisor the plain quotient
///   (see document.h);
/// - exclusion: b + s - 2 b s, a softer difference (black leaves b, white gives 1 - b);
/// - linear_burn: b + (s - 1), which darkens as add brightens (white leaves b);
/// - linear_light: b + (2 s - 1): linear burn with 2 s for s <= 1/2, add with 2 s - 1 above;
/// - colour_dodge and colour_burn, with lo = min(0, b) and hi = max(1, b), the black and the
///   white of the sample below (0 and 1 for samples from 0 to 1, the sample itself beyond them):
///   colour_dodge is b / (1 - s) kept between lo and hi; for s >= 1 it is hi where b > 0 and b
///   otherwise (so b = 0 stays 0). colour_burn is (b - (1 - s)) / s, the same as
///   1 - (1 - b) / s, kept between lo and hi; for s <= 0 it is lo where b < 1 and b otherwise
///   (so b = 1 stays 1). Black leaves b unchanged in colour_dodge, white in colour_burn;
/// - vivid_light: colour_burn with 2 s for s <= 1/2, colour_dodge with 2 s - 1 above;
/// - pin_light: b kept between lo + d and hi + d, with lo and hi as for the dodge and
///   d = (2 s - 1) (hi - lo): for samples below from 0 to 1 this is darken with 2 s for
///   s <= 1/2 and lighten with 2 s - 1 above. The contrast modes vivid_light, linear_light and
///   pin_light leave b unchanged for s = 1/2 whatever b is.
/// The other four act on whole pixels of a document with exactly three channels (red, green,
/// blue), through the luminance Y = 0.2126 R + 0.7152 G + 0.0722 B of Recommendation ITU-R
/// BT.709-6, item 3.2, as elsewhere in the engine, and the saturation max - min of a pixel:
/// - hue: the hue of the layer with the saturation and luminance of the composite below;
/// - saturation: the saturation of the layer with the hue and luminance of the composite below;
/// - colour: the hue and saturation of the layer with the luminance of the composite below;
/// - luminosity: the hue and saturation of the composite below with the luminance of the layer.
/// A hue layer and a saturation layer above it, both holding the same pixels, give what one
/// colour layer gives wherever the pixel below is not grey and nothing has to be kept in gamut.
/// In documents with one, two or more than three channels each channel is treated as a grey
/// image, whose luminance is the sample itself and whose saturation is 0: hue, saturation and
/// colour give b, luminosity gives s.
///
/// Provenance: the formulas are those of the section "Blending" of the W3C specification
/// "Compositing and Blending Level 1" (Candidate Recommendation Draft of 21 March 2024, whose
/// formulas are those of the Candidate Recommendation of 13 January 2015), written here in our
/// own words: its separable modes as they are (colour dodge and colour burn with the cases it
/// gives for b = 0 and b = 1, which the Adobe Supplement to ISO 32000 of June 2009 also gives),
/// and its non-separable hue, saturation, colour and luminosity with the luminance weights of
/// BT.709 instead of the specification's and with a range for keeping the result in gamut that
/// is widened for samples outside 0 to 1 (see document.h). Add, subtract and divide are the
/// plain sum, difference and quotient of the two samples, which the specification does not
/// list. Linear burn, linear light, vivid light and pin light, which it does not define either,
/// are the compositions of its modes and of add that GIMP (GPL-3.0-or-later,
/// app/operations/layer-modes/gimpoperationlayermode-blend.c) and Krita (LGPL-2.1-or-later,
/// libs/pigment/compositeops/KoCompositeOpFunctions.h) compute; no code was taken from them.
/// The rules beyond 0 to 1 (lo, hi and the poles of the dodge and burn) are Starbench's: they
/// keep the result finite and continuous wherever the mode is, and never clip linear data that
/// a neutral layer lies over. The identifiers (not the numbers of the values) are stable and may
/// be stored.
enum class BlendMode {
    normal,
    multiply,
    screen,
    overlay,
    soft_light,
    hard_light,
    darken,
    lighten,
    add,
    subtract,
    divide,
    difference,
    colour,
    luminosity,
    colour_dodge,
    colour_burn,
    linear_burn,
    linear_light,
    vivid_light,
    pin_light,
    exclusion,
    hue,
    saturation,
};

/// The groups a list for the user shows the blend modes in, by what they do to the picture below.
enum class BlendModeGroup {
    /// Normal alone.
    normal,
    /// Darken, multiply, colour burn, linear burn: never brighter than below where the samples of
    /// the layer and below are from 0 to 1.
    darkening,
    /// Lighten, screen, colour dodge, add: never darker than below where the samples of the layer
    /// and below are from 0 to 1.
    lightening,
    /// Overlay, soft light, hard light, vivid light, linear light, pin light: darken where one
    /// sample is below 1/2, lighten where it is above.
    contrast,
    /// Difference, exclusion, subtract, divide.
    difference,
    /// Hue, saturation, colour, luminosity: whole pixels, by hue, saturation and luminance.
    colour,
};

/// Every blend mode, in the order a list for the user shows them: normal first, then the
/// groups of BlendModeGroup in their order, each in the order its comment names them.
[[nodiscard]] std::span<const BlendMode> all_blend_modes() noexcept;

/// The group a mode is listed in; BlendModeGroup::normal for a value that is none of the modes.
[[nodiscard]] BlendModeGroup blend_mode_group(BlendMode mode) noexcept;

/// The stable identifier of a mode, in snake case, such as "soft_light"; empty for a value that
/// is none of the modes.
[[nodiscard]] std::string_view blend_mode_identifier(BlendMode mode) noexcept;

/// The name of a mode for the user, in sentence case, such as "Soft light"; empty for a value
/// that is none of the modes.
[[nodiscard]] std::string_view blend_mode_name(BlendMode mode) noexcept;

/// The mode with an identifier, or nothing if no mode has it.
[[nodiscard]] std::optional<BlendMode> find_blend_mode(std::string_view identifier) noexcept;

/// Which part of a layer a process acts on.
enum class TargetPart {
    /// The layer's samples (only pixel layers have any).
    pixels,
    /// The layer's mask.
    mask,
};

/// What a process acts on within a document: the pixels or the mask of one layer (or group;
/// a group has only a mask to act on).
struct Target {
    LayerId layer{};
    TargetPart part = TargetPart::pixels;

    friend bool operator==(const Target&, const Target&) = default;
};

/// One layer of a document, as the document holds it. A layer cannot be changed through this
/// class; every change goes through the document (see document.h), which replaces the layer by a
/// changed copy and records the step in its history (showing or hiding a layer, and switching
/// its mask off or on, is no step).
///
/// Images are held through shared pointers to const images: they are never modified after the
/// document took them, so they can be shared between the layers of a document, its history, its
/// render cache and the caller without copying, and read from any thread at any time.
class Layer {
  public:
    [[nodiscard]] LayerId id() const noexcept { return id_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] LayerKind kind() const noexcept { return kind_; }

    /// The group the layer is in, or LayerId{} (0) for a layer at the top level of the stack.
    [[nodiscard]] LayerId parent() const noexcept { return parent_; }

    /// Whether the layer takes part in the composite. Invisible layers are skipped; the layers
    /// inside a hidden group take no part either, whatever their own visibility.
    [[nodiscard]] bool visible() const noexcept { return visible_; }

    /// How much the layer covers what lies below it, from 0 (not at all) to 1 (fully).
    [[nodiscard]] double opacity() const noexcept { return opacity_; }

    /// How the layer is combined with the composite below it, before opacity and mask weigh the
    /// result (see BlendMode). New layers are normal, and a group is always normal.
    [[nodiscard]] BlendMode blend_mode() const noexcept { return blend_mode_; }

    /// Whether the layer is clipped to the layer below it: it then acts only on the content of
    /// its base, the nearest layer below it in its group that is not clipped itself, and shows
    /// only where the base shows (see "Clipping" at the top of document.h and
    /// Document::clip_base). Only pixel and adjustment layers can be clipped, and only to a pixel
    /// or adjustment layer; a group is never clipped. New layers are not clipped unless asked.
    [[nodiscard]] bool clipped() const noexcept { return clipped_; }

    /// The layer mask: a single-channel image of the document's width and height with values
    /// from 0 to 1 (never NaN), which multiply the opacity pixel by pixel while it is switched on
    /// (mask_enabled). Null if the layer has no mask.
    [[nodiscard]] const std::shared_ptr<const Image>& mask() const noexcept { return mask_; }

    /// Whether the mask takes part in the composite. A mask that is switched off stays with the
    /// layer and can be chosen, painted on and processed, but the layer is composed as if it
    /// had none (see "Switching a mask off and on" at the top of document.h and
    /// Document::set_layer_mask_enabled). True for a layer without a mask, and for every new or
    /// replaced mask; a layer whose mask is removed keeps the switch for a mask that undo brings
    /// back.
    [[nodiscard]] bool mask_enabled() const noexcept { return mask_enabled_ || !mask_; }

    /// The samples of a pixel layer: an image of the document's width, height and number of
    /// channels, without metadata (the document holds the metadata). Null for an adjustment
    /// layer and a group.
    [[nodiscard]] const std::shared_ptr<const Image>& pixels() const noexcept { return pixels_; }

    /// The process of an adjustment layer; null for a pixel layer and a group. Its declaration
    /// says that it keeps the image size.
    [[nodiscard]] const Process* process() const noexcept { return process_; }

    /// The parameters of an adjustment layer's process, which pass the process's check; empty for
    /// a pixel layer and a group.
    [[nodiscard]] const std::optional<ParameterSet>& parameters() const noexcept {
        return parameters_;
    }

  private:
    friend struct detail::DocumentAccess;
    Layer() = default;

    LayerId id_{};
    std::string name_;
    LayerKind kind_ = LayerKind::pixel;
    LayerId parent_{};
    bool visible_ = true;
    double opacity_ = 1.0;
    BlendMode blend_mode_ = BlendMode::normal;
    bool clipped_ = false;
    std::shared_ptr<const Image> mask_;
    /// The switch as the user left it, kept while the layer has no mask (in a state before its
    /// mask was made, or after it was removed), so that a mask that undo or redo brings back is
    /// as the user left it, as visibility is.
    bool mask_enabled_ = true;
    std::shared_ptr<const Image> pixels_;
    const Process* process_ = nullptr;
    std::optional<ParameterSet> parameters_;
    /// Unique within the document for every layer object it creates: a layer that is changed in
    /// any way gets a new revision. The history uses it to recognise unchanged layers.
    std::uint64_t revision_ = 0;
    /// The revision the layer got when anything but its name, visibility or mask switch
    /// last changed: layers that differ only in those share it. The render cache keys composites
    /// by it, so that a layer shown again finds the composites it had (see Document::render).
    std::uint64_t content_revision_ = 0;
};

/// How the result of a process that makes a selection (ProcessDeclaration::makes_selection) is
/// combined with the selection a document has (Document::select). With w the weight of the
/// selection before and r the result at a pixel, the new weight is:
/// - replace: r;
/// - add: w + (1 - w) r, the union (r where w is 0, 1 where either is 1);
/// - subtract: w (1 - r), what was selected and is not in the result;
/// - intersect: w r, what is in both.
/// Add and intersect are the algebraic sum and the algebraic product of fuzzy sets, which L. A.
/// Zadeh, "Fuzzy sets", Information and Control 8 (1965), 338-353, defines besides the union and
/// intersection by maximum and minimum; unlike those, they let the soft edges of both take part.
/// Without a selection, replace, add and intersect give r, and subtract gives 1 - r (a document
/// without a selection acts everywhere, but adding to "everything" would give nothing new).
enum class SelectionCombination { replace, add, subtract, intersect };

/// The selection of a document: where a process acts, and how strongly.
///
/// A selection holds a weight from 0 to 1 for every pixel: 0 leaves the pixel as it was, 1 takes
/// the process's result, and a value between mixes the two (see Document::apply). It is stored
/// as a single-channel image of the document's width and height with values from 0 to 1 (never
/// NaN), as it was set, and a flag that says whether it is inverted. Inverting only flips the
/// flag, so it costs no memory and inverting twice gives back exactly the selection that was set.
///
/// A selection can be switched off without removing it: processes then act everywhere, as
/// without a selection, until it is switched on again (Document::set_selection_enabled).
class Selection {
  public:
    /// The samples as they were set; the weights are these, or 1 minus these if inverted().
    [[nodiscard]] const std::shared_ptr<const Image>& image() const noexcept { return image_; }

    [[nodiscard]] bool inverted() const noexcept { return inverted_; }

    /// Whether processes act through the selection; false while it is switched off.
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

    /// The weight of one pixel: the sample, or 1 minus the sample (computed in double precision)
    /// if the selection is inverted. Throws std::out_of_range for a pixel outside the image.
    [[nodiscard]] double weight(std::size_t x, std::size_t y) const;

    /// The weights as an image (one new image). The weights of an inverted selection are rounded
    /// to 32-bit floating point here; Document::apply uses them in double precision.
    [[nodiscard]] Image weights() const;

  private:
    friend struct detail::DocumentAccess;
    Selection() = default;

    std::shared_ptr<const Image> image_;
    bool inverted_ = false;
    bool enabled_ = true;
};

} // namespace starbench
