// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/graphics_turn.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace starbench::detail {

namespace {

/// How often a waiting run looks at its cancellation flag.
constexpr std::chrono::milliseconds cancel_poll{50};

struct Entry {
    std::uint64_t ticket = 0;
    ExecutionWait run;
};

/// The runs that hold (the first) or wait for a turn, in the order they asked.
struct Turns {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Entry> queue;
    std::uint64_t tickets = 0;
};

Turns& turns() {
    static Turns shared;
    return shared;
}

/// The run of this thread that holds or waits for a turn: a run that this thread starts
/// meanwhile, from a progress report of it (a Python callback), would wait for itself.
thread_local std::optional<ExecutionWait> run_of_this_thread;

/// The label of a process for a message, or its identifier.
std::string process_name(const std::string& identifier) {
    const Process* process = find_process(identifier);
    return process != nullptr ? process->declaration().label : identifier;
}

/// Takes the entry of the ticket out of the queue; the caller holds the lock.
void leave(Turns& shared, std::uint64_t ticket) {
    const auto found =
        std::find_if(shared.queue.begin(), shared.queue.end(),
                     [ticket](const Entry& entry) { return entry.ticket == ticket; });
    if (found != shared.queue.end()) {
        shared.queue.erase(found);
    }
    shared.changed.notify_all();
}

} // namespace

GraphicsTurn::GraphicsTurn(ExecutionWait run, const ExecutionContext& context) {
    if (run_of_this_thread) {
        // Refused rather than let through: let through, two models would share the card, the
        // very thing the turns prevent, and the new run would pass the runs that wait.
        const ExecutionWait& other = *run_of_this_thread;
        throw ProcessError(
            process_name(run.process) + " cannot start while " + process_name(other.process) +
            (other.target.empty() ? std::string() : " on " + other.target) +
            " runs on the same thread: it would wait for the turn on the graphics card that that "
            "run holds or waits for until this one ends. Start it once that run has ended, not "
            "from its progress report.");
    }
    Turns& shared = turns();
    std::unique_lock lock(shared.mutex);
    ticket_ = ++shared.tickets;
    shared.queue.push_back(Entry{ticket_, run});
    run_of_this_thread = std::move(run);
    try {
        // The run it waits for is the one that holds the turn, which the queue has first; runs
        // are told apart by their tickets, since two may have the same process and image.
        std::optional<std::uint64_t> told;
        while (shared.queue.front().ticket != ticket_) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (const Entry& holder = shared.queue.front(); told != holder.ticket) {
                told = holder.ticket;
                const ExecutionWait run_of_holder = holder.run;
                // Told without the lock: the receiver may take its time.
                lock.unlock();
                context.report_waiting(run_of_holder);
                lock.lock();
                continue;
            }
            shared.changed.wait_for(lock, cancel_poll);
            // The progress so far again, without the lock, as a quiet program's run reports it
            // (Bridge::compute): a caller that looks at its own signals at progress reports
            // (Python's Ctrl-C) can cancel the wait too.
            lock.unlock();
            context.report_progress(0.0);
            lock.lock();
        }
        // Cancelled while the turn came: the run does not start.
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (told) {
            lock.unlock();
            context.report_waiting(std::nullopt);
        }
    } catch (...) {
        // No destructor follows a constructor that throws: the turn is given up here.
        if (!lock.owns_lock()) {
            lock.lock();
        }
        leave(shared, ticket_);
        run_of_this_thread.reset();
        throw;
    }
}

GraphicsTurn::~GraphicsTurn() {
    Turns& shared = turns();
    const std::lock_guard lock(shared.mutex);
    leave(shared, ticket_);
    run_of_this_thread.reset();
}

std::size_t graphics_turns_taken() {
    Turns& shared = turns();
    const std::lock_guard lock(shared.mutex);
    return shared.queue.size();
}

} // namespace starbench::detail
