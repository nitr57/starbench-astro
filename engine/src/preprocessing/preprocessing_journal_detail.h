// SPDX-License-Identifier: GPL-3.0-or-later

// What the run of preprocessing (preprocessing_run.cpp) shares with its journal
// (preprocessing_journal.cpp) and its checks (preprocessing_plan.cpp): the stamp of a file, the
// time of the clock in UTC, names and files of the run's own, the digests of frames' content and
// the lock of an output folder. Internal.

#pragma once

#include <starbench/preprocessing_journal.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::preprocessing::detail {

/// The path absolute where it is not and lexically normal: the form of the journal's paths.
[[nodiscard]] std::filesystem::path journal_normal(const std::filesystem::path& path);

/// The size and time of change of a file that is there (JournalFile without its step), or none.
[[nodiscard]] std::optional<JournalFile> file_stamp(const std::filesystem::path& path);

/// The time now in UTC, "2026-12-15T21:04:11Z".
[[nodiscard]] std::string utc_time_now();

/// The prefix and a random number of 16 hexadecimal digits: the name of a file or folder that the
/// run makes for itself, which no other run takes.
[[nodiscard]] std::string own_name(std::string_view prefix);

/// Writes to a new file. Returns false if the name is taken, even by a symbolic link.
/// Throws std::system_error if it cannot be created or written. A failed write removes it.
[[nodiscard]] bool create_new_file(const std::filesystem::path& file,
                                   std::string_view bytes = "test");

/// Makes a folder of the prefix and a random number (own_name) in the folder, one that was not
/// there; nothing when none can be made.
[[nodiscard]] std::optional<std::filesystem::path>
create_own_folder(const std::filesystem::path& folder, std::string_view prefix);

/// A published output must still be a regular file with its recorded stamp.
[[nodiscard]] bool published_file(const Journal& journal, const std::filesystem::path& file);

/// Only a publication or a file explicitly claimed by Replace establishes ownership.
[[nodiscard]] bool journal_knows(const Journal& journal, const std::filesystem::path& file);

/// Confirm only notes whose final destination matches the stamp of the temporary file.
void confirm_publications(Journal& journal,
                          const std::map<std::filesystem::path, JournalFile>& pending);

/// Create exclusively and keep the same handle for every write, including successive
/// publication notes. Opening an existing file, even through a link, must never succeed.
class NewFile {
  public:
    NewFile() = default;
    NewFile(const NewFile&) = delete;
    NewFile& operator=(const NewFile&) = delete;
    ~NewFile();

    [[nodiscard]] bool create(const std::filesystem::path& path);
    [[nodiscard]] bool is_open() const;
    void write(std::string_view bytes);
    void flush();
    void close();

  private:
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int descriptor_ = -1;
#endif
};

/// Persist directory entries after publishing files on systems with directory fsync.
void sync_directory(const std::filesystem::path& directory);

/// Append a finished temporary file's stamp before rename. The caller serialises writers.
void record_publication(NewFile& log, std::map<std::filesystem::path, JournalFile>& pending,
                        const JournalStep& entry, const std::filesystem::path& folder,
                        const std::filesystem::path& temporary,
                        const std::filesystem::path& destination);
std::filesystem::path publication_log(const std::filesystem::path& folder,
                                      const std::string& generation);

/// The files a step makes, its registration record with them (Step::outputs, Step::record).
[[nodiscard]] std::vector<std::filesystem::path> made_files(const Step& step);

/// For each step of the plan, the steps whose results it reads: those it needs, the makers of the
/// files it reads (raw frames and given masters aside), and for the registration that writes a
/// target's record the target's registrations before it, whose parts the record holds; each
/// before it.
[[nodiscard]] std::vector<std::vector<std::size_t>> plan_sources(const Plan& plan);

/// The digest (SHA-256, hexadecimal) of the content of each of the files, those that can be read;
/// read in parallel by as many threads as buffers fit into the memory budget, at most as many as
/// the computer has. A file's digest is kept for as long as the program runs and the file is not
/// changed (its size, its times of change and its identity on the drive stay).
[[nodiscard]] std::map<std::filesystem::path, std::string>
content_digests(const std::vector<std::filesystem::path>& files, std::size_t memory_budget);

/// The files whose content content_digests has not read, or not since they changed.
[[nodiscard]] std::vector<std::filesystem::path>
unread_contents(const std::vector<std::filesystem::path>& files);

/// The points of a run where a test may stop it as a crash or a power cut would.
enum class RunPoint {
    /// A step's files in its way are removed; the journal does not say so yet.
    cleared,
    /// The journal says the step runs.
    started,
    /// A file of the step is complete under its name; its publication has been recorded.
    published,
    /// The step ended; the journal does not say so yet.
    ended,
    /// The journal says the step ended.
    recorded,
};

/// The form of the problem of the checks and of the refusal of run_plan under Skip where results
/// of the plan exist that no trusted journal knows (ReusePlan::unrecorded): {1} their count, {2}
/// the first.
inline constexpr std::string_view unrecorded_results_form =
    "The output folder holds {1} result(s) of the plan, such as {2}, but no trusted record of the "
    "run that made them: Skip takes results only through that record. Choose Replace for "
    "existing results to make them again, or another output folder.";

/// For tests: called by a run at each point with the index of its step; a test stops the run
/// there by throwing what no part of the run catches (nothing derived from std::exception), so
/// that it cleans up nothing, as a crash would. Empty in the program.
extern std::function<void(RunPoint point, std::size_t step)> run_seam;

/// The lock of an output folder that a run holds: a lock of the operating system on
/// logs/run.lock (made where it is not), which the system frees when the program ends in any
/// way. Held from take until the object goes.
class FolderLock {
  public:
    FolderLock() = default;
    FolderLock(const FolderLock&) = delete;
    FolderLock& operator=(const FolderLock&) = delete;
    ~FolderLock();

    /// Takes the lock of the folder; false where another run holds it. Throws
    /// std::system_error where the file cannot be made or opened.
    [[nodiscard]] bool take(const std::filesystem::path& output_folder);

  private:
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int descriptor_ = -1;
#endif
};

} // namespace starbench::preprocessing::detail
