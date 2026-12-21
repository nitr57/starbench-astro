// SPDX-License-Identifier: GPL-3.0-or-later

// Where the histories of documents keep their states: in memory, recomputed on demand, or on
// disk. The history of a document itself (steps, undo, redo) is described in document.h.
//
// Images. A state of a history is its layers, masks, selection and metadata. Everything but the
// images is small and always stays in memory. The images are shared between the states that hold
// them and between copies of a document, and each image that only histories hold moves between
// three tiers on its own:
// 1. Memory. Recent images stay in memory; undo and redo of states made of them are immediate.
// 2. Recomputed. An image that a process step made from an image of the state before it, and
//    whose step is exactly repeatable, is dropped and made again when undo or redo needs it, by
//    running the recorded steps again from the nearest image that is kept.
// 3. Disk. An image that cannot or should not be recomputed is written to the history directory,
//    if one is set, and read back when it is needed.
// A state is as available as the least available of its images (see StateInfo).
//
// Repeatable steps. A step is exactly repeatable when it applied a process of the process list
// (all_processes) whose declaration says it is repeatable (ProcessDeclaration::repeatable) on the
// CPU: CPU results do not depend on the number of threads, so running the step again on the same
// input gives the same samples, bit for bit. A step that ran on a GPU device agrees with the CPU
// only within a tolerance, and a bridge's external program may give another result when it runs
// again, and a step that read other images without settling them
// (ProcessDeclaration::settles_images), or whose settled parameters still read them, needs images
// the history does not hold, and a step given what an earlier run measured
// (ExecutionContext::measured) needs that measurement, which the step does not keep, so the
// images they made are kept or written to disk, never
// recomputed; so are images that came from outside (the
// image a document was made from, pixel layers, masks and selections set from images). Images are
// recomputed exactly as the step computed them: the same input samples, metadata, selection,
// process and parameters.
//
// Devices. Recomputation always runs on the CPU, so the rule is: an image gets a recipe only if
// the CPU computed it. A GPU implementation declared with tolerance 0 gives the CPU's samples
// except for the bits of NaN, which the hash compares, so a step on a device is never recomputed
// either. Rendering the layers (Document::render) records nothing in the history, so adjustment
// layers may be computed on any device, and with a fast variant that may be kept; where the
// layers become pixels (merging and flattening, document.h) those pixels are kept or written to
// disk, except for an adjustment layer flattened on its own, which is computed on the CPU and
// recomputed whenever the CPU gives the picture that the image shows.
//
// Choosing the tier. When the images that only histories hold exceed the memory budget, the
// images used least recently leave memory first. An image with a usable recipe is dropped if
// recomputing it, and every dropped image whose recomputation would pass through it, takes at
// most recompute_limit seconds of measured step time; otherwise it is written to disk. Measured
// step time is the time the step took when it ran, so the kept images act as checkpoints at most
// that far apart. "Cheap" is therefore decided per step, from what it cost, not by the process.
// Without a usable directory, images with a recipe are dropped even beyond the limit (undo then
// recomputes longer), and images without one are dropped for good: undo and redo stop at the
// first state that holds such an image. Images that would be dropped for good leave memory only
// when no other image can, so the image that later states are recomputed from stays as long as
// possible.
//
// Exactness. Undo and redo restore states exactly. Every image that leaves memory gets a 64-bit
// hash of its samples, and an image read back or recomputed must have the same hash. If it does
// not, the undo or redo throws DocumentError and leaves the document exactly as it was, and the
// state counts as unavailable from then on: a state that cannot be restored exactly is never
// shown.
//
// Files. Each process writes into a directory of its own inside the history directory, named
// "starbench-history-<unique part>", next to a lock file of the same name with ".lock" appended
// that the process holds locked while it runs (an exclusive lock on Linux and macOS, a file
// opened without sharing on Windows; the operating system releases it when the process ends in
// any way). A file holds the raw samples of one image and is deleted as soon as no state of any
// document refers to it any more: when its state is dropped from the history (a new step after
// undo, or the disk budget), when the last copy of its document is destroyed, and when the
// storage ends with the process. Directories whose lock nobody holds are left over from a run
// that ended without cleaning up; they are removed when the directory is set (at the latest at
// the next start of a program that uses it). Only files and directories with these names are
// ever removed.
//
// Disk budget. The files of a storage take at most disk_budget bytes, and never so much that
// less than disk_reserve bytes stay free on the disk; where less is free, the files give back
// what is missing before another is written. To make room, the files of images that are in
// memory anyway are deleted first, then the files of the images used least recently; such an
// image is then recomputed if it can be, and otherwise dropped for good, as without a directory.
// A file is written only once the files deleted to make room for it are gone and the free space,
// found out again after that, holds it; room is made in full or not at all, so no file is deleted
// for a file that is not written. A file counts against the budget until it is deleted.
//
// Failures. If the history directory cannot be created or a file cannot be written (the directory
// is not writable, the disk is full), the storage stops using the disk until its settings are set
// again and reports it once as a HistoryEvent; the image stays in memory until it is dropped or
// recomputed as without a directory, so the current image and the history stay intact. What was
// written of the file is deleted, and no state refers to it. An image for which there is no room
// within the budget is dropped or recomputed as without a directory, and the storage says so as a
// HistoryEvent once until a file was written again or the settings were set. A file that cannot be
// deleted keeps counting against the budget; the storage says so once, tries again whenever it
// needs room and when it ends, and the directory, which holds it, stays until then. A file that
// cannot be read back (it is gone, shorter or of another size, or its samples have another hash)
// makes the undo or redo that needs it throw DocumentError, leaving the document exactly as it
// was; if the image can be recomputed, it is recomputed instead.
//
// Work in the background. Moving images out of memory, writing and deleting files happens on a
// thread of the storage, shortly after a step, an undo or a redo was recorded, a document was
// destroyed or the settings changed; the calling thread only notes that there is work. The
// images that only histories hold may therefore exceed the memory budget for as long as that
// thread needs to catch up. An image that something outside the history also holds (a viewer, a
// copy) does not count until it is released; nothing says when that is, so while such images
// would put the history above its budget, the thread looks again every second. Reading an image
// back or recomputing it happens on the thread that undoes or redoes, with the threads of its
// execution context. From the moment an undo, redo or
// move finds that its state can be restored until the state is restored, the images that the
// restore starts from stay in memory and their files stay on disk, so that the state cannot
// become unavailable halfway.
//
// Threads. Every function of HistoryStorage may be called from any thread at any time. Documents
// that share a storage, and copies of one document that share images, may be used on different
// threads at the same time without any lock of the caller: the storage synchronises the tier of
// every image internally, images are immutable, and a thread that holds an image keeps it in
// memory whatever the storage decides (see document.h, "Threads").

