// SPDX-License-Identifier: GPL-3.0-or-later

// The inside of starbench::HistoryStorage: the records of the images that histories hold, their
// tiers (memory, recomputed, disk), the background thread that moves them, and restoring them.
// See starbench/history.h for the rules.
//
// Locking. Every record's tier (the fields marked "guarded") is changed and read only under the
// store's mutex, and the mutex is never held while an image is hashed, computed, written or read,
// nor while a record or an image is destroyed. The immutable parts of a record (size, recipe) are
// set before the record is published and read without the mutex. The background thread never
// owns a record: it keeps records' identifiers and looks them up again under the mutex after
// working without it, so a record can be destroyed on any thread at any time.
//
// Holds. A restore looks at the records of its chain one after the other and releases the mutex
// in between, and a state has several images that are restored one after the other. So that the
// background thread cannot drop for good an image that the restore of a state needs between the
// check that the state can be restored and the end of its restore, the document holds what the
// restore needs (HistoryStore::hold) before it starts: the images in memory at the start of every
// chain, which then are not free to leave memory, and the files there, which then have a reader.
//
// Foreground first. The background thread's work competes with what the user waits for: hashing
// takes cores and memory bandwidth, and releasing an image of hundreds of megabytes holds the
// address-space lock of the process for tens of milliseconds (on Linux, 26 ms for 311 MB), during
// which no other thread can start, and every parallel loop of the engine starts its threads. A
// conversion for the screen that takes 7 ms alone then takes 100 to 250 ms. So the thread yields:
// it starts no hashing, writing or releasing while a restore runs on another thread, nor within
// foreground_settle of the last restore or use of a state (an undo, redo, move or new step, which
// a render and a conversion for the screen follow at once). It yields only while the history has
// been above its memory budget for less than longest_yield and has grown by at most a quarter of
// the budget since, so that a user who keeps working holds it neither far nor long above its
// budget; beyond that it works as fast as it can until the history is within its budget again.
// It does not yield at all while a thread waits until it is idle. The constants are in
// history_store.cpp.

#pragma once

#include "document/history_files.h"

#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace starbench::detail {

class HistoryStore;
class HistoryImage;

/// How an image that a process step made can be made again: the step's input and how it ran.
struct Recipe {
    /// The image the step acted on (the target's pixels or mask before the step).
    std::shared_ptr<HistoryImage> input;
    /// The selection's image, or null if the step ran without a selection.
    std::shared_ptr<HistoryImage> selection;
    bool selection_inverted = false;
    /// The metadata the process saw with a layer's pixels; null for a mask.
    std::shared_ptr<const ImageMetadata> metadata;
    /// A process of the process list, which lives as long as the program.
    const Process* process = nullptr;
    ParameterSet parameters;
    /// Run time of the step when it was recorded, in seconds.
    double seconds = 0.0;
    /// Whether the process acted on a mask or the selection (ExecutionContext::mask).
    bool mask = false;
};

/// One image that histories hold, shared by every state and every copy of a document that holds
/// it. Created by HistoryStore::add; its tier is managed by the store.
class HistoryImage {
  public:
    HistoryImage(std::shared_ptr<HistoryStore> store, std::uint64_t id, const Image& image,
                 std::optional<Recipe> recipe);
    ~HistoryImage();

    HistoryImage(const HistoryImage&) = delete;
    HistoryImage& operator=(const HistoryImage&) = delete;
    HistoryImage(HistoryImage&&) = delete;
    HistoryImage& operator=(HistoryImage&&) = delete;

    [[nodiscard]] std::uint64_t id() const noexcept { return id_; }
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
    [[nodiscard]] const std::optional<Recipe>& recipe() const noexcept { return recipe_; }

  private:
    friend class HistoryStore;
    friend class HistoryHold;
    /// Tests reach the tier of records through this (tests/document_storage_test.cpp).
    friend struct HistoryTestAccess;

    // Immutable after construction (recipe_ is emptied only by the destructor).
    std::shared_ptr<HistoryStore> store_;
    std::uint64_t id_;
    std::size_t width_;
    std::size_t height_;
    std::size_t channels_;
    std::size_t bytes_;
    std::optional<Recipe> recipe_;
    ImageMetadata grid_;

    // Guarded by the store's mutex.
    /// The image, while the history keeps it in memory.
    std::shared_ptr<const Image> held_;
    /// The image, as long as anyone holds it; restoring it then costs nothing.
    std::weak_ptr<const Image> alive_;
    /// Hash of the samples, once the image left memory or was written.
    std::optional<std::uint64_t> hash_;
    /// The directory of the image's file and the file, while the file holds it.
    std::shared_ptr<ProcessDirectory> file_directory_;
    std::filesystem::path file_;
    /// Neither in memory, on disk nor recomputable: undo and redo cannot reach it.
    bool lost_ = false;
    /// The background thread works on the image without the mutex.
    bool busy_ = false;
    /// Threads reading the file without the mutex; the file is not deleted meanwhile.
    unsigned readers_ = 0;
    /// When the image was last used, in ticks of the store; smaller is older.
    mutable std::uint64_t last_used_ = 0;
};

