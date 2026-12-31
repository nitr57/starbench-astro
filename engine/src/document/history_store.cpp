// SPDX-License-Identifier: GPL-3.0-or-later

// The storage of histories: the records of images, their tiers, the background thread that
// moves them out of memory, and restoring them. See history_store.h for the locking rules and
// starbench/history.h for what the storage does.

#include "document/history_store.h"

#include "document/document_implementation.h"
#include "process/parallel.h"

#include <starbench/document.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace starbench {

namespace detail {

namespace {

/// Samples per block of the hash; the blocks are hashed in parallel and combined in order.
constexpr std::size_t hash_block = std::size_t{1} << 20U;

constexpr std::uint64_t prime1 = 0x9E3779B185EBCA87ULL;
constexpr std::uint64_t prime2 = 0xC2B2AE3D27D4EB4FULL;
constexpr std::uint64_t prime3 = 0x165667B19E3779F9ULL;

/// Threads the background thread uses for hashing, so that it leaves the others to the work the
/// user waits for.
constexpr unsigned background_threads = 4;

/// How long the background thread waits after a restore or a use of a state before it goes on
/// (see "Foreground first" in history_store.h). An undo of a 26-megapixel image in memory, its
/// render and its conversion for the screen take about 10 ms on the reference system (32 cores);
/// a tenth of a second leaves room for a slower machine. Measured with tests/engine_benchmark.cpp
/// (history), a conversion that the background thread disturbs takes 100 to 250 ms instead.
constexpr std::chrono::milliseconds foreground_settle{100};

/// Longest the background thread yields to the foreground while the history is above its memory
/// budget.
constexpr std::chrono::milliseconds longest_yield{1000};

/// How often the background thread looks whether images that the history holds with someone else
/// were released, while that would put the history above its memory budget. A look counts the
/// bytes of the records under the mutex, a few microseconds for hundreds of records.
constexpr std::chrono::milliseconds shared_recheck{1000};

constexpr std::uint64_t rotate(std::uint64_t value, unsigned bits) {
    return (value << bits) | (value >> (64U - bits));
}

constexpr std::uint64_t avalanche(std::uint64_t value) {
    value ^= value >> 33U;
    value *= 0xFF51AFD7ED558CCDULL;
    value ^= value >> 33U;
    value *= 0xC4CEB9FE1A85EC53ULL;
    value ^= value >> 33U;
    return value;
}

/// Four independent lanes of 64-bit words, so that the multiplications overlap.
std::uint64_t block_hash(const float* samples, std::size_t count, std::uint64_t seed) {
    std::uint64_t lanes[4] = {seed + prime1, seed + prime2, seed ^ prime3, seed - prime1};
    std::size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        for (unsigned lane = 0; lane < 4; ++lane) {
            std::uint64_t word = 0;
            std::memcpy(&word, samples + i + 2U * lane, sizeof(word));
            lanes[lane] = rotate(lanes[lane] + word * prime2, 31U) * prime1;
        }
    }
    std::uint64_t hash =
        rotate(lanes[0], 1U) + rotate(lanes[1], 7U) + rotate(lanes[2], 12U) + rotate(lanes[3], 18U);
    for (; i < count; ++i) {
        std::uint32_t word = 0;
        std::memcpy(&word, samples + i, sizeof(word));
        hash = rotate(hash ^ (word * prime1), 23U) * prime2 + prime3;
    }
    return avalanche(hash ^ count);
}

ExecutionContext background_context() {
    ExecutionContext context;
    context.thread_limit = background_threads;
    return context;
}

/// The path for a message, with the system's separators: on Windows a folder given with '/' and
/// the names appended to it with '\' would show both.
std::string path_text(std::filesystem::path path) {
    const std::u8string text = path.make_preferred().u8string();
    return {text.begin(), text.end()};
}

/// A size for a message, in whole megabytes (at least 1), or gigabytes from 10 GB on.
std::string size_text(std::uint64_t bytes) {
    constexpr std::uint64_t mega = 1'000'000;
    constexpr std::uint64_t giga = 1'000'000'000;
    if (bytes >= 10 * giga) {
        return std::to_string((bytes + giga / 2) / giga) + " GB";
    }
    return std::to_string(std::max<std::uint64_t>(1, (bytes + mega / 2) / mega)) + " MB";
}

/// The context of a recomputation: the caller's threads, cancellation and progress, never a GPU
/// device, since only CPU steps are recomputed.
ExecutionContext cpu_part(const ExecutionContext& context, double begin, double end) {
    ExecutionContext part = context.part(begin, end);
    part.gpu = {};
    return part;
}

} // namespace

std::shared_ptr<const HistoryFileOperations> HistoryFileOperations::system() {
    static const auto operations =
        std::make_shared<const HistoryFileOperations>(HistoryFileOperations{
            .available =
                [](const std::filesystem::path& directory) -> std::optional<std::uint64_t> {
                std::error_code error;
                const std::filesystem::space_info space = std::filesystem::space(directory, error);
                if (error) {
                    return std::nullopt;
                }
                return space.available;
            },
            .write = write_samples,
            .remove = remove_file});
    return operations;
}