#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace starbench {

namespace detail {
class HistoryStore;
struct HistoryAccess;
} // namespace detail

/// Physical memory of the machine in bytes, or 0 if it cannot be found out.
[[nodiscard]] std::size_t physical_memory() noexcept;

/// The memory budget of histories when nothing else is set: a quarter of the physical memory, or
/// 2 GiB if that is unknown.
[[nodiscard]] std::size_t default_history_memory_budget() noexcept;

/// The disk budget of histories when nothing else is set: 16 GiB.
inline constexpr std::size_t default_history_disk_budget = std::size_t{16} << 30U;

/// Free space that the history files always leave on the disk: 1 GiB.
inline constexpr std::size_t disk_reserve = std::size_t{1} << 30U;

/// The longest recomputation of a dropped image when nothing else is set, in seconds of measured
/// step time.
inline constexpr double default_recompute_limit = 0.5;

/// Where a state of a history is kept, from the cheapest to restore to the most expensive.
enum class StateLocation {
    memory,      ///< All its images are in memory: restoring it is immediate.
    disk,        ///< Some images are on disk: restoring it reads them.
    recomputed,  ///< Some images were dropped: restoring it runs recorded steps again.
    unavailable, ///< Some image was dropped for good: undo and redo cannot reach the state.
};