/// What restoring some records needs, held from the moment the storage found that they can be
/// restored until the restore is done (see HistoryStore::hold): the images in memory that their
/// restores start from, which cannot leave memory while anyone holds them, and the files they read
/// back, which are not deleted while they are counted as read.
class HistoryHold {
  public:
    HistoryHold() = default;
    /// Gives up what it holds. Never throws.
    ~HistoryHold();

    HistoryHold(const HistoryHold&) = delete;
    HistoryHold& operator=(const HistoryHold&) = delete;
    HistoryHold(HistoryHold&&) noexcept = default;
    HistoryHold& operator=(HistoryHold&&) = delete;

  private:
    friend class HistoryStore;

    std::shared_ptr<HistoryStore> store_;
    std::vector<std::shared_ptr<const Image>> images_;
    /// Identifiers of the records whose files count this hold among their readers.
    std::vector<std::uint64_t> files_;
};

/// What a storage does with the disk: find the free space, write a file, delete one. Tests replace
/// them (HistoryTestAccess) with doubles of a disk that is full or of deletions that fail.
struct HistoryFileOperations {
    /// Free bytes on the disk of the directory that the program may use, or nothing if that
    /// cannot be found out.
    std::function<std::optional<std::uint64_t>(const std::filesystem::path& directory)> available;
    /// Writes as write_samples does; throws std::runtime_error with the reason.
    std::function<void(const std::filesystem::path& file, const Image& image)> write;
    /// Deletes as remove_file does: the error, or none if the file is gone.
    std::function<std::error_code(const std::filesystem::path& file)> remove;

    /// The operations on the real disk.
    [[nodiscard]] static std::shared_ptr<const HistoryFileOperations> system();
};

/// The hash with which images are compared after they were read back or recomputed: 64 bits over
/// the size and the bits of every sample, the same with any number of threads. Throws
/// ProcessCancelled if the context is cancelled.
[[nodiscard]] std::uint64_t sample_hash(const Image& image, const ExecutionContext& context = {});

/// The storage behind HistoryStorage.
class HistoryStore : public std::enable_shared_from_this<HistoryStore> {
  public:
    explicit HistoryStore(HistorySettings settings);
    ~HistoryStore();

    HistoryStore(const HistoryStore&) = delete;
    HistoryStore& operator=(const HistoryStore&) = delete;
    HistoryStore(HistoryStore&&) = delete;
    HistoryStore& operator=(HistoryStore&&) = delete;

    /// The storage of the process.
    [[nodiscard]] static const std::shared_ptr<HistoryStore>& shared();

    [[nodiscard]] HistorySettings settings() const;
    void set_settings(HistorySettings settings);
    [[nodiscard]] HistoryUsage usage() const;
    [[nodiscard]] std::vector<HistoryEvent> take_events();
    void wait_until_idle();

    /// A record for an image that enters a history, holding it in memory, with the recipe that
    /// makes it again if there is one.
    [[nodiscard]] std::shared_ptr<HistoryImage> add(std::shared_ptr<const Image> image,
                                                    std::optional<Recipe> recipe);

    /// Marks the records as used now. Never throws.
    void touch(std::span<const HistoryImage* const> records) noexcept;

    /// Asks the background thread to bring the storage within its budgets. Never throws.
    void request_trim() noexcept;

    /// The image of a record: from memory, read from disk, or recomputed from its recipe, on the
    /// calling thread with the context's threads. Afterwards the history holds it in memory
    /// again. Throws DocumentError if the image cannot be restored exactly (then the record is
    /// unavailable from now on), ProcessCancelled, and std::bad_alloc.
    [[nodiscard]] std::shared_ptr<const Image> restore(const std::shared_ptr<HistoryImage>& record,
                                                       const ExecutionContext& context);

    /// Whether every record can be restored. Cheap; never touches the disk.
    [[nodiscard]] bool available(std::span<const HistoryImage* const> records) const;

    /// If every record can be restored, holds what restoring them needs (see HistoryHold), found
    /// under the same lock as the answer, so that the background thread cannot drop for good what
    /// a restore that follows needs; otherwise nothing. Restores of the records then fail only
    /// if a file cannot be read back or an image differs from the one it replaces. Cheap; never
    /// touches the disk. Throws std::bad_alloc, holding nothing.
    [[nodiscard]] std::optional<HistoryHold> hold(std::span<const HistoryImage* const> records);

    /// What restoring the records costs. Cheap; never touches the disk.
    [[nodiscard]] StateInfo info(std::span<const HistoryImage* const> records) const;

    /// Bytes of the records that the history holds in memory, and bytes of those on disk.
    [[nodiscard]] std::size_t memory_of(std::span<const HistoryImage* const> records) const;
    [[nodiscard]] std::size_t disk_of(std::span<const HistoryImage* const> records) const;

  private:
    friend class HistoryImage;
    friend class HistoryHold;
    friend struct HistoryTestAccess;

