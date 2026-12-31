// SPDX-License-Identifier: GPL-3.0-or-later

// Project files (starbench/project_file.h): the writer and the reader. The layout is described in
// docs/formats/project.md. The header and data blocks are read by the code the XISF image reader
// uses (io/xisf_header.h); the writer is this file's own, since libXISF can neither write
// elements of another namespace nor stream blocks to a file.
//
// The composite hash is XXH64 (io/xxh64.h).

#include <starbench/project_file.h>

#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/version.h>

#include "io/binary_file.h"
#include "io/format.h"
#include "io/save_progress.h"

#if STARBENCH_WITH_XISF
#include "document/mixing.h"
#include "document/pixel_metadata.h"
#include "external/sha256.h"
#include "io/xisf_format.h"
#include "io/xisf_header.h"
#include "io/xxh64.h"
#include "process/parallel.h"
#include "text/number_text.h"

#include <zstd.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <stdexcept>
#include <system_error>
#include <tuple>

namespace starbench {

namespace {

// Runs function and turns every exception it throws but a cancellation into ImageIoError naming
// path. Where memory ran out, the std::bad_alloc is nested in it, so that a caller can tell that
// from a damaged file.
template <typename Function>
auto in_file_context(const std::filesystem::path& path,
                     Function&& function) -> decltype(function()) {
    try {
        return function();
    } catch (const ImageIoError&) {
        throw;
    } catch (const ProcessCancelled&) {
        throw;
    } catch (const std::bad_alloc&) {
        std::throw_with_nested(ImageIoError(path, "not enough memory"));
    } catch (const std::exception& error) {
        throw ImageIoError(path, error.what());
    } catch (...) {
        throw ImageIoError(path, "unknown error");
    }
}

} // namespace

#if STARBENCH_WITH_XISF

static_assert(std::endian::native == std::endian::little,
              "project files store samples little-endian, as the memory holds them");

namespace {

using detail::FormatError;
using detail::XmlElement;

/// Blocks start at multiples of this, as the composite does (9.2 allows any alignment).
constexpr std::uint64_t block_alignment = 4096;
/// The size of the subblocks of a compressed block before compression.
constexpr std::size_t subblock_size = std::size_t{16} << 20U;
/// zstd's fastest level: with byte shuffling it compresses nearly as well as the higher ones.
constexpr int zstd_level = 1;
/// What a number stands in for while the header's size is estimated: the widest uint64.
constexpr std::string_view widest_number = "18446744073709551615";

constexpr std::string_view description =
    "Starbench project. The image is the composite. Starbench stores the editable layers "
    "separately in this file. Saving this file in another program may discard the layers.";

} // namespace

namespace {

// "xxh64:" and the hash of the samples as the composite's data block holds them, in 16
// lower-case hexadecimal digits.
std::string composite_hash(const Image& composite) {
    const std::uint64_t hash = detail::xxh64(std::as_bytes(composite.samples()));
    std::string text = "xxh64:";
    for (int shift = 60; shift >= 0; shift -= 4) {
        text += "0123456789abcdef"[(hash >> static_cast<unsigned>(shift)) & 0xFU];
    }
    return text;
}

std::uint64_t aligned(std::uint64_t position) {
    return (position + block_alignment - 1) / block_alignment * block_alignment;
}

std::string geometry(const Image& image) {
    return std::to_string(image.width()) + ":" + std::to_string(image.height()) + ":" +
           std::to_string(image.channels());
}

const char* boolean_text(bool value) { return value ? "true" : "false"; }

// The time in UTC as an XISF TimePoint (ISO 8601, 11.2).
std::string time_point_text(std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &seconds);
#else
    gmtime_r(&seconds, &parts);
#endif
    std::array<char, 32> text{};
    const std::size_t length =
        std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%SZ", &parts);
    return std::string(text.data(), length);
}

/// A layer or group of the project element before its blocks are read.
struct ReadLayer {
    LayerContents contents;
    /// The elements of the pixels and the mask; 0 for none.
    std::size_t pixels = 0;
    std::size_t mask = 0;
};

struct ReadPlan {
    const XmlElement* element;
    std::size_t composite;
    std::size_t width, height, channels;
    std::vector<ReadLayer> layers;
    std::size_t selection = 0;
    double samples = 0;
    std::size_t profile = 0;
    std::size_t source_header = 0;
    std::size_t composite_grid = 0;
    /// A snapshot that is not read (ProjectReading::left_out).
    bool left_out = false;
};

// Only reuse attached pixels with exactly the same geometry, decoding instructions and
// checksum: a block that names another checksum, or one where the other has none, must still be
// verified itself. Inline data have no file offset.
using Attachment =
    std::tuple<std::uint64_t, std::uint64_t, std::string, std::string, std::string, std::string>;
using ReadImages = std::map<Attachment, std::weak_ptr<const Image>>;

// A rename must not redirect a pending read to a different project. All archive copies
// share the original stream. The weak cache does not pin images after the last user exits.
struct ProjectInput {
    explicit ProjectInput(const std::filesystem::path& path)
        : file(detail::InputFile::retained(path)), header(detail::read_xisf_header(file)) {}
    detail::InputFile file;
    const detail::XisfHeader header;
    ReadImages images;
    std::mutex mutex;
};

// A one-pixel image stands for a block while assembling a deferred stack's metadata.
struct BlockSlot {
    std::size_t element;
    bool weights;
};
using BlockSlots = std::map<const Image*, BlockSlot>;

// The reader already knows the full layout of a deferred stack. The header pass needs
// the layer structure and metadata, but never the samples.
struct FileSnapshot {
    std::shared_ptr<ProjectInput> input;
    ReadPlan plan;
    HistoryStorage storage;
    std::filesystem::path path;
    std::string workflow;

    SnapshotSource::State operator()(const std::vector<HistoryStep>& steps,
                                     const ExecutionContext& context,
                                     BlockSlots* layout = nullptr) const;
};

const FileSnapshot* file_snapshot(const ProjectSnapshot& item) {
    return item.source ? item.source->read.target<FileSnapshot>() : nullptr;
}

struct ImageBlock {
    detail::DataBlock data;
    Attachment key;

    bool reusable() const { return data.place == detail::BlockPlace::attachment; }

    // Only keep the encoding the writer itself uses: exactly its subblocks, each of a size
    // above 0. A different chunk layout, or subblocks of size 0 after the last, may also need
    // more space for the subblock list than the header pass reserved.
    bool can_copy_encoded() const {
        const auto& compression = data.compression;
        if (!compression || compression->codec != detail::Codec::zstd ||
            compression->shuffle_item_size != sizeof(float))
            return false;
        auto remaining = data.size;
        for (const auto& [stored, size] : compression->subblocks) {
            if (stored == 0 || remaining == 0 || stored > size ||
                size != std::min<std::uint64_t>(remaining, subblock_size))
                return false;
            remaining -= size;
        }
        return remaining == 0;
    }
};

ImageBlock checked_image_block(const detail::XisfHeader& header, std::size_t index,
                               std::size_t width, std::size_t height, std::size_t channels);

struct EncodedBlock {
    std::vector<std::byte> bytes;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> subblocks;
};

std::shared_ptr<const Image> read_block(ProjectInput& input, const ImageBlock& block,
                                        std::size_t width, std::size_t height, std::size_t channels,
                                        const ExecutionContext& progress,
                                        EncodedBlock* encoded = nullptr, ImageMetadata grid = {});

// --- Writing ----------------------------------------------------------------------------------

/// A compressed block of the project element: a layer's pixels or mask, or the selection.
struct PlannedBlock {
    std::weak_ptr<const Image> image;
    std::string dimensions;
    std::uint64_t bytes;
    std::uint64_t position = 0;
    /// Compressed and uncompressed size of each subblock, once written.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> subblocks;
    /// The SHA-256 digest of the bytes as stored, once written with checksums.
    std::string digest = {};

    [[nodiscard]] std::size_t subblock_count() const {
        return static_cast<std::size_t>(bytes / subblock_size + (bytes % subblock_size != 0));
    }
};

// Only the directory of written blocks outlives a deferred snapshot. An address can be
// reused by the next snapshot, so always check that its original owner is still alive.
struct BlockPlan {
    std::uint64_t subblock_text_size = 0;
    std::vector<PlannedBlock> blocks;
    std::map<const Image*, std::pair<std::weak_ptr<const Image>, std::size_t>> indices;
    std::map<std::uint64_t, std::size_t> hashes;
    // Inline blocks are read separately, and so are blocks with different checksums (Attachment).
    // A mask needs a range check even if the same attachment has already served as a monochrome
    // pixel layer.
    using SourceKey = std::tuple<const ProjectInput*, Attachment, bool, std::size_t>;
    std::map<SourceKey, std::size_t> sources;
    double read_bytes = 0;
    double input_bytes = 0;
    std::function<void(PlannedBlock&, const Image&, EncodedBlock*)> write;
    std::function<void(double)> skipped;
    std::function<std::shared_ptr<const Image>(const FileSnapshot&, const ImageBlock&, std::size_t,
                                               EncodedBlock&)>
        read;
    std::function<bool(const PlannedBlock&, const Image&)> matches;

    const PlannedBlock& from_file(const FileSnapshot& file, BlockSlot slot, std::size_t channels) {
        const auto& plan = file.plan;
        auto block = checked_image_block(file.input->header, slot.element, plan.width, plan.height,
                                         channels);
        const auto [entry, first] =
            sources.try_emplace(SourceKey{file.input.get(), block.key, slot.weights,
                                          block.reusable() ? 0 : slot.element},
                                blocks.size());
        if (!first)
            return blocks.at(entry->second);
        if (!read) {
            read_bytes += static_cast<double>(block.data.size);
            input_bytes += static_cast<double>(block.data.size);
            return blocks.emplace_back(
                PlannedBlock{{}, std::get<2>(block.key), block.data.size, 0, {}});
        }
        EncodedBlock encoded;
        const auto image = read(file, block, channels, encoded);
        if (slot.weights) {
            if (const auto problem = detail::sample_outside_unit_range(*image))
                throw FormatError("snapshot mask or selection must hold values from 0 to 1, but " +
                                  *problem);
        }
        entry->second = locate(image, &encoded);
        return blocks.at(entry->second);
    }

    const PlannedBlock& find(const std::shared_ptr<const Image>& image) {
        input_bytes += static_cast<double>(image->samples().size_bytes());
        return blocks.at(locate(image, nullptr));
    }

