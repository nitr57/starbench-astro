// SPDX-License-Identifier: GPL-3.0-or-later

// Starbench project files: a document with its layers, masks, adjustment layers and selection,
// kept as one monolithic XISF file (extension .xisf). Its core Image element holds the Float32
// composite. Compatible readers can open it independently of the Starbench project element.
// A compressed composite requires support for zstd+sh. See docs/formats/project.md.
//
// Saving in another program can discard the layers. If the program preserves the project
// element, the stored hash lets Starbench detect changes to the composite on reopening
// (ProjectReading::composite_changed).
//
// Earlier steps are separate from live undo. Snapshots carry their own layers and archive.

#pragma once

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/publication.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

/// The XML namespace of a project's own elements.
inline constexpr std::string_view project_namespace = "urn:x-starbench:project";

/// The newest version of the project format this build writes and reads, "major.minor":
/// save_project writes 1.2 for a project with an active variant and 1.1 for one without. A file
/// also names the oldest format version that renders it correctly (its reader version); a reader
/// whose format version is at least that ignores the elements and attributes it does not know.
inline constexpr std::string_view project_format_version = "1.2";

/// Settings of the view of an image that a project keeps, as names and values the program
/// chooses (the display stretch, for one); the engine writes and reads them as they are. Names
/// are XML names without a colon.
using ProjectViewSettings = std::vector<std::pair<std::string, std::string>>;

enum class SnapshotLoading { immediate, on_demand };

/// Where a snapshot's state is read from when it is needed, in place of keeping it: a snapshot
/// still in its project's file, or a source of the program's own. read must give the same state
/// on every read. save_project reads a source of the program's own twice, once to size the
/// header and once to write the blocks, and refuses one whose images differ the second time
/// (ImageIoError).
struct SnapshotSource {
    std::vector<HistoryStep> steps;
    using State = std::pair<std::shared_ptr<const Document>, std::shared_ptr<const Image>>;
    std::function<State(const std::vector<HistoryStep>&, const ExecutionContext&)> read;
};

/// A named branch is stored with its editable tip. The root has an empty parent.
struct ProjectVariant {
    std::string id;
    std::string parent;
    std::string comment;
    std::string thumbnail;
    bool primary = false;
    bool operator==(const ProjectVariant&) const = default;
};

struct ProjectSnapshot {
    std::string name;
    std::shared_ptr<const Document> document;
    std::shared_ptr<const Image> composite;
    std::optional<StepTime> created = std::nullopt;
    /// In on-demand mode the source replaces document and composite until loaded().
    std::shared_ptr<const SnapshotSource> source = {};
    std::optional<ProjectVariant> variant = {};

    /// Read an independent state without retaining its pixels in the archive. May throw
    /// ImageIoError or ProcessCancelled. Names and times include edits made since opening.
    /// A snapshot in its project's file is read with that file held, and the context's progress
    /// is reported meanwhile: the progress callback must not load a snapshot of the same opened
    /// project (loaded, load_composite), which would wait for itself.
    [[nodiscard]] ProjectSnapshot loaded(const ExecutionContext& context = {}) const {
        if (!source)
            return *this;
        auto [doc, picture] = source->read(source->steps, context);
        return {name, std::move(doc), std::move(picture), created, {}, variant};
    }

    /// Reads just the composite of an on-demand project snapshot for display. Its progress
    /// callback must not load a snapshot of the same opened project either (loaded).
    [[nodiscard]] std::shared_ptr<const Image>
    load_composite(const ExecutionContext& context = {}) const;

    [[nodiscard]] bool same_state(const ProjectSnapshot& other) const noexcept {
        return source == other.source && document == other.document;
    }
};

/// Number of steps at the snapshot, including archived steps. Empty for another branch.
[[nodiscard]] std::optional<std::size_t> snapshot_position(const Document& document,
                                                           const ProjectSnapshot& snapshot);

struct ProjectArchive {
    std::vector<HistoryStep> steps;
    std::vector<ProjectSnapshot> snapshots;
    /// The application's self-contained workflow, opaque to the engine.
    std::string workflow;
    /// Empty for a document without variants.
    std::string active_variant = {};
};

struct ProjectSaveOptions {
    /// The settings of the view, written as they are.
    ProjectViewSettings view;
    /// Most bytes the compression of the layers, masks and selection holds at once (the blocks
    /// are compressed by several threads, in pieces of 16 MiB; at least one piece is held).
    std::size_t memory_limit = std::size_t{256} << 20U;
    /// Whether a file at the path is replaced (as SaveOptions::replace_existing).
    bool replace_existing = true;
    /// Whether the SHA-256 digest of the written file (as preprocessing::frame_digest gives it)
    /// is taken before before_publish is called (ProjectSaveResult::digest); its reading has
    /// its share of the progress.
    bool digest = false;
    /// Called on the closed temporary file. Throw to keep the destination unchanged.
    BeforePublish before_publish = {};
    /// Compress the visible image too. Layers and masks are always compressed.
    bool compress_composite = false;
    /// Whether every data block (the composite, the ICC profile, the layers, masks and selections,
    /// those of the snapshots too) carries a SHA-256 checksum of the bytes as stored (XISF 1.0,
    /// 10.5), which reading verifies.
    bool checksums = false;
};