std::uint64_t sample_hash(const Image& image, const ExecutionContext& context) {
    const auto samples = image.samples();
    const std::size_t blocks = (samples.size() + hash_block - 1) / hash_block;
    std::vector<std::uint64_t> hashes(blocks);
    if (blocks > 0) {
        parallel_for(blocks, 1, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t block = begin; block < end; ++block) {
                const std::size_t offset = block * hash_block;
                const std::size_t count = std::min(hash_block, samples.size() - offset);
                hashes[block] = block_hash(samples.data() + offset, count, block);
            }
        });
    }
    std::uint64_t hash =
        avalanche(image.width() * prime1 ^ image.height() * prime2 ^ image.channels() * prime3);
    for (const std::uint64_t block : hashes) {
        hash = rotate(hash ^ block, 27U) * prime1 + prime2;
    }
    return avalanche(hash);
}

// --- Records ------------------------------------------------------------------------------------

HistoryImage::HistoryImage(std::shared_ptr<HistoryStore> store, std::uint64_t id,
                           const Image& image, std::optional<Recipe> recipe)
    : store_(std::move(store)), id_(id), width_(image.width()), height_(image.height()),
      channels_(image.channels()), bytes_(image.sample_count() * sizeof(float)),
      recipe_(std::move(recipe)), grid_(image.metadata()) {}

HistoryImage::~HistoryImage() {
    std::shared_ptr<const Image> held;
    {
        const std::lock_guard lock(store_->mutex_);
        store_->records_.erase(id_);
        if (file_directory_) {
            // The bytes stay counted until the file is deleted.
            store_->deletions_.push_back(
                HistoryStore::Deletion{std::move(file_), std::move(file_directory_), bytes_});
            store_->start_thread_locked();
        }
        held = std::move(held_);
    }
    store_->wake_.notify_one();
    held.reset();
    // A long chain of recipes would otherwise be destroyed recursively, one record inside the
    // destructor of the next. A record that only this chain holds gives up its input first,
    // under the mutex, because the background thread may read it until it is destroyed.
    std::shared_ptr<HistoryImage> next = recipe_ ? std::move(recipe_->input) : nullptr;
    while (next && next.use_count() == 1) {
        std::shared_ptr<HistoryImage> after;
        {
            const std::lock_guard lock(store_->mutex_);
            if (next->recipe_) {
                after = std::move(next->recipe_->input);
            }
        }
        next.reset();
        next = std::move(after);
    }
}

HistoryHold::~HistoryHold() {
    if (store_ && !files_.empty()) {
        try {
            const std::lock_guard lock(store_->mutex_);
            for (const std::uint64_t id : files_) {
                const auto found = store_->records_.find(id);
                if (found != store_->records_.end()) {
                    --found->second->readers_;
                }
            }
        } catch (...) {
            // Only locking can fail; the files then keep a reader and stay until their records
            // go, beyond the disk budget if need be.
        }
    }
    // The images are released after the mutex, with the members.
}

// --- The store ----------------------------------------------------------------------------------

HistoryStore::HistoryStore(HistorySettings settings) : settings_(std::move(settings)) {
    if (!settings_.directory.empty()) {
        const std::lock_guard lock(mutex_);
        cleanup_ = settings_.directory;
        start_thread_locked();
    }
}

HistoryStore::~HistoryStore() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
    // No record is left (each holds the store); delete the files the thread did not get to, and
    // try once more those that could not be deleted. The directories go with the last reference
    // to them, and with them whatever image files are still in them.
    for (const std::vector<Deletion>* list : {&deletions_, &undeleted_}) {
        for (const Deletion& deletion : *list) {
            if (!deletion.file.empty()) {
                static_cast<void>(files_->remove(deletion.file));
            }
        }
    }
    deletions_.clear();
    undeleted_.clear();
    directory_.reset();
}

const std::shared_ptr<HistoryStore>& HistoryStore::shared() {
    static const std::shared_ptr<HistoryStore> store =
        std::make_shared<HistoryStore>(HistorySettings{});
    return store;
}

HistorySettings HistoryStore::settings() const {
    const std::lock_guard lock(mutex_);
    return settings_;
}

void HistoryStore::set_settings(HistorySettings settings) {
    {
        const std::lock_guard lock(mutex_);
        const bool new_directory = settings.directory != settings_.directory;
        settings_ = std::move(settings);
        disk_failed_ = false;
        no_room_reported_ = false;
        // Files that could not be deleted are tried again: a smaller budget counts on their room.
        for (Deletion& deletion : undeleted_) {
            deletions_.push_back(std::move(deletion));
        }
        undeleted_.clear();
        if (new_directory) {
            if (directory_) {
                // Images already written stay there; the directory goes with the last of them,
                // on the background thread.
                deletions_.push_back(Deletion{{}, std::move(directory_), 0});
            }
            if (!settings_.directory.empty()) {
                cleanup_ = settings_.directory;
            }
        }
        trim_requested_ = true;
        start_thread_locked();
    }
    wake_.notify_one();
}

HistoryUsage HistoryStore::usage() const {
    const std::lock_guard lock(mutex_);
    HistoryUsage usage;
    usage.memory = memory_in_use_locked();
    usage.disk = disk_in_use_;
    usage.disk_usable = disk_wanted_locked();
    if (directory_) {
        usage.process_directory = directory_->path();
    }
    return usage;
}

std::vector<HistoryEvent> HistoryStore::take_events() {
    const std::lock_guard lock(mutex_);
    return std::exchange(events_, {});
}