  private:
    std::size_t locate(const std::shared_ptr<const Image>& image, EncodedBlock* encoded) {
        const auto previous = blocks.size();
        const auto index = insert(image, encoded);
        if (skipped && index < previous)
            skipped(static_cast<double>(blocks[index].bytes));
        return index;
    }

    std::size_t insert(const std::shared_ptr<const Image>& image, EncodedBlock* encoded) {
        auto& [owner, index] = indices[image.get()];
        if (owner.lock() == image)
            return index;
        owner = image;
        index = blocks.size();
        const auto dimensions = geometry(*image);
        const auto bytes = std::as_bytes(image->samples());
        if (matches) {
            // The hash only locates a candidate. Compare every bit, including NaN payloads.
            const auto [candidate, unique] = hashes.try_emplace(detail::xxh64(bytes), index);
            if (!unique) {
                const auto& other = blocks.at(candidate->second);
                if (other.dimensions == dimensions) {
                    const auto live = other.image.lock();
                    if (live ? std::memcmp(bytes.data(), live->samples().data(), bytes.size()) == 0
                             : matches(other, *image)) {
                        index = candidate->second;
                        return index;
                    }
                }
            }
        }
        auto& block = blocks.emplace_back(PlannedBlock{image, dimensions, bytes.size(), 0, {}});
        if (write)
            write(block, *image, encoded);
        return index;
    }
};

using LoadSnapshot = std::function<ProjectSnapshot(const ProjectSnapshot&, BlockSlots&)>;

std::string attr(std::string_view key, std::string_view value) {
    return " " + std::string(key) + "=\"" + detail::xml_escaped(value) + "\"";
}

// Keep ordinary projects readable by builds without variant support. A reader which
// drops the relationships between variants must not resave a tree as loose snapshots.
constexpr std::string_view ordinary_format = "1.1";

void check_variants(const ProjectArchive& archive) {
    std::map<std::string_view, std::string_view> parents;
    std::size_t roots = 0;
    std::size_t primary = 0;
    for (const auto& saved : archive.snapshots) {
        if (!saved.variant)
            continue;
        const auto& variant = *saved.variant;
        if (variant.id.empty() || !parents.emplace(variant.id, variant.parent).second ||
            variant.thumbnail.size() > 128 * 1024) {
            throw FormatError("invalid project variant");
        }
        roots += variant.parent.empty() ? 1U : 0U;
        primary += variant.primary ? 1U : 0U;
    }
    if (parents.empty() && archive.active_variant.empty())
        return;
    if (roots != 1 || primary != 1 || !parents.contains(archive.active_variant))
        throw FormatError("invalid root, main or active project variant");

    // Walk each chain once without relying on the call stack for deep trees.
    std::set<std::string_view> checked;
    for (const auto& [id, parent] : parents) {
        std::vector<std::string_view> path;
        auto current = id;
        while (!current.empty() && !checked.contains(current)) {
            const auto entry = parents.find(current);
            if (entry == parents.end() || path.size() >= parents.size())
                throw FormatError("missing parent or cycle in project variants");
            path.push_back(current);
            current = entry->second;
        }
        checked.insert(path.begin(), path.end());
    }
}

// Takes the snapshot out of the archive. A variant leaves the tree as one deleted in the program
// does: its children move to its parent; of the children of the root the first takes its place,
// and the others go under that one; for the main variant the open one becomes the main one.
void take_out(ProjectArchive& archive, std::size_t index) {
    if (const auto variant = archive.snapshots[index].variant) {
        std::string parent = variant->parent;
        for (auto& saved : archive.snapshots) {
            if (!saved.variant)
                continue;
            if (saved.variant->parent == variant->id) {
                saved.variant->parent = parent;
                if (parent.empty())
                    parent = saved.variant->id;
            }
            if (variant->primary && saved.variant->id == archive.active_variant)
                saved.variant->primary = true;
        }
    }
    archive.snapshots.erase(archive.snapshots.begin() + static_cast<std::ptrdiff_t>(index));
}

std::string time_attribute(std::optional<StepTime> time) {
    if (time) {
        return attr("ms", std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                             time->time_since_epoch())
                                             .count()));
    }
    return {};
}

void append_step(const HistoryStep& step, std::string& xml) {
    xml += "<sb:Step" + attr("kind", std::to_string(static_cast<int>(step.kind))) +
           attr("text", step.description) + attr("program", step.program);
    if (!step.comment.empty())
        xml += attr("comment", step.comment);
    if (!step.workflow_step.empty())
        xml += attr("workflow", step.workflow_step);
    xml += time_attribute(step.recorded);
    if (step.target) {
        xml += attr("layer", std::to_string(static_cast<std::uint64_t>(step.target->layer)));
        if (step.target->part == TargetPart::mask)
            xml += attr("mask", "true");
    }
    if (!step.process) {
        xml += "/>";
        return;
    }
    if (step.visibility) {
        const auto ids = [](const std::vector<LayerId>& layers) {
            std::string result;
            for (auto id : layers) {
                if (!result.empty())
                    result += ' ';
                result += std::to_string(static_cast<std::uint64_t>(id));
            }
            return result;
        };
        xml += attr("hidden", ids(step.visibility->hidden)) +
               attr("disabled-masks", ids(step.visibility->disabled_masks));
    }
    const auto& process = *step.process;
    xml += attr("process", process.process) + attr("label", process.label) +
           attr("model", std::to_string(static_cast<int>(process.kept_model)));
    if (process.on_selection)
        xml += attr("selection", "true");
    if (process.all_layers)
        xml += attr("all", "true");
    if (process.selection_combination) {
        xml += attr("combine", std::to_string(static_cast<int>(*process.selection_combination)));
    }
    xml += ">";
    for (const auto& parameter : process.parameters) {
        constexpr std::array types{"bool", "int", "real", "text", "points"};
        xml += "<sb:Value" + attr("id", parameter.parameter) +
               attr("type", types.at(parameter.value.index())) +
               attr("value", parameter_value_text(parameter.value)) + "/>";
    }
    xml += "</sb:Step>";
}

void append_archive(const Document& document, std::string& xml) {
    for (const auto& step : document.archive().steps)
        append_step(step, xml);
    for (const auto& step : document.history().first(document.history_position())) {
        append_step(step, xml);
    }
    if (!document.archive().workflow.empty()) {
        xml += "<sb:Workflow" + attr("json", document.archive().workflow) + "/>";
    }
}

/// Writes the header of a project, once with every number as wide as it can be to learn how
/// much room the header needs, and once with the real numbers as the blocks are written.
class HeaderText {
  public:
    HeaderText(const Document& document, const Image& composite, const ProjectSaveOptions& options,
               BlockPlan& blocks, bool estimate, const LoadSnapshot& load)
        : document_(document), composite_(composite), options_(options), blocks_(blocks),
          estimate_(estimate), load_(load) {}

