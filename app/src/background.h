// SPDX-License-Identifier: GPL-3.0-or-later

// Work on threads of a thread pool, with its outcome delivered to the GUI thread.
//
// The work itself runs engine code only and touches no QObject. It reports progress and its
// result through a QPromise, which Qt provides for exactly this; a QFutureWatcher that lives on
// the GUI thread receives them there. If the watcher is destroyed first (its owner was closed),
// nothing is delivered, and the work, which owns its data through shared pointers, simply ends.

#pragma once

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QThreadPool>

#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace starbench::app {

/// Why work did not produce a result.
struct Failure {
    enum class Kind {
        /// The engine reported a problem (a process or file error); the message says which.
        failed,
        /// The work was cancelled.
        cancelled,
        /// A GPU device failed (GpuError); running the work on the CPU is the user's decision.
        gpu_failed,
        /// There was not enough memory.
        out_of_memory,
    };
    Kind kind = Kind::failed;
    /// For the user, in the words of the engine; empty for a cancellation.
    QString message;
};

/// A result or the reason why there is none.
template <typename Result> using Outcome = std::variant<Result, Failure>;

/// The message of Failure::Kind::out_of_memory, in the language of the thread's texts
/// (source_texts.h).
[[nodiscard]] QString out_of_memory_text();

/// The message of the failure in the language of the thread's texts where the program words it
/// (for want of memory), since failure_from words it on the worker's thread; the engine's words
/// otherwise.
[[nodiscard]] QString failure_message(const Failure& failure);

/// The failure that an exception thrown by engine code stands for.
[[nodiscard]] Failure failure_from(const std::exception_ptr& exception);

/// Resolution of the progress values of a future: progress is reported in steps of 1/1000.
inline constexpr int progress_steps = 1000;

/// Runs work(progress) on a thread of pool and calls done(outcome) on the thread of receiver
/// when it has finished, unless receiver has been destroyed by then. progress(fraction) may be
/// called by the work on its own thread with fractions from 0 to 1; each report reaches
/// on_progress(fraction), if given, on the thread of receiver. Exceptions thrown by the work are
/// turned into a Failure with failure_from.
template <typename Result>
void run_in_background(QThreadPool& pool, QObject* receiver,
                       std::function<Result(const std::function<void(double)>& progress)> work,
                       std::function<void(Outcome<Result>)> done,
                       std::function<void(double)> on_progress = {}) {
    auto promise = std::make_shared<QPromise<Outcome<Result>>>();
    auto* watcher = new QFutureWatcher<Outcome<Result>>(receiver);
    QObject::connect(watcher, &QFutureWatcherBase::finished, receiver,
                     [watcher, done = std::move(done)] {
                         // A finished future without a result does not happen: the work below
                         // always adds one. The guard keeps a broken promise from crashing.
                         if (watcher->future().resultCount() > 0) {
                             done(watcher->result());
                         }
                         watcher->deleteLater();
                     });
    if (on_progress) {
        QObject::connect(watcher, &QFutureWatcherBase::progressValueChanged, receiver,
                         [on_progress = std::move(on_progress)](int value) {
                             on_progress(static_cast<double>(value) / progress_steps);
                         });
    }
    promise->setProgressRange(0, progress_steps);
    promise->start();
    watcher->setFuture(promise->future());
    pool.start([promise, work = std::move(work)] {
        const std::function<void(double)> progress = [&promise](double fraction) {
            promise->setProgressValue(static_cast<int>(fraction * progress_steps));
        };
        // Both ways out fill the same outcome, and one statement hands it over. Handing a
        // failure over from inside the handler makes an optimising compiler follow the move of
        // the variant into the alternative that holds no value there, and warn about reading it.
        std::optional<Outcome<Result>> outcome;
        try {
            outcome.emplace(std::in_place_index<0>, work(progress));
        } catch (...) {
            outcome.emplace(std::in_place_index<1>, failure_from(std::current_exception()));
        }
        promise->addResult(std::move(*outcome));
        promise->finish();
    });
}

} // namespace starbench::app