/// What restoring a state costs.
struct StateInfo {
    StateLocation location = StateLocation::memory;
    /// For a recomputed state: the run time, in seconds, that the steps to run again took when
    /// they were recorded. Recomputing takes about as long. 0 otherwise.
    double recompute_seconds = 0.0;
    /// Bytes to read from disk, also for a recomputed state whose recomputation starts from an
    /// image on disk. 0 for a state in memory.
    std::size_t disk_bytes = 0;
};

/// The settings of a history storage.
struct HistorySettings {
    /// Bytes of the images that only histories hold that may stay in memory. Images that a
    /// document's current state, or anything else, also holds are not counted.
    std::size_t memory_budget = default_history_memory_budget();
    /// The directory into which images are written; empty for none. The engine has no default
    /// directory: without one, images that cannot be recomputed are dropped for good.
    std::filesystem::path directory;
    /// Bytes that the files may take in the directory.
    std::size_t disk_budget = default_history_disk_budget;
    /// The longest recomputation of a dropped image, in seconds of measured step time.
    double recompute_limit = default_recompute_limit;

    friend bool operator==(const HistorySettings&, const HistorySettings&) = default;
};

/// What a storage holds.
struct HistoryUsage {
    /// Bytes of images in memory that only histories hold (the figure the memory budget limits).
    std::size_t memory = 0;
    /// Bytes of the files on disk, also of those still to be deleted and the one being written.
    std::size_t disk = 0;
    /// Whether images are written to disk: a directory is set and it could be used so far.
    bool disk_usable = false;
    /// The directory of this process inside the history directory, once it was created; empty
    /// before.
    std::filesystem::path process_directory;
};

/// Something the user should know about the storage, said once.
struct HistoryEvent {
    enum class Kind {
        /// The storage created its directory and writes images there from now on.
        disk_in_use,
        /// The directory cannot be used; the storage works as without one until its settings are
        /// set again.
        disk_unusable,
        /// The storage goes on using the directory, but something did not work there: an image
        /// found no room within the disk budget and the free space the files leave (it is then
        /// dropped or recomputed as without a directory; said again only after an image was
        /// written or the settings were set), or a file could not be deleted (its bytes stay
        /// counted against the disk budget until another attempt deletes it; said once).
        disk_problem,
    };
    Kind kind = Kind::disk_in_use;
    /// For the user, in plain words, with the directory.
    std::string message;
};

/// A storage of histories: the settings and the memory and disk that the histories of all
/// documents using it share. A HistoryStorage is a handle: copies refer to the same storage,
/// which lives as long as a handle, a document or a state refers to it.
class HistoryStorage {
  public:
    /// A new storage of its own with these settings, for documents that are given it (see
    /// Document's constructor), such as in tests.
    explicit HistoryStorage(HistorySettings settings = {});

    /// The storage that documents use unless they are given another: one for the whole process.
    /// It starts with the default settings and no directory.
    [[nodiscard]] static HistoryStorage shared();

    [[nodiscard]] HistorySettings settings() const;

    /// Changes the settings. A smaller memory or disk budget is reached in the background; a new
    /// directory is used for images written from now on (images on disk stay where they are),
    /// and directories left over from crashed runs are removed from it in the background. Setting
    /// the settings also lets a storage that stopped using its directory after a failure try it
    /// again.
    void set_settings(HistorySettings settings);

    /// What the storage holds now. Cheap; never touches the disk.
    [[nodiscard]] HistoryUsage usage() const;

    /// The events since the last call, oldest first.
    [[nodiscard]] std::vector<HistoryEvent> take_events();

    /// Waits until the background work requested so far has been done: images moved out of
    /// memory, files written and deleted. Images held from outside that were released since
    /// count at once, without waiting for the background thread's next look. For tests and
    /// measurements.
    void wait_until_idle() const;

    friend bool operator==(const HistoryStorage& a, const HistoryStorage& b) noexcept {
        return a.store_ == b.store_;
    }

  private:
    friend struct detail::HistoryAccess;
    explicit HistoryStorage(std::shared_ptr<detail::HistoryStore> store) noexcept;

    std::shared_ptr<detail::HistoryStore> store_;
};

} // namespace starbench