    /// The digests are those of the bytes as stored, empty without checksums.
    std::string text(std::uint64_t composite_position, std::uint64_t composite_size,
                     std::uint64_t icc_position, const std::string& hash,
                     const std::string& created, const std::string& composite_digest,
                     const std::string& icc_digest) {
        std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>)"
                          R"(<xisf version="1.0" xmlns="http://www.pixinsight.com/xisf" )"
                          R"(xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" )"
                          R"(xsi:schemaLocation="http://www.pixinsight.com/xisf )"
                          R"(http://pixinsight.com/xisf/xisf-1.0.xsd" xmlns:sb=")";
        xml += project_namespace;
        xml += R"("><Image id="composite" geometry=")" + geometry(composite_) +
               R"(" sampleFormat="Float32" bounds="0:1" colorSpace=")" +
               (composite_.channels() >= 3 ? "RGB" : "Gray") + R"(" location="attachment:)" +
               number(composite_position) + ":" + number(composite_size) + '"';
        if (options_.compress_composite) {
            xml += R"( compression="zstd+sh:)" + std::to_string(composite_.samples().size_bytes()) +
                   R"(:4")";
        }
        xml += checksum(composite_digest);
        xml += '>';
        xml += detail::xisf_metadata_elements(composite_.metadata());
        const auto& icc = composite_.metadata().icc_profile;
        if (!icc.empty()) {
            xml += R"(<ICCProfile location="attachment:)" + number(icc_position) + ":" +
                   std::to_string(icc.size()) + '"' + checksum(icc_digest) + "/>";
        }
        xml += "</Image>";

        xml += R"(<sb:Project format=")";
        const auto& active = document_.archive().active_variant;
        const auto format = active.empty() ? ordinary_format : project_format_version;
        xml += format;
        xml += R"(" reader=")";
        xml += format;
        xml += R"(" program=")" + detail::xml_escaped(version()) + R"(" active=")" +
               std::to_string(static_cast<std::uint64_t>(document_.active_layer())) + '"';
        xml += attr("next-layer", std::to_string(document_.next_layer_id()));
        if (!active.empty())
            xml += attr("active-variant", active);
        if (document_.mask_selected()) {
            xml += R"( active-mask="true")";
        }
        xml += R"( composite-hash=")" + hash + R"(">)";
        if (!options_.view.empty()) {
            xml += "<sb:View";
            for (const auto& [name, value] : options_.view) {
                xml += ' ' + name + "=\"" + detail::xml_escaped(value) + '"';
            }
            xml += "/>";
        }
        // The public composite describes the visible pixels. Keep the source header
        // separately when a layer has moved the sky, so reopening applies the map once.
        if (detail::pixel_grid(composite_.metadata()) != detail::pixel_grid(document_.metadata())) {
            xml += "<sb:SourceHeader>" + detail::xisf_metadata_elements(document_.metadata()) +
                   "</sb:SourceHeader>";
        }
        state(document_, xml);
        for (const auto& item : document_.archive().snapshots) {
            layout_ = file_snapshot(item);
            slots_.clear();
            const auto saved = load_(item, slots_);
            const auto& doc = *saved.document;
            xml += "<sb:Snapshot" + attr("name", saved.name) + time_attribute(saved.created) +
                   attr("active", std::to_string(static_cast<std::uint64_t>(doc.active_layer()))) +
                   attr("next-layer", std::to_string(doc.next_layer_id())) +
                   attr("active-mask", boolean_text(doc.mask_selected()));
            if (saved.variant) {
                const auto& variant = *saved.variant;
                xml += attr("variant", variant.id) + attr("parent", variant.parent) +
                       attr("comment", variant.comment) + attr("thumbnail", variant.thumbnail) +
                       attr("primary", boolean_text(variant.primary));
            }
            xml += ">";
            xml += "<sb:Composite" + block(saved.composite) + ">";
            xml += detail::xisf_metadata_elements(doc.metadata());
            if (!saved.composite->metadata().keywords.empty()) {
                xml += "<sb:Grid>" + detail::xisf_metadata_elements(saved.composite->metadata()) +
                       "</sb:Grid>";
            }
            if (!doc.metadata().icc_profile.empty()) {
                constexpr std::string_view hex = "0123456789abcdef";
                std::string profile;
                for (auto byte : doc.metadata().icc_profile) {
                    auto value = std::to_integer<unsigned>(byte);
                    profile += hex[value >> 4U];
                    profile += hex[value & 15U];
                }
                xml += "<sb:Profile" + attr("hex", profile) + "/>";
            }
            xml += "</sb:Composite>";
            state(doc, xml);
            xml += "</sb:Snapshot>";
        }
        xml += "</sb:Project><Metadata>";
        xml += R"(<Property id="XISF:CreationTime" type="TimePoint" value=")" + created + R"("/>)";
        xml += R"(<Property id="XISF:CreatorApplication" type="String">Starbench )" +
               detail::xml_escaped(version()) + "</Property>";
        xml += R"(<Property id="XISF:Description" type="String">)";
        xml += description;
        xml += "</Property></Metadata></xisf>";
        return xml;
    }

  private:
    [[nodiscard]] std::string number(std::uint64_t value) const {
        return estimate_ ? std::string(widest_number) : std::to_string(value);
    }

    // The checksum attribute of a block (10.5) with this digest; empty without checksums. The
    // estimate has no digests yet.
    [[nodiscard]] std::string checksum(std::string_view digest) const {
        if (!options_.checksums) {
            return {};
        }
        return detail::checksum_attribute(estimate_ ? detail::unknown_digest : digest);
    }

    // The attributes of a block's element.
    std::string block(const std::shared_ptr<const Image>& image) {
        if (layout_)
            return attributes(
                blocks_.from_file(*layout_, slots_.at(image.get()), image->channels()));
        return attributes(blocks_.find(image));
    }

    std::string attributes(const PlannedBlock& planned) const {
        std::uint64_t stored = 0;
        std::string subblocks;
        if (estimate_) {
            // Count the widest pairs and their separators without allocating a string
            // proportional to the dimensions declared by an unopened snapshot.
            constexpr auto pair_size = 2 * (widest_number.size() + 1);
            blocks_.subblock_text_size += planned.subblock_count() * pair_size - 1;
        }
        for (const auto& [compressed, size] : planned.subblocks) {
            stored += compressed;
            subblocks += (subblocks.empty() ? "" : ":") + number(compressed) + "," + number(size);
        }
        return R"( geometry=")" + planned.dimensions + R"(" sampleFormat="Float32" location=")" +
               "attachment:" + number(planned.position) + ":" + number(stored) +
               R"(" compression="zstd+sh:)" + std::to_string(planned.bytes) + R"(:4" subblocks=")" +
               subblocks + '"' + checksum(planned.digest);
    }

    // The common attributes of a layer or group and its mask.
    void common(const Layer& layer, std::string& xml) const {
        xml += R"( id=")" + std::to_string(static_cast<std::uint64_t>(layer.id())) + R"(" name=")" +
               detail::xml_escaped(layer.name()) + R"(" visible=")" +
               boolean_text(layer.visible()) + R"(" opacity=")" +
               detail::shortest_real_text(layer.opacity()) + '"';
        if (layer.mask()) {
            xml += std::string(R"( mask-enabled=")") + boolean_text(layer.mask_enabled()) + '"';
        }
    }

    void state(const Document& document, std::string& xml) {
        append_archive(document, xml);
        if (const auto& selection = document.selection()) {
            xml += std::string(R"(<sb:Selection inverted=")") +
                   boolean_text(selection->inverted()) + R"(" enabled=")" +
                   boolean_text(selection->enabled()) + '"' + block(selection->image()) + "/>";
        }
        layers(document, LayerId{}, xml);
    }

    // The layers and groups in the group (LayerId{} for the top level), from the bottom up.
    void layers(const Document& document, LayerId group, std::string& xml) {
        for (std::size_t position = 0; position < document.layer_count(); ++position) {
            const Layer& layer = document.layer_at(position);
            if (layer.parent() != group) {
                continue;
            }
            if (layer.kind() == LayerKind::group) {
                xml += "<sb:Group";
                common(layer, xml);
                xml += '>';
                mask(layer, xml);
                layers(document, layer.id(), xml);
                xml += "</sb:Group>";
                continue;
            }
            const bool pixel = layer.kind() == LayerKind::pixel;
            xml += std::string("<sb:Layer kind=\"") + (pixel ? "pixel" : "adjustment") + '"';
            common(layer, xml);
            xml += R"( blend=")" + std::string(blend_mode_identifier(layer.blend_mode())) + '"';
            if (layer.clipped()) {
                xml += R"( clipped="true")";
            }
            if (!pixel) {
                xml += R"( process=")" +
                       detail::xml_escaped(layer.process()->declaration().identifier) + '"';
            }
            xml += '>';
            mask(layer, xml);
            if (pixel) {
                xml += "<sb:Pixels" + block(layer.pixels());
                const auto& grid = layer.pixels()->metadata();
                xml += grid.keywords.empty()
                           ? "/>"
                           : ">" + detail::xisf_metadata_elements(grid) + "</sb:Pixels>";
            } else {
                const ParameterSet& parameters = *layer.parameters();
                for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
                    // Omit defaults that older readers would reject as unknown settings.
                    if (parameter.identifier == "blend" &&
                        parameters.declaration().identifier == "multiscale_detail" &&
                        parameters.choice("blend") == "add")
                        continue;
                    if (parameter.identifier == "star_edits" &&
                        parameters.declaration().identifier == "faint_stars" &&
                        parameters.text(parameter.identifier).empty())
                        continue;
                    xml += R"(<sb:Parameter id=")" + detail::xml_escaped(parameter.identifier) +
                           R"(" value=")" +
                           detail::xml_escaped(parameters.to_text(parameter.identifier)) + R"("/>)";
                }
            }
            xml += "</sb:Layer>";
        }
    }

    void mask(const Layer& layer, std::string& xml) {
        if (layer.mask()) {
            xml += "<sb:Mask" + block(layer.mask()) + "/>";
        }
    }

    const Document& document_;
    const Image& composite_;
    const ProjectSaveOptions& options_;
    BlockPlan& blocks_;
    bool estimate_;
    const LoadSnapshot& load_;
    const FileSnapshot* layout_ = nullptr;
    BlockSlots slots_;
};

/// A file written from the front with room left for the header, which is written last.
class ProjectWriter {
  public:
    explicit ProjectWriter(const std::filesystem::path& path)
        : path_(path),
          stream_(path, std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc),
          pieces_(path) {
        if (!stream_) {
            throw FormatError("cannot create the file");
        }
    }

    [[nodiscard]] std::uint64_t position() const noexcept { return position_; }

    /// The bytes written after the last piece the disk was waited for
    /// (detail::DiskPieces::pending): an estimate of what the final flush still writes.
    [[nodiscard]] std::uint64_t pending() const noexcept { return pieces_.pending(position_); }
    /// Whether the file goes to the disk in pieces while it is written, and their size.
    [[nodiscard]] bool in_pieces() const noexcept { return pieces_.in_pieces(); }
    [[nodiscard]] std::uint64_t piece_size() const noexcept { return pieces_.piece_size(); }