void HistoryStore::wait_until_idle() {
    std::unique_lock lock(mutex_);
    // An image held from outside that was released since the last pass may have put the history
    // above its budget; the background thread notices that only at its next look (see
    // shared_recheck), which is not waited for.
    if (memory_in_use_locked() > settings_.memory_budget) {
        trim_requested_ = true;
        start_thread_locked();
    }
    // The background thread finishes its work without yielding to the foreground meanwhile.
    ++waiting_for_idle_;
    wake_.notify_one();
    try {
        idle_.wait(lock, [this] {
            return !thread_.joinable() ||
                   (!working_ && !trim_requested_ && deletions_.empty() && !cleanup_);
        });
    } catch (...) {
        --waiting_for_idle_;
        throw;
    }
    --waiting_for_idle_;
}

std::shared_ptr<HistoryImage> HistoryStore::add(std::shared_ptr<const Image> image,
                                                std::optional<Recipe> recipe) {
    std::uint64_t id = 0;
    {
        const std::lock_guard lock(mutex_);
        id = next_id_++;
    }
    auto record = std::make_shared<HistoryImage>(shared_from_this(), id, *image, std::move(recipe));
    {
        const std::lock_guard lock(mutex_);
        records_.emplace(id, record.get());
        record->alive_ = image;
        record->held_ = std::move(image);
        record->last_used_ = ++tick_;
    }
    return record;
}

void HistoryStore::touch(std::span<const HistoryImage* const> records) noexcept {
    try {
        const std::lock_guard lock(mutex_);
        for (const HistoryImage* record : records) {
            // The caller holds the records; last_used_ is guarded by the mutex.
            record->last_used_ = ++tick_;
        }
        last_foreground_ = std::chrono::steady_clock::now();
    } catch (...) {
        // Only locking can fail; the order of use is a preference, not a rule.
    }
}

void HistoryStore::request_trim() noexcept {
    try {
        {
            const std::lock_guard lock(mutex_);
            trim_requested_ = true;
            start_thread_locked();
        }
        wake_.notify_one();
    } catch (...) {
        // Only locking can fail; the next request trims.
    }
}

void HistoryStore::yield_to_foreground(std::unique_lock<std::mutex>& lock) {
    const std::size_t growth_limit = settings_.memory_budget / 4;
    for (;;) {
        const std::size_t memory = memory_in_use_locked();
        if (stop_ || waiting_for_idle_ > 0 || memory <= settings_.memory_budget) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!over_budget_since_) {
            over_budget_since_ = now;
            over_budget_at_start_ = memory;
        }
        const auto latest = *over_budget_since_ + longest_yield;
        const auto settled = last_foreground_ + foreground_settle;
        if ((restoring_ == 0 && now >= settled) || now >= latest ||
            memory > over_budget_at_start_ + growth_limit) {
            return;
        }
        // The end of a restore, a request to trim (after a step or an undo, which may have added
        // images) and wait_until_idle wake the thread early.
        wake_.wait_until(lock, restoring_ > 0 ? latest : std::min(latest, settled));
    }
}

void HistoryStore::start_thread_locked() {
    if (thread_.joinable() || stop_) {
        return;
    }
    try {
        thread_ = std::thread([this] { run(); });
    } catch (...) {
        // Without a thread nothing moves out of memory; the history keeps more than its budget.
    }
}

// --- Tiers --------------------------------------------------------------------------------------

std::shared_ptr<const Image> HistoryStore::present_locked(HistoryImage& record) {
    if (record.held_) {
        return record.held_;
    }
    if (auto image = record.alive_.lock()) {
        // Someone still holds it: the history takes it back without any work.
        record.held_ = image;
        return image;
    }
    return nullptr;
}

bool HistoryStore::is_present_locked(const HistoryImage& record) const {
    return record.held_ || !record.alive_.expired();
}

bool HistoryStore::recipe_usable_locked(const HistoryImage& record) const {
    if (!record.recipe_ || !record.recipe_->input || record.recipe_->input->lost_) {
        return false;
    }
    return !record.recipe_->selection || !record.recipe_->selection->lost_;
}

bool HistoryStore::dropped_locked(const HistoryImage& record) const {
    return !record.lost_ && !record.file_directory_ && !is_present_locked(record);
}

void HistoryStore::mark_lost_locked(HistoryImage& record) {
    record.lost_ = true;
    // Dropped images whose recipes need a lost image are lost too, down every chain.
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& [id, other] : records_) {
            if (dropped_locked(*other) && !recipe_usable_locked(*other)) {
                other->lost_ = true;
                changed = true;
            }
        }
    }
}

void HistoryStore::delete_file_locked(HistoryImage& record) {
    // The bytes stay counted until the file is deleted.
    deletions_.push_back(
        Deletion{std::move(record.file_), std::move(record.file_directory_), record.bytes_});
    record.file_.clear();
    record.file_directory_.reset();
    if (!is_present_locked(record) && !recipe_usable_locked(record)) {
        mark_lost_locked(record);
    }
}

std::size_t HistoryStore::memory_in_use_locked() const {
    std::size_t bytes = 0;
    for (const auto& [id, record] : records_) {
        if (record->held_ && record->held_.use_count() == 1) {
            bytes += record->bytes_;
        }
    }
    return bytes;
}

