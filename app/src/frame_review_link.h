// SPDX-License-Identifier: GPL-3.0-or-later

// How Frame Review (frame_review_window.h) is opened on the frames of a list, and how the list
// takes its marks.
//
// Each window of frames (Preprocessing, Calibration, Cosmetic Correction, Debayer, Star
// Alignment, Local Normalisation, Integration, Drizzle Integration) has Review... in the row of
// buttons above its list, which opens the review on the frames of the list, in its order. The
// review's Leave Out in ... gives the list the frames rejected there: a list whose frames have a
// check box unticks them, the others remove them, as one action of the list. Undo Review, beside
// Review..., gives the list back as it was before, as long as the list has not been changed
// otherwise since; it shows only while it can. Both say what they did in the window's message
// line.
//
// The Run page of the Preprocessing window asks for the review on the registered lights of a
// stack while its run waits for the review before integrating: with the rules of the stack, and
// a list that takes only the frames rejected by hand (by_hand), which the stack leaves out; what
// the rules reject the run leaves out by the stack's own rules. A run that stops for the review
// asks for it on the first of its stacks by itself (unasked): a review that shows other frames then
// asks before it replaces them.
//
// The File Browser asks for the review on files without a list (its selection, or the image files
// of the folder shown), which the review adds to its own list. Which of the two kinds of list the
// review shows, and when it asks first, is the review's rule (frame_review_window.h). The main
// window opens the review where it is asked for, through the one relay of the program
// (FrameReviews), so that no window of frames needs to know it.

#pragma once

#include "frame_review_frames.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

class QPushButton;

namespace starbench::app {

class FrameReviewButtons;

/// A set of frames the review is asked to show.
struct FrameReviewRequest {
    QStringList files;
    /// The buttons of the list the review was opened from; null for files without a list (the
    /// File Browser), which go to the review's own list.
    QPointer<FrameReviewButtons> list;
    /// The rules to review with, as their text (rules_text), in place of the review's own, and
    /// whether per filter: those of a stack of a run (they are not kept as the review's own).
    /// None keeps the review's rules.
    std::optional<QString> rules;
    bool per_filter = true;
    /// Nobody pressed Review...: a run stopped for the review. The frames of another list, which
    /// the user may be looking through, are not replaced without a question.
    bool unasked = false;
    /// A preprocessing stack groups by the filters that its measures step used.
    QStringList filters = {};
    /// Stack values are applied only once the review accepts the request.
    std::map<QString, review::FrameNumbers> numbers = {};
    std::map<QString, review::HandMark> marks = {};
    /// Recheck a stack after a pending confirmation and before sending marks back.
    std::function<bool()> still_current = {};
    std::function<void()> accepted = {};
};

/// The relay through which windows ask for the review.
class FrameReviews {
  public:
    using Handler = std::function<void(const FrameReviewRequest& request)>;

    static FrameReviews& instance();

    /// What opens the review (the main window's); none in tests that open no review.
    void set_handler(Handler handler) { handler_ = std::move(handler); }
    /// Asks for the review; false where nothing opens it.
    bool request(const FrameReviewRequest& request) const;

  private:
    Handler handler_;
};

/// Review... and Undo Review of a window of frames.
class FrameReviewButtons : public QWidget {
    Q_OBJECT

  public:
    struct Hooks {
        /// The window as the user knows it ("Integration").
        QString name;
        /// Whether the list unticks frames (its frames have a check box) rather than removing
        /// them.
        bool unticks = false;
        /// Whether the list takes the frames rejected by hand only, as lights left out of a
        /// stack by hand (the Run page of Preprocessing): leave_out is given the frames rejected,
        /// is called also where none is, and says itself what it did.
        bool by_hand = false;
        /// What the request needs besides the frames (the rules, what the review is to know of
        /// them), made just before it goes; none for nothing.
        std::function<void(FrameReviewRequest& request)> prepare;
        /// The frames of the list, in its order.
        std::function<QStringList()> frames;
        /// Unticks or removes the frames of these paths; returns how many it changed.
        std::function<int(const QStringList& rejected)> leave_out;
        /// The list as it is now, to tell whether it changed (paths and ticks).
        std::function<QString()> state;
        /// What gives the list back as it is now.
        std::function<std::function<void()>()> keep;
        /// Shows a message in the window's message line.
        std::function<void(const QString& text)> message;
    };

    FrameReviewButtons(Hooks hooks, QWidget* parent);

    [[nodiscard]] const QString& name() const noexcept { return hooks_.name; }
    [[nodiscard]] bool unticks() const noexcept { return hooks_.unticks; }
    [[nodiscard]] bool by_hand() const noexcept { return hooks_.by_hand; }
    [[nodiscard]] QStringList frames() const { return hooks_.frames(); }