    void write(std::span<const std::byte> bytes) {
        stream_.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
        check();
        if (digest_) {
            digest_->add({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        }
        position_ += bytes.size();
        if (pieces_.unstarted(position_) >= pieces_.piece_size()) {
            stream_.flush();
            check();
            pieces_.handed_over(position_);
            pieces_.check();
        }
    }

    /// Takes the digest of what is written from here to end_block.
    void begin_block() { digest_.emplace(); }
    [[nodiscard]] std::string end_block() {
        std::string digest = digest_->hex_digest();
        digest_.reset();
        return digest;
    }

    // Check an earlier attachment without keeping its source snapshot in memory.
    bool matches(const PlannedBlock& block, const Image& image, const ExecutionContext& context);

    // Zeros up to position.
    void pad_to(std::uint64_t position) {
        static const std::array<std::byte, block_alignment> zeros{};
        while (position_ < position) {
            const auto count = static_cast<std::size_t>(
                std::min<std::uint64_t>(zeros.size(), position - position_));
            write(std::span(zeros).first(count));
        }
    }

    // The preamble and the header at the start of the file, the header padded with zeros to
    // size bytes.
    void write_header(const std::string& xml, std::uint64_t size) {
        if (xml.size() > size || size > std::numeric_limits<std::uint32_t>::max()) {
            throw std::logic_error("the project header does not fit its room");
        }
        std::string head(detail::xisf_signature);
        for (unsigned i = 0; i < 4; ++i) {
            head += static_cast<char>((size >> (8U * i)) & 0xFFU);
        }
        head.append(4, '\0');
        head += xml;
        head.append(static_cast<std::size_t>(size - xml.size()), '\0');
        stream_.seekp(0, std::ios::beg);
        stream_.write(head.data(), static_cast<std::streamsize>(head.size()));
        check();
    }

    void close() {
        stream_.close();
        if (!stream_) {
            throw FormatError("error while finishing the file (is the disk full?)");
        }
    }

    /// After close: asks the system to flush the file to the disk and waits
    /// (detail::DiskPieces::finish).
    void flush_to_disk() { pieces_.finish(path_); }

  private:
    void check() const {
        if (!stream_) {
            throw FormatError("error while writing the file (is the disk full?)");
        }
    }

    std::filesystem::path path_;
    std::fstream stream_;
    detail::DiskPieces pieces_;
    std::uint64_t position_ = 0;
    std::optional<detail::Sha256> digest_;
};

// The bytes of a block's samples after byte shuffling with an item size of 4 (10.6.3), from
// begin to end: the first bytes of all samples, then the second bytes, and so on.
void shuffled_part(std::span<const float> samples, std::uint64_t begin, std::uint64_t end,
                   std::byte* out) {
    const auto* bytes = reinterpret_cast<const std::byte*>(samples.data());
    const std::uint64_t items = samples.size();
    std::uint64_t plane = begin / items;
    std::uint64_t item = begin % items;
    for (std::uint64_t at = begin; at < end; ++at) {
        *out++ = bytes[item * 4 + plane];
        if (++item == items) {
            item = 0;
            ++plane;
        }
    }
}

bool ProjectWriter::matches(const PlannedBlock& block, const Image& image,
                            const ExecutionContext& context) {
    stream_.seekg(static_cast<std::streamoff>(block.position), std::ios::beg);
    std::vector<std::byte> buffer, decoded;
    std::uint64_t offset = 0;
    bool equal = true;
    for (const auto& [stored, size] : block.subblocks) {
        if (context.cancel_requested())
            throw ProcessCancelled();
        buffer.resize(static_cast<std::size_t>(size));
        decoded.resize(buffer.size());
        const bool raw = stored == size;
        stream_.read(reinterpret_cast<char*>(raw ? decoded.data() : buffer.data()),
                     static_cast<std::streamsize>(stored));
        if (!stream_ || (!raw && ZSTD_decompress(decoded.data(), decoded.size(), buffer.data(),
                                                 static_cast<std::size_t>(stored)) != size)) {
            throw FormatError("cannot verify a previously written project block");
        }
        shuffled_part(image.samples(), offset, offset + size, buffer.data());
        if (buffer != decoded) {
            equal = false;
            break;
        }
        offset += size;
    }
    stream_.seekp(static_cast<std::streamoff>(position_), std::ios::beg);
    check();
    return equal;
}

// Use a single zstd frame for the public image, so readers need no subblock support.
// Shuffle across the whole image while holding only one piece of it at a time.
void write_compressed_composite(std::span<const float> samples, ProjectWriter& writer,
                                const ExecutionContext& context,
                                const std::function<void(std::uint64_t, std::uint64_t)>& written) {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> stream(ZSTD_createCCtx(), ZSTD_freeCCtx);
    if (!stream)
        throw std::bad_alloc();
    const auto check = [](std::size_t result) {
        if (ZSTD_isError(result))
            throw FormatError(std::string("zstd cannot compress the composite: ") +
                              ZSTD_getErrorName(result));
        return result;
    };
    const auto total = samples.size_bytes();
    check(ZSTD_CCtx_setParameter(stream.get(), ZSTD_c_compressionLevel, zstd_level));
    check(ZSTD_CCtx_setPledgedSrcSize(stream.get(), total));
    std::vector<std::byte> input(std::min(total, subblock_size));
    std::vector<std::byte> output(ZSTD_CStreamOutSize());
    for (std::size_t start = 0; start < total;) {
        if (context.cancel_requested())
            throw ProcessCancelled();
        const auto size = std::min(input.size(), total - start);
        shuffled_part(samples, start, start + size, input.data());
        start += size;
        const auto before = writer.position();
        ZSTD_inBuffer source{input.data(), size, 0};
        const auto mode = start == total ? ZSTD_e_end : ZSTD_e_continue;
        std::size_t pending = 0;
        do {
            ZSTD_outBuffer target{output.data(), output.size(), 0};
            pending = check(ZSTD_compressStream2(stream.get(), &target, &source, mode));
            writer.write(std::span(output).first(target.pos));
        } while (source.pos < size || (mode == ZSTD_e_end && pending != 0));
        written(size, writer.position() - before);
    }
}

// Compresses the block's subblocks, as many at once as the memory limit allows, and writes them
// in their order; written hears the original and the stored size of each subblock once it is
// written. context gives the threads and the cancellation.
void write_block(PlannedBlock& block, const Image& image, ProjectWriter& writer,
                 std::size_t in_flight, ProjectSaveResult& result, const ExecutionContext& context,
                 const std::function<void(std::uint64_t size, std::uint64_t stored)>& written) {
    const auto samples = image.samples();
    const std::uint64_t total = block.bytes;
    const std::size_t count = block.subblock_count();
    block.position = writer.position();
    for (std::size_t first = 0; first < count; first += in_flight) {
        const std::size_t batch = std::min(in_flight, count - first);
        std::vector<std::vector<std::byte>> compressed(batch);
        detail::parallel_for(batch, 1, context, [&](std::size_t begin, std::size_t end) {
            std::vector<std::byte> input;
            for (std::size_t i = begin; i < end; ++i) {
                const std::uint64_t start = (first + i) * std::uint64_t{subblock_size};
                const auto size =
                    static_cast<std::size_t>(std::min<std::uint64_t>(subblock_size, total - start));
                input.resize(size);
                shuffled_part(samples, start, start + size, input.data());
                std::vector<std::byte>& out = compressed[i];
                out.resize(ZSTD_compressBound(size));
                const std::size_t written_size =
                    ZSTD_compress(out.data(), out.size(), input.data(), size, zstd_level);
                if (ZSTD_isError(written_size) != 0U) {
                    throw FormatError(std::string("zstd cannot compress a block: ") +
                                      ZSTD_getErrorName(written_size));
                }
                if (written_size >= size) {
                    // Stored as it is (10.6.1): compressed and uncompressed size are equal.
                    out.assign(input.begin(), input.begin() + static_cast<std::ptrdiff_t>(size));
                } else {
                    out.resize(written_size);
                    out.shrink_to_fit();
                }
            }
        });
        for (std::size_t i = 0; i < batch; ++i) {
            const std::uint64_t start = (first + i) * std::uint64_t{subblock_size};
            const std::uint64_t size = std::min<std::uint64_t>(subblock_size, total - start);
            writer.write(compressed[i]);
            block.subblocks.emplace_back(compressed[i].size(), size);
            result.compressed_layer_bytes += compressed[i].size();
            written(size, compressed[i].size());
            compressed[i] = {};
        }
    }
    result.layer_bytes += total;
}

// Refuses a document whose groups nest deeper than the reader takes the elements of a header
// (detail::max_xml_depth): xisf, sb:Project, the groups about a layer, the layer, and its child
// (pixels, mask or parameter).
void check_nesting(const Document& document, std::size_t extra = 0) {
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        const Layer& layer = document.layer_at(position);
        std::size_t groups = 0;
        for (LayerId parent = layer.parent(); parent != LayerId{};
             parent = document.layer(parent).parent()) {
            ++groups;
        }
        const bool child = layer.kind() == LayerKind::pixel || layer.mask() != nullptr ||
                           (layer.kind() == LayerKind::adjustment &&
                            !layer.parameters()->declaration().parameters.empty());
        if (groups + extra + 3 + (child ? 1 : 0) > detail::max_xml_depth) {
            throw FormatError("the layer " + detail::shown(layer.name()) + " lies in " +
                              std::to_string(groups) +
                              " groups, one inside the other; a project keeps at most " +
                              std::to_string(detail::max_xml_depth - 4 - extra));
        }
    }
}

/// The work of saving a project, done and still to do, in the time it takes (save_progress.h).
/// The processor (hashing, copying, compressing) and the disk work at the same time while the
/// file is written (detail::DiskPieces): the writing takes as long as the slower of them. The
/// last pieces go to the disk in the final flush, and the digest reads the file after it.
/// Where the file does not go to the disk in pieces, the final flush is counted with all of it,
/// though the system may write some of it before on its own.
struct ProjectWork {
    bool digest = false;
    /// Whether the file goes to the disk in pieces while it is written, and their size.
    bool in_pieces = true;
    double piece = static_cast<double>(detail::DiskPieces::piece);
    /// How much slower compression is than with the reference's threads.
    double compress_factor = 1.0;
    /// Hashing a stored byte for the checksum of its block; 0 without checksums.
    double checksum = 0;
    /// The time of the work finished outside the writing (the snapshots loaded; after the final
    /// flush, the writing too), and of the processor's work done in the writing.
    double finished = 0;
    double processor = 0;
    /// The bytes of the composite to hash, to write as it is and to compress on one stream, and
    /// of the blocks to compress.
    double hash = 0;
    double composite = 0;
    double compressed_composite = 0;
    double blocks = 0;
    /// The bytes of the file written so far, and of those passed on to the disk.
    double stored = 0;
    double on_disk = 0;
    /// The original and stored sizes of the subblocks of the blocks compressed so far; the
    /// composite, one image compressed on one stream, does not tell how the blocks compress.
    double compressed = 0;
    double compressed_stored = 0;

    [[nodiscard]] double ratio() const {
        return compressed > 0 ? compressed_stored / compressed : detail::save_cost::expected_ratio;
    }
    [[nodiscard]] double block_cost(double bytes, double stored_bytes) const {
        return (bytes * detail::save_cost::compress_base +
                stored_bytes * detail::save_cost::compress_ratio) *
               compress_factor;
    }
    /// The composite compressed on one stream does not depend on the threads.
    [[nodiscard]] static double composite_cost(double bytes, double stored_bytes) {
        return bytes * detail::save_cost::composite_compress_base +
               stored_bytes * detail::save_cost::composite_compress_ratio;
    }
    /// What the file will hold, as far as it can be told.
    [[nodiscard]] double final_size() const {
        return stored + composite + (compressed_composite + blocks) * ratio();
    }
    /// What the final flush writes: the whole file where it does not go to the disk in
    /// pieces, else one piece. Of the two pieces at most still pending, one is already being
    /// written and the other is usually only partly filled.
    [[nodiscard]] double tail() const {
        return in_pieces ? std::min(final_size(), piece) : final_size();
    }
    [[nodiscard]] double digest_cost() const {
        return digest ? final_size() * detail::save_cost::digest() : 0.0;
    }
    /// The time of the writing, done and in all.
    [[nodiscard]] double writing_done() const {
        return std::max(processor, on_disk * detail::save_cost::disk);
    }
    [[nodiscard]] double writing_total() const {
        const double processor_total =
            processor + hash * detail::save_cost::hash + composite * detail::save_cost::copy +
            composite_cost(compressed_composite, compressed_composite * ratio()) +
            block_cost(blocks, blocks * ratio()) + std::max(0.0, final_size() - stored) * checksum;
        const double disk_total =
            std::max(on_disk, final_size() - tail()) * detail::save_cost::disk;
        return std::max(processor_total, disk_total);
    }

