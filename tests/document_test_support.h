// SPDX-License-Identifier: GPL-3.0-or-later

// Helpers shared by the tests of the document model: processes made for the tests, an
// independent straightforward flattening, and saved copies of a document's state.

#pragma once

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace starbench::test {

/// A process for tests: adds the parameter "offset" to every sample, fails with ProcessError
/// when the parameter "fail" is on, and counts how often it computed a result. It keeps the size
/// unless made otherwise; one that does not keep it adds a column.
class OffsetProcess final : public Process {
  public:
    explicit OffsetProcess(std::string identifier = "test_offset", bool keeps_size = true);

    /// Number of results computed so far.
    [[nodiscard]] std::size_t runs() const noexcept { return runs_.load(); }

    /// The first sample of the input and of the result of the last run, to see which buffers
    /// the document hands to a process and what it keeps of the result.
    [[nodiscard]] const float* last_input() const noexcept { return last_input_.load(); }
    [[nodiscard]] const float* last_result() const noexcept { return last_result_.load(); }

    [[nodiscard]] ParameterSet with_offset(double offset) const;

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override;

  private:
    mutable std::atomic<std::size_t> runs_{0};
    mutable std::atomic<const float*> last_input_{nullptr};
    mutable std::atomic<const float*> last_result_{nullptr};
};

/// A process for tests that reads the image's metadata (ProcessDeclaration::reads_metadata):
/// adds the parameter "offset" and the real value of the header keyword TESTOFFS (0 without it)
/// to every sample, and counts how often it computed a result.
class HeaderOffsetProcess final : public Process {
  public:
    explicit HeaderOffsetProcess(std::string identifier = "test_header_offset");

    [[nodiscard]] std::size_t runs() const noexcept { return runs_.load(); }

    [[nodiscard]] ParameterSet with_offset(double offset) const;

    /// Metadata with TESTOFFS set to the value, and another keyword that the process ignores.
    [[nodiscard]] static ImageMetadata header(double value);

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override;

  private:
    mutable std::atomic<std::size_t> runs_{0};
};

/// A single-channel image with weights in 0..1, among them exact 0 and 1 and -0, the smallest
/// subnormal and the largest value below 1.
Image weight_image(std::size_t width, std::size_t height, unsigned seed);

/// Mixing by the rule at the top of starbench/document.h, written out independently.
float reference_mix(float below, float above, double weight);

/// The blended sample of a separable blend mode (or of hue, saturation, colour and luminosity
/// on a channel treated as grey), by the formulas of BlendMode and the rules of
/// starbench/document.h, written out independently.
float reference_blend(BlendMode mode, float below, float layer);

/// The blended pixel of hue, saturation, colour or luminosity for three channels, written out
/// independently.
std::array<float, 3> reference_colour_blend(BlendMode mode, const std::array<float, 3>& below,
                                            const std::array<float, 3>& layer);

/// Whether a mode blends whole pixels in a document with this many channels: hue, saturation,
/// colour and luminosity with three channels.
bool blends_whole_pixels(BlendMode mode, std::size_t channels);

/// The composite of a document computed in the plainest way: from black, every layer bottom to
/// top, adjustment layers applied to a copy of the composite below on the CPU (also at opacity 0
/// or when invisible layers are around), every sample blended by reference_blend (or a pixel by
/// reference_colour_blend) and mixed by reference_mix. A group is walked through the tree
/// (Document::children): its layers act on a copy of the composite below it, which is then
/// mixed with that composite by the group's opacity and mask. A mask that is switched off weighs
/// nothing, as if the layer had none. A base with clipped layers starts
/// its unit's content from its own samples (its process on the composite for an adjustment
/// base), the visible clipped layers act on the content in turn, and the base then blends and
/// mixes the content in as it would its own samples.
Image reference_composite(const Document& document);

/// A deep copy of everything that undo and redo restore.
struct LayerSnapshot {
    LayerId id{};
    std::string name;
    LayerKind kind = LayerKind::pixel;
    LayerId parent{};
    bool visible = true;
    bool mask_enabled = true;
    double opacity = 1.0;
    BlendMode blend_mode = BlendMode::normal;
    bool clipped = false;
    std::optional<Image> mask;
    std::optional<Image> pixels;
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
};

struct DocumentSnapshot {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    std::vector<LayerSnapshot> layers;
    std::optional<Image> selection;
    bool selection_inverted = false;
    bool selection_enabled = true;
    ImageMetadata metadata;
    LayerId active{};
    bool mask_selected = false;
};

DocumentSnapshot snapshot(const Document& document);

/// Whether two snapshots are equal, with bit-identical images.
bool same_state(const DocumentSnapshot& a, const DocumentSnapshot& b);

} // namespace starbench::test