bool HistoryStore::over_budget_once_released_locked() const {
    std::size_t bytes = 0;
    for (const auto& [id, record] : records_) {
        if (record->held_) {
            bytes += record->bytes_;
        }
    }
    return bytes > settings_.memory_budget;
}

std::size_t HistoryStore::queued_bytes_locked() const {
    std::size_t bytes = 0;
    for (const Deletion& deletion : deletions_) {
        bytes += deletion.bytes;
    }
    return bytes;
}

double HistoryStore::chain_seconds_locked(const HistoryImage& record) const {
    // Recomputing the record starts at the first image of its input chain that is kept.
    double up = 0.0;
    for (const HistoryImage* step = &record; step != nullptr && step->recipe_;) {
        up += step->recipe_->seconds;
        const HistoryImage* input = step->recipe_->input.get();
        step = input != nullptr && dropped_locked(*input) ? input : nullptr;
    }
    // Dropped images whose recomputation passes through the record take that much longer.
    double down = 0.0;
    for (const auto& [id, other] : records_) {
        if (!dropped_locked(*other)) {
            continue;
        }
        double cost = 0.0;
        for (const HistoryImage* step = other; step != nullptr && step->recipe_;) {
            cost += step->recipe_->seconds;
            const HistoryImage* input = step->recipe_->input.get();
            if (input == &record) {
                down = std::max(down, cost);
                break;
            }
            step = input != nullptr && dropped_locked(*input) ? input : nullptr;
        }
    }
    return up + down;
}

bool HistoryStore::disk_wanted_locked() const {
    return !settings_.directory.empty() && !disk_failed_;
}

void HistoryStore::add_event_locked(HistoryEvent::Kind kind, std::string message) {
    events_.push_back(HistoryEvent{kind, std::move(message)});
}

void HistoryStore::disk_failed_locked(const std::string& problem) {
    if (disk_failed_) {
        return;
    }
    disk_failed_ = true;
    add_event_locked(HistoryEvent::Kind::disk_unusable,
                     problem + " Until the history settings change, older states that cannot be "
                               "recomputed are dropped instead of being written to disk, and undo "
                               "stops before them.");
}

void HistoryStore::no_room_locked(std::size_t bytes, std::uint64_t free_bytes) {
    if (no_room_reported_) {
        return;
    }
    no_room_reported_ = true;
    std::string message = "The history has no room in the folder " +
                          path_text(settings_.directory) + " for an older state of " +
                          size_text(bytes) + ": its files may take " +
                          size_text(settings_.disk_budget) + " and must leave " +
                          size_text(disk_reserve) + " free on the disk";
    if (free_bytes != std::numeric_limits<std::uint64_t>::max()) {
        message += ", which has " + size_text(free_bytes) + " free";
    }
    message += ". Older states that cannot be recomputed are dropped instead of being written "
               "until there is room again.";
    add_event_locked(HistoryEvent::Kind::disk_problem, std::move(message));
}

bool HistoryStore::make_room_locked(std::size_t bytes, std::uint64_t free_bytes) {
    // What the files may take: the budget, and no more than leaves the reserve free, that is the
    // files there are and the free space, less the reserve. When less than the reserve is free,
    // the files give back what is missing. free_bytes counts the files still to be deleted as
    // taken, as disk_in_use_ does. The sum saturates, since free_bytes may be the largest value
    // when the free space is not limited.
    constexpr std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t reachable =
        free_bytes > largest - disk_in_use_ ? largest : disk_in_use_ + free_bytes;
    const std::uint64_t limit = std::min<std::uint64_t>(
        settings_.disk_budget, reachable > disk_reserve ? reachable - disk_reserve : 0U);
    if (bytes > limit) {
        return false;
    }
    // Files to be deleted count as gone: whoever writes deletes them first. Files that could not
    // be deleted still count.
    std::size_t going = queued_bytes_locked();
    if (bytes > 0) {
        // Room for a file is made in full or not at all, so that no file is deleted for a file
        // that is not written after all.
        std::size_t deletable = 0;
        for (const auto& [id, record] : records_) {
            if (record->file_directory_ && record->readers_ == 0 && !record->busy_) {
                deletable += record->bytes_;
            }
        }
        if (disk_in_use_ - going - deletable + bytes > limit) {
            return false;
        }
    }
    while (disk_in_use_ - going + bytes > limit) {
        // Files of images that are in memory anyway go first, since deleting them loses
        // nothing; then the files of the images used least recently.
        HistoryImage* oldest = nullptr;
        bool oldest_present = false;
        for (auto& [id, record] : records_) {
            if (!record->file_directory_ || record->readers_ != 0 || record->busy_) {
                continue;
            }
            const bool present = is_present_locked(*record);
            if (oldest == nullptr || (present && !oldest_present) ||
                (present == oldest_present && record->last_used_ < oldest->last_used_)) {
                oldest = record;
                oldest_present = present;
            }
        }
        if (oldest == nullptr) {
            return false;
        }
        going += oldest->bytes_;
        delete_file_locked(*oldest);
    }
    return true;
}

// --- The background thread ----------------------------------------------------------------------