    /// Reports the work done, with left_before more to do before the writing.
    void report(detail::SaveProgress& progress, double left_before = 0.0) const {
        const double done = finished + writing_done();
        progress.report(done, left_before + writing_total() - writing_done() +
                                  tail() * detail::save_cost::disk + digest_cost());
    }
};

// The bytes of the blocks of a document and its composite, each image once.
double document_bytes(const Document& document) {
    std::set<const Image*> seen;
    double bytes = static_cast<double>(document.width() * document.height() * document.channels() *
                                       sizeof(float));
    const auto add = [&](const std::shared_ptr<const Image>& image) {
        if (image && seen.insert(image.get()).second) {
            bytes += static_cast<double>(image->sample_count() * sizeof(float));
        }
    };
    if (const auto& selection = document.selection()) {
        add(selection->image());
    }
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        const Layer& layer = document.layer_at(position);
        add(layer.mask());
        if (layer.kind() == LayerKind::pixel) {
            add(layer.pixels());
        }
    }
    return bytes;
}

// The geometry of each block of a snapshot's state, empty for one it has not: its composite,
// selection, and each layer's mask and pixels in their order. What sizes the blocks the header
// pass plans for the snapshot.
std::string block_layout(const ProjectSnapshot& saved) {
    std::string layout = geometry(*saved.composite);
    const auto add = [&](const std::shared_ptr<const Image>& image) {
        layout += ';';
        if (image) {
            layout += geometry(*image);
        }
    };
    const Document& document = *saved.document;
    add(document.selection() ? document.selection()->image() : nullptr);
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        const Layer& layer = document.layer_at(position);
        add(layer.mask());
        add(layer.kind() == LayerKind::pixel ? layer.pixels() : nullptr);
    }
    return layout;
}

// Writes the project and flushes it to the disk. The progress counts the work in the time it
// takes (save_progress.h); done grows by the cost of each part as it is done, and the
// digest after the writing (ProjectWork::digest) is reckoned in what is left.
ProjectSaveResult write_project(const Document& document, const Image& composite,
                                const std::filesystem::path& path,
                                const ProjectSaveOptions& options, detail::SaveProgress& progress,
                                ProjectWork& work) {
    const ExecutionContext& context = progress.context();
    if (composite.width() != document.width() || composite.height() != document.height() ||
        composite.channels() != document.channels()) {
        throw FormatError("the composite does not have the size of the document");
    }
    check_nesting(document);
    check_variants(document.archive());
    // Created first, so that the estimate knows from the start whether the file goes to the
    // disk in pieces.
    ProjectWriter writer(path);
    work.in_pieces = writer.in_pieces();
    work.piece = static_cast<double>(writer.piece_size());
    // Each subblock in flight holds its input and its output.
    const std::size_t in_flight = std::max<std::size_t>(
        1, options.memory_limit / (subblock_size + ZSTD_compressBound(subblock_size)));
    work.digest = options.digest;
    work.checksum = options.checksums ? detail::save_cost::digest() : 0.0;
    work.compress_factor = detail::save_cost::compress_threads /
                           static_cast<double>(std::max<std::size_t>(
                               1, std::min<std::size_t>(in_flight, context.thread_count())));
    const double composite_bytes = static_cast<double>(composite.sample_count() * sizeof(float));
    work.hash = composite_bytes;
    work.composite = options.compress_composite ? 0 : composite_bytes;
    work.compressed_composite = options.compress_composite ? composite_bytes : 0;
    // Until the snapshots are loaded and the blocks planned, those of the document stand for all.
    work.blocks = document_bytes(document) - composite_bytes;

    const auto& archive = document.archive().snapshots;
    const auto custom = std::ranges::count_if(
        archive, [](const auto& item) { return item.source && !file_snapshot(item); });
    // Custom sources without a layout also supply the state for sizing the header.
    const double snapshot_cost = document_bytes(document) * detail::save_cost::snapshot;
    double snapshots_left = 2.0 * static_cast<double>(custom) * snapshot_cost;
    const auto read_with_progress = [&](double cost, auto read) {
        if (context.cancel_requested())
            throw ProcessCancelled();
        snapshots_left -= cost;
        ExecutionContext loading = context;
        const double before = work.finished;
        loading.progress = [&](double share) {
            share = std::clamp(share, 0.0, 1.0);
            work.finished = before + share * cost;
            work.report(progress, snapshots_left + (1.0 - share) * cost);
        };
        auto result = read(loading);
        work.finished = before + cost;
        work.report(progress, snapshots_left);
        return result;
    };
    // The layout each custom source gave when the header was sized (block_layout). The blocks
    // are planned from it, so the state written must have the same.
    std::map<const ProjectSnapshot*, std::string> layouts;
    const LoadSnapshot load = [&](const ProjectSnapshot& item, BlockSlots& slots) {
        ProjectSnapshot saved;
        if (context.cancel_requested())
            throw ProcessCancelled();
        const bool custom_source = item.source && !file_snapshot(item);
        if (const auto* file = file_snapshot(item)) {
            auto [doc, picture] = (*file)(item.source->steps, context, &slots);
            saved = {item.name, std::move(doc), std::move(picture), item.created, {}, item.variant};
        } else if (custom_source) {
            saved = read_with_progress(snapshot_cost,
                                       [&](const auto& loading) { return item.loaded(loading); });
        } else {
            saved = item;
        }
        if (!saved.document || !saved.composite || saved.name.empty() ||
            !saved.document->archive().snapshots.empty() ||
            saved.document->width() != saved.composite->width() ||
            saved.document->height() != saved.composite->height() ||
            saved.document->channels() != saved.composite->channels()) {
            throw FormatError("invalid project snapshot");
        }
        check_nesting(*saved.document, 1);
        if (custom_source) {
            const auto layout = block_layout(saved);
            const auto [entry, first] = layouts.try_emplace(&item, layout);
            if (!first && entry->second != layout) {
                throw FormatError("the snapshot " + detail::shown(saved.name) +
                                  " gave other images when it was read again");
            }
        }
        return saved;
    };
    for (const auto& [name, value] : options.view) {
        const bool plain = !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '-' || c == '_';
        });
        if (!plain || !((name[0] >= 'a' && name[0] <= 'z') || (name[0] >= 'A' && name[0] <= 'Z'))) {
            throw std::invalid_argument("a view setting has the name " + detail::shown(name) +
                                        ", which is not a plain XML name");
        }
    }
    const std::string hash = composite_hash(composite);
    work.processor += work.hash * detail::save_cost::hash;
    work.hash = 0;
    const std::string created = time_point_text(std::chrono::system_clock::now());
    BlockPlan plan;
    const auto estimate = HeaderText(document, composite, options, plan, true, load)
                              .text(0, 0, 0, hash, created, {}, {})
                              .size();
    const std::uint64_t header_room =
        aligned(detail::xisf_preamble_size + estimate + plan.subblock_text_size) -
        detail::xisf_preamble_size;
    // The header's length is a 32-bit number (9.2).
    if (header_room > std::numeric_limits<std::uint32_t>::max()) {
        throw FormatError("the project's header would be longer than an XISF header can be");
    }
    work.blocks = plan.input_bytes;
    snapshots_left += plan.read_bytes * detail::save_cost::snapshot;
    const bool compare =
        custom || plan.read_bytes > 0 || !document.archive().active_variant.empty();
    plan = {};
    work.report(progress, snapshots_left);

    ProjectSaveResult result;
    writer.pad_to(detail::xisf_preamble_size + header_room);
    // The threads and the cancellation; the progress is reported here.
    ExecutionContext compressing = context;
    compressing.progress = {};
    // A subblock of a block, or a piece of the composite compressed on one stream, written.
    const auto account = [&](std::uint64_t size, std::uint64_t stored, bool composite_stream) {
        const auto bytes = static_cast<double>(size);
        const auto kept = static_cast<double>(stored);
        work.processor += kept * work.checksum;
        if (composite_stream) {
            work.processor += ProjectWork::composite_cost(bytes, kept);
            work.compressed_composite -= bytes;
        } else {
            work.processor += work.block_cost(bytes, kept);
            work.blocks -= bytes;
            work.compressed += bytes;
            work.compressed_stored += kept;
        }
        work.stored = static_cast<double>(writer.position());
        work.on_disk = work.stored - static_cast<double>(writer.pending());
        work.report(progress, snapshots_left);
    };
    const auto compressed = [&](std::uint64_t size, std::uint64_t stored) {
        account(size, stored, false);
    };
    const auto composite_position = writer.position();
    std::string composite_digest;
    if (options.checksums) {
        writer.begin_block();
    }
    if (options.compress_composite) {
        write_compressed_composite(
            composite.samples(), writer, context,
            [&](std::uint64_t size, std::uint64_t stored) { account(size, stored, true); });
        work.compressed_composite = 0;
    } else {
        auto remaining = std::as_bytes(composite.samples());
        while (!remaining.empty()) {
            if (context.cancel_requested())
                throw ProcessCancelled();
            const auto count = std::min(remaining.size(), subblock_size);
            writer.write(remaining.first(count));
            remaining = remaining.subspan(count);
            const auto bytes = static_cast<double>(count);
            work.processor += bytes * (detail::save_cost::copy + work.checksum);
            work.composite -= bytes;
            work.stored = static_cast<double>(writer.position());
            work.on_disk = work.stored - static_cast<double>(writer.pending());
            work.report(progress, snapshots_left);
        }
    }
    const auto composite_size = writer.position() - composite_position;
    if (options.checksums) {
        composite_digest = writer.end_block();
    }
    work.composite = 0;
    const auto& icc = composite.metadata().icc_profile;
    std::uint64_t icc_position = 0;
    std::string icc_digest;
    if (!icc.empty()) {
        writer.pad_to(aligned(writer.position()));
        icc_position = writer.position();
        if (options.checksums) {
            writer.begin_block();
        }
        writer.write(icc);
        if (options.checksums) {
            icc_digest = writer.end_block();
        }
    }
    plan.read = [&](const FileSnapshot& file, const ImageBlock& block, std::size_t channels,
                    EncodedBlock& encoded) {
        const double cost = static_cast<double>(block.data.size) * detail::save_cost::snapshot;
        return read_with_progress(cost, [&](const ExecutionContext& loading) {
            std::lock_guard lock(file.input->mutex);
            return read_block(*file.input, block, file.plan.width, file.plan.height, channels,
                              loading, &encoded);
        });
    };
    plan.skipped = [&](double bytes) {
        // Remove the estimated cost as soon as we know this block already exists.
        work.blocks -= bytes;
        work.report(progress, snapshots_left);
    };
    const auto write = [&](PlannedBlock& block, const Image& image, EncodedBlock* encoded) {
        if (!encoded || encoded->bytes.empty()) {
            write_block(block, image, writer, in_flight, result, compressing, compressed);
            return;
        }
        // Reuse the bytes we just verified. Never reopen the original path for a copy.
        block.position = writer.position();
        block.subblocks = std::move(encoded->subblocks);
        auto remaining = std::span(encoded->bytes);
        for (const auto& [stored, size] : block.subblocks) {
            if (context.cancel_requested())
                throw ProcessCancelled();
            const auto part = remaining.first(detail::to_size(stored));
            writer.write(part);
            remaining = remaining.subspan(part.size());
            result.compressed_layer_bytes += stored;
            result.layer_bytes += size;
            compressed(size, stored);
        }
    };
    plan.write = [&](PlannedBlock& block, const Image& image, EncodedBlock* encoded) {
        writer.pad_to(aligned(writer.position()));
        if (options.checksums) {
            writer.begin_block();
        }
        write(block, image, encoded);
        if (options.checksums) {
            block.digest = writer.end_block();
        }
    };
    if (compare) {
        plan.matches = [&](const PlannedBlock& block, const Image& image) {
            return writer.matches(block, image, context);
        };
    }
    const auto xml = HeaderText(document, composite, options, plan, false, load)
                         .text(composite_position, composite_size, icc_position, hash, created,
                               composite_digest, icc_digest);
    work.blocks = 0;
    result.bytes = writer.position();
    writer.write_header(xml, header_room);
    work.stored = static_cast<double>(result.bytes);
    work.on_disk = work.stored - static_cast<double>(writer.pending());
    writer.close();
    // What is left for the final flush, as far as it is known: the header written again at the
    // start is not counted.
    const double tail = work.stored - work.on_disk;
    progress.report(work.finished + work.writing_done(),
                    tail * detail::save_cost::disk + work.digest_cost());
    writer.flush_to_disk();
    work.finished += work.writing_done() + tail * detail::save_cost::disk;
    work.processor = 0;
    work.on_disk = 0;
    progress.report(work.finished, work.digest_cost());
    return result;
}