    /// A file to delete (or none, only a reference to a directory to give up). Its bytes count in
    /// disk_in_use_ until the file is deleted.
    struct Deletion {
        std::filesystem::path file;
        std::shared_ptr<ProcessDirectory> directory;
        std::size_t bytes = 0;
        /// Why the last attempt to delete the file failed.
        std::error_code failure{};
    };

    /// restore without counting the restore as foreground work.
    [[nodiscard]] std::shared_ptr<const Image>
    restore_chain(const std::shared_ptr<HistoryImage>& record, const ExecutionContext& context);

    // All private functions whose names end in _locked require the mutex.
    [[nodiscard]] std::shared_ptr<const Image> present_locked(HistoryImage& record);
    [[nodiscard]] bool is_present_locked(const HistoryImage& record) const;
    [[nodiscard]] bool recipe_usable_locked(const HistoryImage& record) const;
    [[nodiscard]] bool dropped_locked(const HistoryImage& record) const;
    /// Adds what restoring the record needs to the hold; false if it cannot be restored.
    [[nodiscard]] bool hold_locked(const HistoryImage& record, HistoryHold& hold,
                                   std::unordered_set<const HistoryImage*>& seen);
    void mark_lost_locked(HistoryImage& record);
    void delete_file_locked(HistoryImage& record);
    [[nodiscard]] std::size_t memory_in_use_locked() const;
    /// Whether the images that the history holds in memory would exceed its memory budget if
    /// nobody else held any of them.
    [[nodiscard]] bool over_budget_once_released_locked() const;
    /// Bytes of the files that are to be deleted.
    [[nodiscard]] std::size_t queued_bytes_locked() const;
    [[nodiscard]] double chain_seconds_locked(const HistoryImage& record) const;
    [[nodiscard]] bool disk_wanted_locked() const;
    void add_event_locked(HistoryEvent::Kind kind, std::string message);
    void disk_failed_locked(const std::string& problem);
    /// Reports that an image of these bytes found no room for its file, unless that was said
    /// since the last file was written or the settings were set.
    void no_room_locked(std::size_t bytes, std::uint64_t free_bytes);
    /// Drops a reference to a directory; the last one is left to the background thread.
    void release_locked(std::shared_ptr<ProcessDirectory> directory);

    void start_thread_locked();
    /// Waits while foreground work runs or has just run, within the limits given in "Foreground
    /// first" at the top of this file. Called with the lock held, which it releases while it
    /// waits, and only while the history is above its memory budget.
    void yield_to_foreground(std::unique_lock<std::mutex>& lock);
    void run();
    /// One pass of the background work; called with the lock held, releases it for I/O.
    void work(std::unique_lock<std::mutex>& lock);
    void trim_memory(std::unique_lock<std::mutex>& lock);
    /// Deletes the files that are to be deleted; called with the lock held, releases it while it
    /// deletes. A file that cannot be deleted keeps its bytes counted and goes to undeleted_.
    void delete_queued(std::unique_lock<std::mutex>& lock);
    /// Chooses files to delete until bytes more fit within the disk budget and leave the reserve
    /// free on a disk with free_bytes free, and queues them; false if bytes cannot fit, and then,
    /// for bytes above 0, it chooses none. The files are deleted by delete_queued; a file of
    /// bytes may be written only once no file is left to delete.
    bool make_room_locked(std::size_t bytes, std::uint64_t free_bytes);

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    mutable std::condition_variable idle_;
    std::thread thread_;

    // Guarded by mutex_.
    HistorySettings settings_;
    std::unordered_map<std::uint64_t, HistoryImage*> records_;
    std::uint64_t next_id_ = 1;
    /// Number of the next file. Every file written gets a new one, so that a file that is still
    /// to be deleted is never confused with a newer file of the same image.
    std::uint64_t next_file_ = 1;
    std::uint64_t tick_ = 0;
    /// Bytes of the files on disk: those of records, those to be deleted or that could not be
    /// deleted, and the one being written.
    std::size_t disk_in_use_ = 0;
    std::shared_ptr<ProcessDirectory> directory_;
    std::shared_ptr<const HistoryFileOperations> files_ = HistoryFileOperations::system();
    bool disk_failed_ = false;
    std::vector<HistoryEvent> events_;
    std::vector<Deletion> deletions_;
    /// Files that could not be deleted; tried again before a file is written and at the end.
    std::vector<Deletion> undeleted_;
    bool deletion_failure_reported_ = false;
    bool no_room_reported_ = false;
    std::optional<std::filesystem::path> cleanup_;
    bool trim_requested_ = false;
    bool working_ = false;
    bool stop_ = false;
    /// Restores running on any thread.
    unsigned restoring_ = 0;
    /// When the last restore ended or a state was last used.
    std::chrono::steady_clock::time_point last_foreground_{};
    /// Since when the background thread has found the history above its memory budget, and the
    /// memory in use then; reset when it is within the budget or nothing can leave memory.
    std::optional<std::chrono::steady_clock::time_point> over_budget_since_;
    std::size_t over_budget_at_start_ = 0;
    /// Threads in wait_until_idle; the background thread does not yield while there are any.
    unsigned waiting_for_idle_ = 0;
};

} // namespace starbench::detail