void HistoryStore::run() {
    std::unique_lock lock(mutex_);
    const auto pending = [this] {
        return stop_ || trim_requested_ || !deletions_.empty() || cleanup_.has_value();
    };
    for (;;) {
        if (over_budget_once_released_locked()) {
            // An image that the history holds with someone else counts once the other releases
            // it, and nothing says when that is: the thread looks again now and then.
            if (!wake_.wait_for(lock, shared_recheck, pending)) {
                if (memory_in_use_locked() <= settings_.memory_budget) {
                    continue;
                }
                trim_requested_ = true;
            }
        } else {
            wake_.wait(lock, pending);
        }
        if (stop_) {
            break;
        }
        working_ = true;
        try {
            work(lock);
        } catch (...) {
            // Only memory can run out here (work holds the mutex wherever it can throw); the
            // next request tries again.
            if (!lock.owns_lock()) {
                lock.lock();
            }
        }
        working_ = false;
        idle_.notify_all();
    }
    working_ = false;
    idle_.notify_all();
}

void HistoryStore::delete_queued(std::unique_lock<std::mutex>& lock) {
    if (deletions_.empty()) {
        return;
    }
    std::vector<Deletion> deletions = std::exchange(deletions_, {});
    const std::shared_ptr<const HistoryFileOperations> files = files_;
    lock.unlock();
    for (Deletion& deletion : deletions) {
        if (!deletion.file.empty()) {
            deletion.failure = files->remove(deletion.file);
        }
    }
    // The files deleted give their bytes back; the others stay, with their directories.
    const auto deleted =
        std::partition(deletions.begin(), deletions.end(),
                       [](const Deletion& deletion) { return !!deletion.failure; });
    std::size_t freed = 0;
    for (auto deletion = deleted; deletion != deletions.end(); ++deletion) {
        freed += deletion->bytes;
    }
    // Releases the directories; the last reference removes a directory and its lock.
    deletions.erase(deleted, deletions.end());
    lock.lock();
    disk_in_use_ -= freed;
    for (Deletion& deletion : deletions) {
        if (!deletion_failure_reported_) {
            deletion_failure_reported_ = true;
            add_event_locked(HistoryEvent::Kind::disk_problem,
                             "The history cannot delete the file " + path_text(deletion.file) +
                                 ": " + deletion.failure.message() +
                                 ". Its space stays counted against the disk budget; the history "
                                 "tries again when it needs room, and when the program ends.");
        }
        deletion.failure.clear();
        undeleted_.push_back(std::move(deletion));
    }
}

void HistoryStore::work(std::unique_lock<std::mutex>& lock) {
    delete_queued(lock);
    if (cleanup_) {
        const std::filesystem::path parent = *std::exchange(cleanup_, std::nullopt);
        lock.unlock();
        remove_leftovers(parent);
        lock.lock();
    }
    if (trim_requested_) {
        trim_requested_ = false;
        // After the disk budget was made smaller, the oldest files go.
        static_cast<void>(make_room_locked(0, std::numeric_limits<std::uint64_t>::max()));
        trim_memory(lock);
    }
}

void HistoryStore::release_locked(std::shared_ptr<ProcessDirectory> directory) {
    // Every other reference is guarded by the mutex, so the count is exact. The last reference
    // removes the directory, which is work for the background thread.
    if (directory && directory.use_count() == 1) {
        deletions_.push_back(Deletion{{}, std::move(directory), 0});
        start_thread_locked();
    }
}