// --- Reading ----------------------------------------------------------------------------------

std::optional<detail::ProjectElement> find_project(const detail::XisfHeader& header) {
    return detail::find_project_element(header);
}

// "major.minor" as two numbers.
std::optional<std::pair<std::uint64_t, std::uint64_t>> parse_version(std::string_view text) {
    const auto parts = detail::split(text, '.');
    if (parts.size() != 2) {
        return std::nullopt;
    }
    const auto major = detail::parse_unsigned(parts[0]);
    const auto minor = detail::parse_unsigned(parts[1]);
    if (!major || !minor) {
        return std::nullopt;
    }
    return std::pair{*major, *minor};
}

std::string attribute_or(const XmlElement& element, std::string_view name,
                         std::string_view fallback) {
    const std::string* value = element.attribute(name);
    return value != nullptr ? *value : std::string(fallback);
}

bool boolean_attribute(const XmlElement& element, std::string_view name, bool fallback) {
    const std::string* value = element.attribute(name);
    if (value == nullptr) {
        return fallback;
    }
    if (*value == "true") {
        return true;
    }
    if (*value == "false") {
        return false;
    }
    throw FormatError(detail::describe(element) + " has " + std::string(name) + "=" +
                      detail::shown(*value) + ", which is neither true nor false");
}

template <class Enum>
Enum enum_attribute(const XmlElement& element, std::string_view key, Enum last) {
    const auto number = detail::parse_unsigned(attribute_or(element, key, ""));
    if (!number || *number > static_cast<std::uint64_t>(last)) {
        throw FormatError("invalid project history " + std::string(key));
    }
    return static_cast<Enum>(*number);
}

constexpr auto last_step_kind = StepKind::release_layer;

// Read the original types even if the process is no longer installed. Validation against
// today's declaration happens only when the user asks to reuse the settings.
ParameterValue read_value(const XmlElement& entry) {
    const auto type = attribute_or(entry, "type", "");
    const auto value = attribute_or(entry, "value", "");
    if (type == "text")
        return value;
    if (type == "bool")
        return boolean_attribute(entry, "value", false);
    if (type == "int") {
        if (auto v = detail::parse_integer(value))
            return *v;
    }
    if (type == "real") {
        if (auto v = detail::parse_real(value))
            return *v;
    }
    if (type == "points") {
        std::vector<Point> points;
        if (!value.empty()) {
            for (auto pair : detail::split(value, ';')) {
                if (pair.starts_with(' '))
                    pair.remove_prefix(1);
                const auto xy = detail::split(pair, ',');
                if (xy.size() != 2)
                    throw FormatError("invalid pair in project history");
                auto x = detail::parse_real(xy[0]);
                auto y = detail::parse_real(xy[1]);
                if (!x || !y)
                    throw FormatError("invalid point in project history");
                points.push_back({*x, *y});
            }
        }
        return PointList(std::move(points));
    }
    throw FormatError("invalid project history parameter");
}

std::optional<StepTime> read_time(const XmlElement& entry) {
    if (const auto* ms = entry.attribute("ms")) {
        const auto v = detail::parse_integer(*ms);
        using Ms = std::chrono::milliseconds;
        if (!v || *v < std::chrono::duration_cast<Ms>(StepTime::min().time_since_epoch()).count() ||
            *v > std::chrono::duration_cast<Ms>(StepTime::max().time_since_epoch()).count()) {
            throw FormatError("invalid project history date");
        }
        return StepTime(std::chrono::duration_cast<StepTime::duration>(Ms(*v)));
    }
    return std::nullopt;
}

// The number of the first step in the element whose kind this build does not know.
std::optional<std::uint64_t> unknown_step_kind(const detail::XisfHeader& header,
                                               const XmlElement& element,
                                               const std::string& prefix) {
    for (const auto child : element.children) {
        const auto& entry = header.elements[child];
        if (entry.name != prefix + "Step")
            continue;
        const auto kind = detail::parse_unsigned(attribute_or(entry, "kind", ""));
        if (kind && *kind > static_cast<std::uint64_t>(last_step_kind))
            return kind;
    }
    return std::nullopt;
}

HistoryStep read_step(const detail::XisfHeader& header, const XmlElement& entry,
                      const std::string& prefix) {
    HistoryStep step;
    step.kind = enum_attribute(entry, "kind", last_step_kind);
    step.description = attribute_or(entry, "text", "");
    step.program = attribute_or(entry, "program", "");
    step.comment = attribute_or(entry, "comment", "");
    step.workflow_step = attribute_or(entry, "workflow", "");
    step.recorded = read_time(entry);
    if (const auto* layer = entry.attribute("layer")) {
        const auto id = detail::parse_unsigned(*layer);
        if (!id || !*id)
            throw FormatError("invalid project history layer");
        step.target =
            Target{LayerId{*id},
                   boolean_attribute(entry, "mask", false) ? TargetPart::mask : TargetPart::pixels};
    }
    if (const auto* identifier = entry.attribute("process")) {
        if (entry.attribute("hidden") || entry.attribute("disabled-masks")) {
            auto& switches = step.visibility.emplace();
            const auto read_ids = [&](const char* key, std::vector<LayerId>& ids) {
                const auto* text = entry.attribute(key);
                if (!text)
                    throw FormatError("incomplete project history visibility");
                if (text->empty())
                    return;
                for (auto field : detail::split(*text, ' ')) {
                    const auto id = detail::parse_unsigned(field);
                    if (!id || !*id || *id > largest_layer_id)
                        throw FormatError("invalid project history visibility");
                    ids.push_back(LayerId{*id});
                }
            };
            read_ids("hidden", switches.hidden);
            read_ids("disabled-masks", switches.disabled_masks);
        }
        auto& process = step.process.emplace();
        process.process = *identifier;
        process.label = attribute_or(entry, "label", "");
        process.on_selection = boolean_attribute(entry, "selection", false);
        process.all_layers = boolean_attribute(entry, "all", false);
        process.kept_model = enum_attribute(entry, "model", ModelKept::layer);
        if (entry.attribute("combine")) {
            process.selection_combination =
                enum_attribute(entry, "combine", SelectionCombination::intersect);
        }
        for (auto child : entry.children) {
            const auto& value = header.elements[child];
            if (value.name == prefix + "Value") {
                process.parameters.push_back({attribute_or(value, "id", ""), read_value(value)});
            }
        }
        step.replayable = true;
    }
    return step;
}

class ProjectParser {
  public:
    ProjectParser(const detail::XisfHeader& header, std::string prefix, ProjectReading& reading)
        : header_(header), prefix_(std::move(prefix)), reading_(reading) {}

    // The layers in the element (the project or a group), from the bottom up, the layers of a
    // group before the group's own entry. Stops at the first adjustment layer whose process or
    // parameters this build does not know, with reading_.problem set.
    void layers(const XmlElement& element, LayerId group, std::vector<ReadLayer>& out) {
        for (const std::size_t child : element.children) {
            if (reading_.problem != ProjectProblem::none) {
                return;
            }
            const XmlElement& entry = header_.elements[child];
            if (entry.name == prefix_ + "Group") {
                ReadLayer read = common(entry, group);
                read.contents.kind = LayerKind::group;
                read.mask = find_child(entry, "Mask");
                layers(entry, read.contents.id, out);
                out.push_back(std::move(read));
            } else if (entry.name == prefix_ + "Layer") {
                ReadLayer read = common(entry, group);
                const std::string kind = attribute_or(entry, "kind", "");
                const std::string blend = attribute_or(entry, "blend", "normal");
                const auto mode = find_blend_mode(blend);
                if (!mode) {
                    throw FormatError(detail::describe(entry) + " has the unknown blend mode " +
                                      detail::shown(blend));
                }
                read.contents.blend_mode = *mode;
                read.contents.clipped = boolean_attribute(entry, "clipped", false);
                read.mask = find_child(entry, "Mask");
                if (kind == "pixel") {
                    read.contents.kind = LayerKind::pixel;
                    read.pixels = find_child(entry, "Pixels");
                    if (read.pixels == 0) {
                        throw FormatError("the pixel layer " + detail::shown(read.contents.name) +
                                          " has no pixels");
                    }
                } else if (kind == "adjustment") {
                    read.contents.kind = LayerKind::adjustment;
                    if (!adjustment(entry, read.contents)) {
                        return;
                    }
                } else {
                    throw FormatError(detail::describe(entry) + " has the unknown kind " +
                                      detail::shown(kind));
                }
                out.push_back(std::move(read));
            }
            // Other elements are of a newer minor format version (or a view or selection),
            // and are ignored.
        }
    }

