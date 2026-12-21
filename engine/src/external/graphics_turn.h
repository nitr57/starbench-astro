// SPDX-License-Identifier: GPL-3.0-or-later

// One run at a time of the external tools that use the graphics card.
//
// Two such programs at once share the memory of one graphics card, and the second one often
// fails for want of it. So a bridge whose run uses the graphics card (Bridge::uses_graphics_card)
// takes a turn first: the runs of this program go one at a time, first come, first served,
// whichever thread or window started them. A run that waits says for which run
// (ExecutionContext::waiting) and can be cancelled while it waits. Runs of other programs on the
// same computer, such as a second Starbench or a script, are not held back.

#pragma once

#include <starbench/process.h>

#include <cstdint>
#include <string>

namespace starbench::detail {

/// The turn of one run: waits for it when made, gives it to the next run when destroyed.
class GraphicsTurn {
  public:
    /// Waits until every run that asked before has ended; run names the process and the image
    /// of this run, for the runs that wait after it. Tells context.waiting which run it waits
    /// for, again whenever that changes, and nothing once its turn has come (only if it had to
    /// wait). Throws ProcessCancelled when context's cancellation flag is set while it waits
    /// or when its turn comes, and reports progress 0 while it waits, so that a caller who looks
    /// at its signals at progress reports can cancel. Throws ProcessError on a thread whose run
    /// holds or waits for a turn already (a run started from that run's progress report), which
    /// would wait for itself.
    GraphicsTurn(ExecutionWait run, const ExecutionContext& context);
    GraphicsTurn(const GraphicsTurn&) = delete;
    GraphicsTurn& operator=(const GraphicsTurn&) = delete;
    GraphicsTurn(GraphicsTurn&&) = delete;
    GraphicsTurn& operator=(GraphicsTurn&&) = delete;
    ~GraphicsTurn();

  private:
    std::uint64_t ticket_ = 0;
};

/// For tests: the number of runs that hold or wait for a turn.
[[nodiscard]] std::size_t graphics_turns_taken();

} // namespace starbench::detail