void HistoryStore::trim_memory(std::unique_lock<std::mutex>& lock) {
    const auto find = [this](std::uint64_t id) -> HistoryImage* {
        const auto found = records_.find(id);
        return found != records_.end() ? found->second : nullptr;
    };
    for (;;) {
        if (stop_ || memory_in_use_locked() <= settings_.memory_budget) {
            over_budget_since_.reset();
            return;
        }
        // Hashing, writing and releasing images wait for the foreground; it may have changed what
        // is in memory meanwhile.
        yield_to_foreground(lock);
        if (stop_ || memory_in_use_locked() <= settings_.memory_budget) {
            over_budget_since_.reset();
            return;
        }
        // The image used least recently among those that only histories hold. Images that can
        // leave memory without being lost (recomputed, or written to disk) go before those that
        // cannot, so that, without a usable disk, the image that the recipes of later states
        // start from stays while there are states to recompute.
        const bool disk = disk_wanted_locked();
        HistoryImage* victim = nullptr;
        bool victim_kept = false;
        for (auto& [id, record] : records_) {
            if (!record->held_ || record->busy_ || record->held_.use_count() != 1) {
                continue;
            }
            // The disk keeps an image only if the budget of the files holds it at all.
            const bool kept = (disk && record->bytes_ <= settings_.disk_budget) ||
                              record->file_directory_ || recipe_usable_locked(*record);
            if (victim == nullptr || (kept && !victim_kept) ||
                (kept == victim_kept && record->last_used_ < victim->last_used_)) {
                victim = record;
                victim_kept = kept;
            }
        }
        if (victim == nullptr) {
            // Every image in memory is in use: the history is not behind.
            over_budget_since_.reset();
            return;
        }
        const std::uint64_t id = victim->id_;
        const std::uint64_t used = victim->last_used_;
        const bool usable = recipe_usable_locked(*victim);
        const bool cheap = usable && chain_seconds_locked(*victim) <= settings_.recompute_limit;
        const bool to_disk = !cheap && disk_wanted_locked() && !victim->file_directory_;

        if (to_disk && !directory_) {
            const std::filesystem::path parent = settings_.directory;
            lock.unlock();
            std::shared_ptr<ProcessDirectory> created;
            std::string problem;
            try {
                created = std::make_shared<ProcessDirectory>(parent);
            } catch (const std::exception& error) {
                problem = error.what();
            }
            lock.lock();
            if (settings_.directory != parent || directory_) {
                // The settings changed meanwhile: decide again.
                if (created) {
                    deletions_.push_back(Deletion{{}, std::move(created), 0});
                }
                continue;
            }
            if (created) {
                directory_ = std::move(created);
                add_event_locked(HistoryEvent::Kind::disk_in_use,
                                 "The history writes older states that cannot be recomputed "
                                 "quickly to " +
                                     path_text(directory_->path()) +
                                     " and deletes them when they are no longer needed.");
            } else {
                disk_failed_locked(problem);
            }
            continue;
        }

        if (to_disk) {
            std::shared_ptr<ProcessDirectory> directory = directory_;
            // Files that could not be deleted before are tried again, since their room counts.
            for (Deletion& deletion : undeleted_) {
                deletions_.push_back(std::move(deletion));
            }
            undeleted_.clear();
            bool room = false;
            bool stale = false;
            std::uint64_t free_bytes = 0;
            for (;;) {
                // The files chosen to make room are deleted before the free space is found out
                // and before the file that takes their room is written, so that the write never
                // needs room that a file still takes. Each round that chooses files deletes at
                // least one file of a record, so the rounds end.
                delete_queued(lock);
                const std::shared_ptr<const HistoryFileOperations> files = files_;
                lock.unlock();
                const std::optional<std::uint64_t> available = files->available(directory->path());
                lock.lock();
                victim = find(id);
                // The record went, or the settings changed meanwhile: another folder, or a
                // memory budget that holds the image after all.
                if (victim == nullptr || directory_ != directory ||
                    memory_in_use_locked() <= settings_.memory_budget) {
                    stale = true;
                    break;
                }
                // Free space that cannot be found out does not limit the files; writing then
                // fails if the disk is full.
                free_bytes = available.value_or(std::numeric_limits<std::uint64_t>::max());
                if (!make_room_locked(victim->bytes_, free_bytes)) {
                    break;
                }
                if (queued_bytes_locked() == 0) {
                    room = true;
                    break;
                }
            }
            if (stale) {
                release_locked(std::move(directory));
                continue;
            }
            if (room) {
                // Named before anything is counted, so that a failure to name it leaves nothing
                // behind.
                const std::filesystem::path file = directory->file(next_file_++);
                // The file counts from now on: while it is written, and if the write fails,
                // until what was written of it is deleted.
                const std::size_t bytes = victim->bytes_;
                disk_in_use_ += bytes;
                victim->busy_ = true;
                std::shared_ptr<const Image> image = victim->held_;
                const std::shared_ptr<const HistoryFileOperations> files = files_;
                lock.unlock();
                std::string problem;
                std::uint64_t hash = 0;
                try {
                    files->write(file, *image);
                    hash = sample_hash(*image, background_context());
                } catch (const std::exception& failure) {
                    problem = failure.what();
                }
                image.reset();
                lock.lock();
                victim = find(id);
                if (victim == nullptr || !problem.empty()) {
                    // The record went meanwhile, or the file is incomplete; no record refers to
                    // it, and it is deleted before the next file is written.
                    // A failure in a folder that the settings left meanwhile says nothing about
                    // the folder in use.
                    const bool in_use = directory_ == directory;
                    deletions_.push_back(Deletion{file, std::move(directory), bytes});
                    if (victim != nullptr) {
                        victim->busy_ = false;
                        if (!problem.empty() && in_use) {
                            disk_failed_locked("The history cannot write to the folder " +
                                               path_text(settings_.directory) + ": " + problem +
                                               ".");
                        }
                    }
                    continue;
                }
                victim->busy_ = false;
                victim->file_directory_ = std::move(directory);
                victim->file_ = file;
                victim->hash_ = hash;
                no_room_reported_ = false;
            } else {
                no_room_locked(victim->bytes_, free_bytes);
                release_locked(std::move(directory));
            }
        }

        if (!victim->file_directory_ && usable && !victim->hash_) {
            // Dropped to be recomputed: the hash checks the recomputed samples later.
            victim->busy_ = true;
            std::shared_ptr<const Image> image = victim->held_;
            lock.unlock();
            std::optional<std::uint64_t> hash;
            try {
                hash = sample_hash(*image, background_context());
            } catch (...) {
                // Memory ran out for the threads; the image stays in memory for now.
            }
            image.reset();
            lock.lock();
            victim = find(id);
            if (victim == nullptr) {
                continue;
            }
            victim->busy_ = false;
            if (!hash) {
                return;
            }
            victim->hash_ = hash;
        }

        if (victim->last_used_ != used) {
            // Used meanwhile: it stays in memory, and its file or hash makes it cheap to drop
            // later.
            continue;
        }
        std::shared_ptr<const Image> released = std::move(victim->held_);
        victim->held_.reset();
        if (!victim->file_directory_ && !recipe_usable_locked(*victim)) {
            // Neither on disk nor recomputable: dropped for good, as without a history folder.
            mark_lost_locked(*victim);
        }
        lock.unlock();
        released.reset();
        lock.lock();
    }
}