    // The child of the element with the local name; 0 for none.
    [[nodiscard]] std::size_t find_child(const XmlElement& element, std::string_view local) const {
        for (const std::size_t child : element.children) {
            if (header_.elements[child].name == prefix_ + std::string(local)) {
                return child;
            }
        }
        return 0;
    }

  private:
    ReadLayer common(const XmlElement& entry, LayerId group) const {
        ReadLayer read;
        LayerContents& contents = read.contents;
        const auto id = detail::parse_unsigned(attribute_or(entry, "id", ""));
        if (!id || *id == 0) {
            throw FormatError(detail::describe(entry) + " has no valid id");
        }
        contents.id = LayerId{*id};
        contents.name = attribute_or(entry, "name", "");
        contents.parent = group;
        contents.visible = boolean_attribute(entry, "visible", true);
        const std::string opacity = attribute_or(entry, "opacity", "1");
        const auto value = detail::parse_real(opacity);
        if (!value || *value < 0.0 || *value > 1.0) {
            throw FormatError("the layer " + detail::shown(contents.name) + " has the opacity " +
                              detail::shown(opacity) + ", which is not a number from 0 to 1");
        }
        contents.opacity = *value;
        contents.mask_enabled = boolean_attribute(entry, "mask-enabled", true);
        return read;
    }

    // The process and parameters of an adjustment layer; false, with the problem set, where
    // this build does not know them.
    bool adjustment(const XmlElement& entry, LayerContents& contents) {
        const std::string identifier = attribute_or(entry, "process", "");
        const Process* process = find_process(identifier);
        if (process == nullptr) {
            reading_.problem = ProjectProblem::unknown_process;
            reading_.process = identifier;
            return false;
        }
        // A parameter the file does not list takes its stored default where it declares one (what
        // was done before the parameter existed), else the default of this version.
        ParameterSet parameters = process->stored_parameters();
        for (const std::size_t child : entry.children) {
            const XmlElement& parameter = header_.elements[child];
            if (parameter.name != prefix_ + "Parameter") {
                continue;
            }
            const std::string id = attribute_or(parameter, "id", "");
            try {
                parameters.set_from_text(id, attribute_or(parameter, "value", ""));
            } catch (const ParameterError&) {
                reading_.problem = ProjectProblem::unknown_process;
                reading_.process = identifier;
                reading_.parameter = id;
                return false;
            }
        }
        contents.process = process;
        contents.parameters = std::move(parameters);
        return true;
    }

    const detail::XisfHeader& header_;
    std::string prefix_;
    ProjectReading& reading_;
};

ImageBlock checked_image_block(const detail::XisfHeader& header, std::size_t index,
                               std::size_t width, std::size_t height, std::size_t channels) {
    const XmlElement& element = header.elements[index];
    const std::string expected =
        std::to_string(width) + ":" + std::to_string(height) + ":" + std::to_string(channels);
    if (attribute_or(element, "geometry", "") != expected ||
        attribute_or(element, "sampleFormat", "") != "Float32" ||
        attribute_or(element, "byteOrder", "little") != "little") {
        throw FormatError(detail::describe(element) + " is not of Float32 samples in " + expected +
                          " pixels");
    }
    const detail::DataBlock block = detail::check_data_block(header, index);
    const std::uint64_t bytes = std::uint64_t{width} * height * channels * sizeof(float);
    if (block.size != bytes) {
        throw FormatError(detail::describe(element) + " holds " + std::to_string(block.size) +
                          " bytes instead of " + std::to_string(bytes));
    }
    return {block,
            {block.position, block.stored_size, expected, attribute_or(element, "compression", ""),
             attribute_or(element, "subblocks", ""), attribute_or(element, "checksum", "")}};
}

// The samples of a checked project block: Float32 of the geometry, little-endian.
std::shared_ptr<const Image> read_block(ProjectInput& input, const ImageBlock& checked,
                                        std::size_t width, std::size_t height, std::size_t channels,
                                        const ExecutionContext& progress, EncodedBlock* encoded,
                                        ImageMetadata grid) {
    auto& images = input.images;
    const auto& block = checked.data;
    const auto& key = checked.key;
    const bool reusable = checked.reusable();
    if (reusable) {
        if (const auto found = images.find(key); found != images.end()) {
            if (auto shared = found->second.lock(); shared && shared->metadata() == grid) {
                progress.report_progress(1.0);
                return shared;
            }
        }
    }
    // Equal sizes mean stored as it is: the writer never stores a subblock otherwise.
    const auto& compression = block.compression;
    const bool copy = encoded && checked.can_copy_encoded();
    Image image = Image::uninitialized(width, height, channels);
    detail::read_data_block_into(input.file, input.header, block, detail::EqualSubblocks::stored,
                                 progress, std::as_writable_bytes(image.samples()),
                                 copy ? &encoded->bytes : nullptr);
    if (copy)
        encoded->subblocks = compression->subblocks;
    image.metadata() = std::move(grid);
    auto result = std::make_shared<const Image>(std::move(image));
    if (reusable) {
        images.insert_or_assign(key, result);
    }
    return result;
}

struct ReadState {
    Document document;
    std::shared_ptr<const Image> picture;
    bool composite_changed;
};

ReadState read_state(ProjectInput& input, ReadPlan plan, ProjectArchive archive,
                     const HistoryStorage& storage, const std::filesystem::path& path,
                     const ExecutionContext& context, BlockSlots* layout = nullptr) {
    if (context.cancel_requested())
        throw ProcessCancelled();
    std::lock_guard lock(input.mutex);
    const auto& header = input.header;
    bool changed = false;
    const double total = plan.samples;
    double done = 0;
    const auto next_part = [&](double samples) {
        const double begin = done / total;
        done += samples;
        return context.part(begin, std::min(1.0, done / total));
    };
    const auto& root = *plan.element;
    const auto plane = static_cast<double>(plan.width * plan.height);
    const auto image_samples = plane * static_cast<double>(plan.channels);
    auto& layers = plan.layers;
    auto selection = plan.selection;
    DocumentContents contents;
    contents.width = layout ? 1 : plan.width;
    contents.height = layout ? 1 : plan.height;
    contents.channels = plan.channels;
    const auto pixels = [&](std::size_t index, std::size_t channels, bool weights = false,
                            std::size_t grid_index = 0) -> std::shared_ptr<const Image> {
        ImageMetadata grid;
        if (grid_index && !header.elements[grid_index].children.empty()) {
            grid = detail::snapshot_metadata(header, header.elements[grid_index]);
        }
        if (layout) {
            auto slot = std::make_shared<Image>(1, 1, channels);
            slot->metadata() = std::move(grid);
            layout->emplace(slot.get(), BlockSlot{index, weights});
            return slot;
        }
        auto checked = checked_image_block(header, index, plan.width, plan.height, channels);
        return read_block(input, checked, plan.width, plan.height, channels,
                          next_part(plane * static_cast<double>(channels)), nullptr,
                          std::move(grid));
    };
    std::shared_ptr<const Image> picture;
    if (plan.composite) {
        picture = pixels(plan.composite, plan.channels, false, plan.composite_grid);
        const auto& entry = header.elements[plan.composite];
        contents.metadata = detail::snapshot_metadata(header, entry);
        if (const auto profile = plan.profile) {
            const auto hex = attribute_or(header.elements[profile], "hex", "");
            constexpr std::string_view digits = "0123456789abcdef";
            if (hex.size() % 2)
                throw FormatError("invalid snapshot profile");
            for (std::size_t i = 0; i < hex.size(); i += 2) {
                auto a = digits.find(hex[i]), b = digits.find(hex[i + 1]);
                if (a >= 16 || b >= 16)
                    throw FormatError("invalid snapshot profile");
                contents.metadata.icc_profile.push_back(static_cast<std::byte>(16 * a + b));
            }
        }
    } else {
        Image composite = load_image(path, {}, next_part(image_samples));
        changed = composite_hash(composite) != attribute_or(root, "composite-hash", "");
        contents.metadata = std::move(composite.metadata());
        if (plan.source_header) {
            contents.metadata.keywords =
                detail::snapshot_metadata(header, header.elements[plan.source_header]).keywords;
        }
    }
    for (ReadLayer& read : layers) {
        if (read.pixels != 0) {
            read.contents.pixels = pixels(read.pixels, contents.channels, false, read.pixels);
        }
        if (read.mask != 0) {
            read.contents.mask = pixels(read.mask, 1, true);
        }
        contents.layers.push_back(std::move(read.contents));
    }
    if (selection != 0) {
        const XmlElement& element = header.elements[selection];
        contents.selection = pixels(selection, 1, true);
        contents.selection_inverted = boolean_attribute(element, "inverted", false);
        contents.selection_enabled = boolean_attribute(element, "enabled", true);
    }
    const auto active = detail::parse_unsigned(attribute_or(root, "active", ""));
    if (!active) {
        throw FormatError("the project names no active layer");
    }
    contents.active = LayerId{*active};
    contents.mask_selected = boolean_attribute(root, "active-mask", false);
    try {
        auto document = Document::assemble(std::move(contents), storage);
        if (const auto* next = root.attribute("next-layer")) {
            const auto id = detail::parse_unsigned(*next);
            if (!id || !*id || *id - 1 > largest_layer_id)
                throw FormatError("invalid next layer identifier");
            document.reserve_layer_ids_through(LayerId{*id - 1});
        }
        // Older projects only recorded the identifiers of surviving layers and steps.
        for (const auto& step : archive.steps) {
            if (step.target)
                document.reserve_layer_ids_through(step.target->layer);
        }
        document.set_archive(std::move(archive));
        return {std::move(document), std::move(picture), changed};
    } catch (const DocumentError& error) {
        throw FormatError(std::string("the layers of the project cannot be restored: ") +
                          error.what());
    } catch (const ProcessError& error) {
        // ParameterError too.
        throw FormatError(std::string("an adjustment layer of the project cannot be restored: ") +
                          error.what());
    }
}