    /// Asks for the review on the frames of the list, as Review... does; unasked where the
    /// program does so by itself (FrameReviewRequest::unasked).
    bool review(bool unasked = false);
    /// Takes the marks of the review: leaves out the frames rejected that are in the list, as one
    /// action that undo() takes back. Returns how many it left out.
    int take_marks(const QStringList& rejected);
    /// Gives the list back as it was before the marks were taken; false if it cannot.
    bool undo();
    [[nodiscard]] bool can_undo() const { return restore_ != nullptr; }
    /// To be called whenever the list changed: Undo Review goes once the list differs from what
    /// the marks left, and Review... follows whether there are frames.
    void list_changed();

    [[nodiscard]] QPushButton* review_button() const noexcept { return review_button_; }
    [[nodiscard]] QPushButton* undo_button() const noexcept { return undo_button_; }

  private:
    Hooks hooks_;
    std::function<void()> restore_;
    QString after_;
    int left_out_ = 0;
    QPushButton* review_button_ = nullptr;
    QPushButton* undo_button_ = nullptr;
};

/// The hooks of the usual lists of frames, held as a vector of frames with a path (and, for a
/// list that unticks, a tick "used"); refill shows the list again after a change.
namespace review_hooks {

template <typename Frame>
[[nodiscard]] std::function<QStringList()> paths_of(const std::vector<Frame>& frames) {
    return [&frames] {
        QStringList paths;
        for (const Frame& frame : frames) {
            paths << frame.path;
        }
        return paths;
    };
}

/// A list whose frames have a check box: the review unticks them.
template <typename Frame>
[[nodiscard]] FrameReviewButtons::Hooks ticking(const QString& name, std::vector<Frame>& frames,
                                                std::function<void()> refill,
                                                std::function<void(const QString&)> message) {
    FrameReviewButtons::Hooks hooks;
    hooks.name = name;
    hooks.unticks = true;
    hooks.frames = paths_of(frames);
    hooks.leave_out = [&frames, refill](const QStringList& rejected) {
        const QSet<QString> leaving(rejected.begin(), rejected.end());
        int changed = 0;
        for (Frame& frame : frames) {
            if (frame.used && leaving.contains(frame.path)) {
                frame.used = false;
                ++changed;
            }
        }
        if (changed > 0) {
            refill();
        }
        return changed;
    };
    hooks.state = [&frames] {
        QString state;
        for (const Frame& frame : frames) {
            state += frame.path + (frame.used ? QStringLiteral("\t1\n") : QStringLiteral("\t0\n"));
        }
        return state;
    };
    hooks.keep = [&frames, refill]() -> std::function<void()> {
        std::map<QString, bool> ticks;
        for (const Frame& frame : frames) {
            ticks[frame.path] = frame.used;
        }
        return [&frames, refill, ticks] {
            for (Frame& frame : frames) {
                if (const auto found = ticks.find(frame.path); found != ticks.end()) {
                    frame.used = found->second;
                }
            }
            refill();
        };
    };
    hooks.message = std::move(message);
    return hooks;
}

/// A list without check boxes: the review removes the frames from it.
template <typename Frame>
[[nodiscard]] FrameReviewButtons::Hooks removing(const QString& name, std::vector<Frame>& frames,
                                                 std::function<void()> refill,
                                                 std::function<void(const QString&)> message) {
    FrameReviewButtons::Hooks hooks;
    hooks.name = name;
    hooks.unticks = false;
    hooks.frames = paths_of(frames);
    hooks.leave_out = [&frames, refill](const QStringList& rejected) {
        const QSet<QString> leaving(rejected.begin(), rejected.end());
        const auto before = frames.size();
        std::erase_if(frames,
                      [&leaving](const Frame& frame) { return leaving.contains(frame.path); });
        const int changed = static_cast<int>(before - frames.size());
        if (changed > 0) {
            refill();
        }
        return changed;
    };
    hooks.state = [&frames] { return paths_of(frames)().join(QLatin1Char('\n')); };
    hooks.keep = [&frames, refill]() -> std::function<void()> {
        return [&frames, refill, kept = frames] {
            // The list as it was, each frame still in it with what it has now.
            std::vector<Frame> restored;
            restored.reserve(kept.size());
            for (const Frame& frame : kept) {
                const auto now = std::find_if(frames.begin(), frames.end(),
                                              [&](const Frame& f) { return f.path == frame.path; });
                restored.push_back(now != frames.end() ? *now : frame);
            }
            frames = std::move(restored);
            refill();
        };
    };
    hooks.message = std::move(message);
    return hooks;
}

} // namespace review_hooks

} // namespace starbench::app