// --- Restoring ----------------------------------------------------------------------------------

std::shared_ptr<const Image> HistoryStore::restore(const std::shared_ptr<HistoryImage>& record,
                                                   const ExecutionContext& context) {
    // The background thread yields while a restore runs and for a moment afterwards.
    {
        const std::lock_guard lock(mutex_);
        ++restoring_;
    }
    const auto end = [this]() noexcept {
        try {
            const std::lock_guard lock(mutex_);
            --restoring_;
            last_foreground_ = std::chrono::steady_clock::now();
        } catch (...) {
            // Only locking can fail; the background thread then still yields no longer than
            // longest_yield each time the history goes above its budget.
        }
        wake_.notify_one();
    };
    try {
        std::shared_ptr<const Image> image = restore_chain(record, context);
        end();
        return image;
    } catch (...) {
        end();
        throw;
    }
}

std::shared_ptr<const Image>
HistoryStore::restore_chain(const std::shared_ptr<HistoryImage>& record,
                            const ExecutionContext& context) {
    const auto lost_error = [] {
        return DocumentError("The history no longer holds this state: it was dropped to stay "
                             "within the memory budget, and it could neither be recomputed nor "
                             "written to disk.");
    };
    // The chain of records to restore: the record, its input, its input's input and so on, up
    // to the first that is in memory or on disk, which is read first. Progress counts reading
    // that one and each recomputation as one equal part.
    std::vector<std::shared_ptr<HistoryImage>> chain{record};
    std::shared_ptr<const Image> base;
    for (;;) {
        HistoryImage& last = *chain.back();
        std::unique_lock lock(mutex_);
        if (auto image = present_locked(last)) {
            last.last_used_ = ++tick_;
            base = std::move(image);
            break;
        }
        if (last.lost_) {
            throw lost_error();
        }
        if (last.file_directory_) {
            std::shared_ptr<ProcessDirectory> directory = last.file_directory_;
            const std::filesystem::path file = last.file_;
            const std::optional<std::uint64_t> expected = last.hash_;
            ++last.readers_;
            lock.unlock();
            std::optional<Image> read;
            std::string problem;
            try {
                read = read_samples(file, last.width_, last.height_, last.channels_);
                const double share = 1.0 / static_cast<double>(chain.size());
                if (!expected || sample_hash(*read, cpu_part(context, 0.0, share)) != *expected) {
                    read.reset();
                    problem = "its samples differ from those written";
                }
            } catch (const ProcessCancelled&) {
                lock.lock();
                --last.readers_;
                release_locked(std::move(directory));
                throw;
            } catch (const std::bad_alloc&) {
                lock.lock();
                --last.readers_;
                release_locked(std::move(directory));
                throw;
            } catch (const std::exception& error) {
                // Samples that were not compared with those written are not taken.
                read.reset();
                problem = error.what();
            }
            lock.lock();
            --last.readers_;
            release_locked(std::move(directory));
            if (read) {
                auto image = present_locked(last);
                if (!image) {
                    read->metadata() = last.grid_;
                    image = std::make_shared<const Image>(std::move(*read));
                    last.held_ = image;
                    last.alive_ = image;
                }
                last.last_used_ = ++tick_;
                base = std::move(image);
                break;
            }
            // The file is of no use any more. The image is recomputed if it can be.
            if (last.file_directory_) {
                delete_file_locked(last);
                start_thread_locked();
                wake_.notify_one();
            }
            if (!recipe_usable_locked(last)) {
                mark_lost_locked(last);
                throw DocumentError(
                    "The state cannot be read back from the history folder: " + problem + ".");
            }
        }
        if (!recipe_usable_locked(last)) {
            mark_lost_locked(last);
            throw lost_error();
        }
        chain.push_back(last.recipe_->input);
    }

    // Recompute forward from the base, each image from the one before it.
    const auto count = static_cast<double>(chain.size());
    for (std::size_t i = chain.size() - 1; i-- > 0;) {
        HistoryImage& target = *chain[i];
        const Recipe& recipe = *target.recipe_;
        const double done = static_cast<double>(chain.size() - 1 - i) / count;
        const double next = static_cast<double>(chain.size() - i) / count;
        {
            const std::lock_guard lock(mutex_);
            if (auto image = present_locked(target)) {
                // Another thread restored it meanwhile.
                target.last_used_ = ++tick_;
                base = std::move(image);
                continue;
            }
        }
        std::shared_ptr<const Image> selection;
        if (recipe.selection) {
            ExecutionContext quiet = context;
            quiet.progress = {};
            selection = restore(recipe.selection, quiet);
        }
        ExecutionContext part = cpu_part(context, done, next);
        part.mask = recipe.mask;
        Image result =
            compute_step(*base, recipe.metadata.get(), selection.get(), recipe.selection_inverted,
                         *recipe.process, recipe.parameters, part.part(0.0, 0.9));
        result.metadata() = target.grid_;
        const std::uint64_t hash = sample_hash(result, part.part(0.9, 1.0));
        const std::lock_guard lock(mutex_);
        if (!target.hash_ || *target.hash_ != hash) {
            mark_lost_locked(target);
            throw DocumentError("Recomputing the state gave other samples than it had, so it is "
                                "not shown; the history cannot restore it exactly any more.");
        }
        auto image = present_locked(target);
        if (!image) {
            image = std::make_shared<const Image>(std::move(result));
            target.held_ = image;
            target.alive_ = image;
        }
        target.last_used_ = ++tick_;
        base = std::move(image);
    }
    return base;
}