SnapshotSource::State FileSnapshot::operator()(const std::vector<HistoryStep>& steps,
                                               const ExecutionContext& context,
                                               BlockSlots* layout) const {
    return in_file_context(path, [&] {
        auto state =
            read_state(*input, plan, {steps, {}, workflow}, storage, path, context, layout);
        return SnapshotSource::State{std::make_shared<const Document>(std::move(state.document)),
                                     std::move(state.picture)};
    });
}

ProjectReading parse_project(const std::filesystem::path& path, const HistoryStorage& storage,
                             const ExecutionContext& context, SnapshotLoading mode) {
    auto input = std::make_shared<ProjectInput>(path);
    const auto& header = input->header;
    const auto found = find_project(header);
    if (!found) {
        throw FormatError("the file is not a Starbench project");
    }
    const XmlElement& project = header.elements[found->index];
    ProjectReading reading;
    reading.program = attribute_or(project, "program", "");
    reading.format_version = attribute_or(project, "format", "");
    reading.reader_version = attribute_or(project, "reader", reading.format_version);
    const auto needed = parse_version(reading.reader_version);
    const auto own = parse_version(project_format_version);
    if (!needed) {
        throw FormatError("the project names no readable format version");
    }
    const auto written = parse_version(reading.format_version);
    reading.written_in_newer_format = written && *written > *own;
    if (*needed > *own) {
        reading.problem = ProjectProblem::newer_format;
        return reading;
    }
    ProjectParser parser(header, found->prefix, reading);
    if (const std::size_t view = parser.find_child(project, "View"); view != 0) {
        for (const auto& [name, value] : header.elements[view].attributes) {
            if (name.find(':') == std::string::npos && name != "xmlns") {
                reading.view.emplace_back(name, value);
            }
        }
    }
    const ImageFileInfo info = inspect_image_header(path);
    std::vector<ReadPlan> plans{{&project, 0, info.width, info.height, info.channels, {}}};
    for (auto child : project.children) {
        const auto& entry = header.elements[child];
        if (entry.name != found->prefix + "Snapshot")
            continue;
        const auto index = parser.find_child(entry, "Composite");
        if (!index || attribute_or(entry, "name", "").empty()) {
            throw FormatError("snapshot without a name or composite");
        }
        const auto geometry_text = attribute_or(header.elements[index], "geometry", "");
        const auto shape = detail::split(geometry_text, ':');
        if (shape.size() != 3)
            throw FormatError("invalid snapshot geometry");
        auto dimension = [](std::string_view text) {
            const auto n = detail::parse_unsigned(text);
            if (!n || !*n || *n > std::numeric_limits<std::uint32_t>::max()) {
                throw FormatError("invalid snapshot dimension");
            }
            return static_cast<std::size_t>(*n);
        };
        auto w = dimension(shape[0]), h = dimension(shape[1]), c = dimension(shape[2]);
        if (w > std::numeric_limits<std::size_t>::max() / h / c / sizeof(float)) {
            throw FormatError("invalid snapshot size");
        }
        plans.push_back({&entry, index, w, h, c, {}});
    }
    for (const auto& plan : plans) {
        if (const auto kind = unknown_step_kind(header, *plan.element, found->prefix)) {
            reading.problem = ProjectProblem::newer_format;
            reading.step_kind = kind;
            return reading;
        }
    }
    const std::string active_variant = attribute_or(project, "active-variant", "");
    double total = 0;
    for (auto& plan : plans) {
        parser.layers(*plan.element, LayerId{}, plan.layers);
        if (reading.problem != ProjectProblem::none) {
            const std::string variant = attribute_or(*plan.element, "variant", "");
            // The current layers are the state of the open variant, which the tree cannot miss.
            if (!plan.composite || (!variant.empty() && variant == active_variant))
                return reading;
            reading.left_out.push_back({attribute_or(*plan.element, "name", ""), !variant.empty(),
                                        std::exchange(reading.process, {}),
                                        std::exchange(reading.parameter, {})});
            reading.problem = ProjectProblem::none;
            plan.left_out = true;
            continue;
        }
        plan.source_header = parser.find_child(*plan.element, "SourceHeader");
        plan.selection = parser.find_child(*plan.element, "Selection");
        if (plan.composite) {
            plan.profile = parser.find_child(header.elements[plan.composite], "Profile");
            plan.composite_grid = parser.find_child(header.elements[plan.composite], "Grid");
        }
        const auto plane = static_cast<double>(plan.width * plan.height);
        const auto samples = plane * static_cast<double>(plan.channels);
        plan.samples += samples + (plan.selection ? plane : 0);
        for (const auto& layer : plan.layers) {
            plan.samples += (layer.pixels ? samples : 0) + (layer.mask ? plane : 0);
        }

        if (!plan.composite || mode == SnapshotLoading::immediate)
            total += plan.samples;
    }
    std::vector<ProjectSnapshot> snapshots;
    double done = 0;
    for (auto& plan : plans) {
        const auto& root = *plan.element;
        ProjectArchive archive;
        for (auto child : root.children) {
            const auto& entry = header.elements[child];
            if (entry.name == found->prefix + "Step") {
                archive.steps.push_back(read_step(header, entry, found->prefix));
            } else if (entry.name == found->prefix + "Workflow") {
                archive.workflow = attribute_or(entry, "json", "");
            }
        }
        std::optional<ProjectVariant> variant;
        if (plan.composite && root.attribute("variant")) {
            variant = ProjectVariant{
                attribute_or(root, "variant", ""), attribute_or(root, "parent", ""),
                attribute_or(root, "comment", ""), attribute_or(root, "thumbnail", ""),
                boolean_attribute(root, "primary", false)};
        }
        if (plan.left_out) {
            // Its place in the tree of variants is checked with the others, then given up.
            snapshots.push_back({attribute_or(root, "name", ""), {}, {}, {}, {}, variant});
            continue;
        }
        if (plan.composite && mode == SnapshotLoading::on_demand) {
            auto source = std::make_shared<SnapshotSource>();
            source->steps = std::move(archive.steps);
            source->read =
                FileSnapshot{input, std::move(plan), storage, path, std::move(archive.workflow)};
            snapshots.push_back({attribute_or(root, "name", ""),
                                 {},
                                 {},
                                 read_time(root),
                                 std::move(source),
                                 std::move(variant)});
            continue;
        }
        const double begin = done / total;
        done += plan.samples;
        auto state = read_state(*input, std::move(plan), std::move(archive), storage, path,
                                context.part(begin, std::min(1.0, done / total)));
        if (state.picture) {
            snapshots.push_back({attribute_or(root, "name", ""),
                                 std::make_shared<const Document>(std::move(state.document)),
                                 std::move(state.picture),
                                 read_time(root),
                                 {},
                                 std::move(variant)});
        } else {
            reading.document.emplace(std::move(state.document));
            reading.composite_changed = state.composite_changed;
        }
    }
    if (!snapshots.empty() || project.attribute("active-variant")) {
        auto archive = reading.document->archive();
        archive.snapshots = std::move(snapshots);
        archive.active_variant = active_variant;
        check_variants(archive);
        for (std::size_t index = plans.size(); index-- > 1;) {
            if (plans[index].left_out)
                take_out(archive, index - 1);
        }
        reading.document->set_archive(std::move(archive));
    }
    return reading;
}

} // namespace

ProjectSaveResult save_project(const Document& document, const Image& composite,
                               const std::filesystem::path& path, const ProjectSaveOptions& options,
                               const ExecutionContext& context) {
    detail::check_destination(path);
    ProjectSaveResult result;
    detail::SaveProgress progress(context);
    detail::save_through_temporary_file(
        path,
        [&](const std::filesystem::path& temporary) {
            ProjectWork work;
            result = write_project(document, composite, temporary, options, progress, work);
            if (options.digest) {
                result.digest = detail::written_file_digest(temporary, result.bytes, progress,
                                                            work.finished, 0.0);
            }
            if (options.before_publish)
                options.before_publish(temporary, path);
        },
        options.replace_existing);
    progress.finish();
    return result;
}

bool is_project_file(const std::filesystem::path& path) noexcept {
    try {
        detail::InputFile file(path);
        return find_project(detail::read_xisf_header(file)).has_value();
    } catch (...) {
        return false;
    }
}

ProjectReading read_project(const std::filesystem::path& path, const HistoryStorage& storage,
                            const ExecutionContext& context, SnapshotLoading mode) {
    ProjectReading reading = in_file_context(
        path, [&] { return parse_project(path, storage, context.part(0.0, 0.99), mode); });
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
    return reading;
}

#else

ProjectSaveResult save_project(const Document& /*document*/, const Image& /*composite*/,
                               const std::filesystem::path& path,
                               const ProjectSaveOptions& /*options*/,
                               const ExecutionContext& /*context*/) {
    detail::check_destination(path);
    throw ImageIoError(path, "this build of Starbench has no XISF support, which project files "
                             "need");
}

bool is_project_file(const std::filesystem::path& /*path*/) noexcept { return false; }

ProjectReading read_project(const std::filesystem::path& path, const HistoryStorage& /*storage*/,
                            const ExecutionContext& /*context*/, SnapshotLoading /*mode*/) {
    return in_file_context(path, []() -> ProjectReading {
        throw std::runtime_error("this build of Starbench has no XISF support, which project "
                                 "files need");
    });
}

#endif

std::shared_ptr<const Image>
ProjectSnapshot::load_composite(const ExecutionContext& context) const {
    if (context.cancel_requested())
        throw ProcessCancelled();
#if STARBENCH_WITH_XISF
    if (const auto* file = file_snapshot(*this)) {
        return in_file_context(file->path, [&] {
            std::lock_guard lock(file->input->mutex);
            const auto& plan = file->plan;
            const auto block = checked_image_block(file->input->header, plan.composite, plan.width,
                                                   plan.height, plan.channels);
            ImageMetadata grid;
            if (plan.composite_grid) {
                const auto& header = file->input->header;
                grid = detail::snapshot_metadata(header, header.elements[plan.composite_grid]);
            }
            return read_block(*file->input, block, plan.width, plan.height, plan.channels, context,
                              nullptr, std::move(grid));
        });
    }
#endif
    return loaded(context).composite;
}

} // namespace starbench