/// What save_project wrote.
struct ProjectSaveResult {
    /// The size of the file in bytes.
    std::uint64_t bytes = 0;
    /// The bytes of the pixel layers, masks and selection before and after compression.
    std::uint64_t layer_bytes = 0;
    std::uint64_t compressed_layer_bytes = 0;
    /// The digest of the file (ProjectSaveOptions::digest); empty if not asked for or where the
    /// written file could not be read back.
    std::optional<std::string> digest;
};

/// Writes the document as a project file: composite is its flattened image (Document::
/// flattened_image, with the document's metadata and the display function to keep), written
/// as the file's image, optionally compressed, in 32-bit floating point with its FITS keywords,
/// ICC profile and display function. The pixel layers, masks and selection follow (zstd with byte
/// shuffling), each sample bit for bit, values outside 0 to 1 and NaN included. The file is
/// written under a temporary name beside path, flushed to the disk and then renamed, so that a
/// failed save leaves an existing file as it was. Throws ImageIoError, also for a composite of
/// another size than the document. Progress counts the original bytes of the composite and
/// layer blocks. It reaches 1 only once the temporary file has taken its final name. Snapshots
/// still in their project's file are read with that file held while the progress is reported:
/// the context's progress callback must not load a snapshot of the same opened project
/// (ProjectSnapshot::loaded, ProjectSnapshot::load_composite), which would wait for itself.
ProjectSaveResult save_project(const Document& document, const Image& composite,
                               const std::filesystem::path& path,
                               const ProjectSaveOptions& options = {},
                               const ExecutionContext& context = {});

/// Whether a file is a Starbench project: an XISF file whose header holds the project element.
/// Reads the header only. False for a file of another format, or one that cannot be read.
[[nodiscard]] bool is_project_file(const std::filesystem::path& path) noexcept;

/// Why the layers of a project file were not read.
enum class ProjectProblem {
    none,
    /// The file needs a newer format version than this build's (ProjectReading::reader_version),
    /// or holds a step of a kind this build does not know (ProjectReading::step_kind).
    newer_format,
    /// An adjustment layer of the current layers or of the open variant names a process this
    /// build does not have, or a parameter it does not know or a value it refuses
    /// (ProjectReading::process, ProjectReading::parameter): leaving the layer out would change
    /// the picture.
    unknown_process,
};

/// A snapshot or variant that read_project left out: one of its adjustment layers names a
/// process this build does not have, or a parameter it does not know or a value it refuses.
struct LeftOutSnapshot {
    std::string name;
    /// Whether it is a variant; otherwise it is a snapshot.
    bool variant = false;
    /// The process and parameter, as ProjectReading::process and ProjectReading::parameter.
    std::string process;
    std::string parameter;
};

/// What read_project found.
struct ProjectReading {
    /// The document with its layers, as saved; empty with a problem, when the file opens as its
    /// composite (load_image) instead.
    std::optional<Document> document;
    ProjectProblem problem = ProjectProblem::none;
    /// For unknown_process: the identifier of the process, and of the parameter where the
    /// process is known but a parameter is not, or its value is refused.
    std::string process;
    std::string parameter;
    /// For newer_format: the number of the unknown kind of step, where that is the reason.
    std::optional<std::uint64_t> step_kind;
    /// The snapshots and variants that are in the file but not in the document, in the order of
    /// the file. The variants that remain are joined as if those left out had been deleted.
    std::vector<LeftOutSnapshot> left_out;
    /// Whether the file's image is not the composite the project wrote: another program changed
    /// the picture and kept the project element. The layers are as saved; the changed picture
    /// is what load_image reads.
    bool composite_changed = false;
    /// The program that wrote the file, its format version and the oldest format version that
    /// renders it correctly.
    std::string program;
    std::string format_version;
    std::string reader_version;
    /// Whether the format version of the file is newer than this build's, also where the layers
    /// were read: what this build does not know of the file was then passed over.
    bool written_in_newer_format = false;
    ProjectViewSettings view;

    /// Whether the document lacks, or may lack, something the file holds, so that saving it over
    /// the file loses that: tell the user on opening, and ask before saving over the file.
    [[nodiscard]] bool incomplete() const noexcept {
        return !document || written_in_newer_format || !left_out.empty();
    }
};

/// Reads a project file. The document takes the metadata of the file's image (keywords, ICC
/// profile, display function), so that keywords another program edited in place are kept, and
/// its history is kept in storage. Throws ImageIoError for a file that is no project, damaged or
/// truncated, or whose layers break the rules of the document model, and where memory ran out, then
/// with the std::bad_alloc nested in it (std::rethrow_if_nested). Reports the share of the
/// composite and layer samples read through the context's progress, and stops at its
/// cancellation flag. In on-demand mode the archive keeps the original file open, and
/// decoding errors and wrong checksums of snapshot pixels are reported on use or save.
[[nodiscard]] ProjectReading read_project(const std::filesystem::path& path,
                                          const HistoryStorage& storage = HistoryStorage::shared(),
                                          const ExecutionContext& context = {},
                                          SnapshotLoading snapshots = SnapshotLoading::immediate);

} // namespace starbench