// --- Queries ------------------------------------------------------------------------------------

bool HistoryStore::available(std::span<const HistoryImage* const> records) const {
    const std::lock_guard lock(mutex_);
    return std::all_of(records.begin(), records.end(), [this](const HistoryImage* record) {
        return is_present_locked(*record) || !record->lost_;
    });
}

std::optional<HistoryHold> HistoryStore::hold(std::span<const HistoryImage* const> records) {
    // Declared before the lock: when nothing is held after all, or memory runs out, the hold
    // gives back what it counted after the mutex was released.
    HistoryHold hold;
    hold.store_ = shared_from_this();
    {
        const std::lock_guard lock(mutex_);
        std::unordered_set<const HistoryImage*> seen;
        for (const HistoryImage* record : records) {
            if (!hold_locked(*record, hold, seen)) {
                return std::nullopt;
            }
        }
    }
    return std::optional<HistoryHold>(std::move(hold));
}

bool HistoryStore::hold_locked(const HistoryImage& record, HistoryHold& hold,
                               std::unordered_set<const HistoryImage*>& seen) {
    // The chain that restore_chain walks: the record, its input, its input's input and so on, up
    // to the first that is in memory or on disk, and the selections of the recipes on the way,
    // which the recomputation restores. A record reached before was held then, with all it
    // needs: a selection made from the image it is applied to shares that image's chain.
    for (const HistoryImage* step = &record;;) {
        if (!seen.insert(step).second) {
            return true;
        }
        if (auto image = step->held_ ? step->held_ : step->alive_.lock()) {
            hold.images_.push_back(std::move(image));
            return true;
        }
        if (step->lost_) {
            return false;
        }
        if (step->file_directory_) {
            hold.files_.push_back(step->id_);
            ++records_.at(step->id_)->readers_;
            return true;
        }
        if (!recipe_usable_locked(*step) ||
            (step->recipe_->selection && !hold_locked(*step->recipe_->selection, hold, seen))) {
            return false;
        }
        step = step->recipe_->input.get();
    }
}

StateInfo HistoryStore::info(std::span<const HistoryImage* const> records) const {
    const std::lock_guard lock(mutex_);
    StateInfo info;
    std::unordered_set<const HistoryImage*> counted;
    const auto worse = [&](StateLocation location) {
        info.location = std::max(info.location, location);
    };
    const auto read = [&](const HistoryImage* image) {
        if (image != nullptr && !is_present_locked(*image) && image->file_directory_ &&
            counted.insert(image).second) {
            info.disk_bytes += image->bytes_;
        }
    };
    for (const HistoryImage* record : records) {
        if (is_present_locked(*record)) {
            continue;
        }
        if (record->lost_) {
            return StateInfo{StateLocation::unavailable, 0.0, 0};
        }
        if (record->file_directory_) {
            worse(StateLocation::disk);
            read(record);
            continue;
        }
        worse(StateLocation::recomputed);
        const HistoryImage* step = record;
        while (step != nullptr && dropped_locked(*step)) {
            if (!step->recipe_) {
                return StateInfo{StateLocation::unavailable, 0.0, 0};
            }
            if (counted.insert(step).second) {
                info.recompute_seconds += step->recipe_->seconds;
            }
            read(step->recipe_->selection.get());
            step = step->recipe_->input.get();
        }
        if (step != nullptr && step->lost_ && !is_present_locked(*step)) {
            return StateInfo{StateLocation::unavailable, 0.0, 0};
        }
        read(step);
    }
    return info;
}

std::size_t HistoryStore::memory_of(std::span<const HistoryImage* const> records) const {
    const std::lock_guard lock(mutex_);
    std::size_t bytes = 0;
    for (const HistoryImage* record : records) {
        if (record->held_) {
            bytes += record->bytes_;
        }
    }
    return bytes;
}

std::size_t HistoryStore::disk_of(std::span<const HistoryImage* const> records) const {
    const std::lock_guard lock(mutex_);
    std::size_t bytes = 0;
    for (const HistoryImage* record : records) {
        if (record->file_directory_) {
            bytes += record->bytes_;
        }
    }
    return bytes;
}

} // namespace detail

// --- HistoryStorage -----------------------------------------------------------------------------

HistoryStorage::HistoryStorage(HistorySettings settings)
    : store_(std::make_shared<detail::HistoryStore>(std::move(settings))) {}

HistoryStorage::HistoryStorage(std::shared_ptr<detail::HistoryStore> store) noexcept
    : store_(std::move(store)) {}

HistoryStorage HistoryStorage::shared() { return HistoryStorage(detail::HistoryStore::shared()); }

HistorySettings HistoryStorage::settings() const { return store_->settings(); }

void HistoryStorage::set_settings(HistorySettings settings) {
    store_->set_settings(std::move(settings));
}

HistoryUsage HistoryStorage::usage() const { return store_->usage(); }

std::vector<HistoryEvent> HistoryStorage::take_events() { return store_->take_events(); }

void HistoryStorage::wait_until_idle() const { store_->wait_until_idle(); }

} // namespace starbench
