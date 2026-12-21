// SPDX-License-Identifier: GPL-3.0-or-later

// Mask images: a selection as a grey image of its own (starbench/mask_image.h), opened as an
// ordinary image window, unsaved, so that every process works on it (a blur, Curves, Pixel Math,
// the brush) before it is attached again: dragged by its name tab onto a layer of the layers
// panel it becomes that layer's mask (Mask from Another Image), with Shift onto an image window
// that image's selection (Selection from Image; image_drops.h).
//
// Two ways make one, neither of which changes the image it is made from or adds a step to it:
// - the window of a process that makes a selection (Select Stars, Select by Range) with its
//   Result "Make a mask image" (process_window.h): the selection the process would make, as
//   "Replace the selection" makes it, white where it would select; named after the image and the
//   process ("M42_star_mask", "M42_range_mask");
// - Selection › Selection as Image: the image's selection as it acts, whatever made it (drawn,
//   feathered, grown, combined, inverted), named "M42_selection".
// The new image has the source's header keywords and plate solution, HISTORY entries that say
// what it was made from, and its history starts with "Copy of the mask of M42 by Star Selection"
// or "Copy of the selection of M42". It becomes the active image, since the work goes on in it;
// the console says what was made and how long it took.
//
// A mask image is attached by its size alone: one made before its source was cropped, rotated or
// resampled has another size, and is refused with words that say so. Where the sizes happen to
// match, nothing tells that the pixels no longer lie on each other.

#pragma once

#include <starbench/process.h>

#include <QObject>
#include <QString>

#include <functional>
#include <optional>

namespace starbench::app {

class ImageSession;
class ImageWindow;
class MainWindow;
class ProcessWindow;

class MaskImages : public QObject {
    Q_OBJECT

  public:
    MaskImages(MainWindow& window, QObject* parent);

    /// How making a mask image ended: its window, or null and why (for the user).
    using Made = std::function<void(ImageWindow* made, const QString& problem)>;

    /// Opens the selection the process (one that makes a selection) would make in the source's
    /// image with the parameters as a new mask image, computed on a thread of the pool from a
    /// copy of its current state; done is called on the GUI thread when it has ended (also when
    /// the source closed meanwhile: the copy was taken when this was called).
    void make_mask_image(ImageSession& source, const Process& process,
                         const ParameterSet& parameters, Made done);
    /// For the window of a process that makes a selection, whose Result makes a mask image
    /// (ProcessWindow::new_image_requested): makes it from the window's target with its settings
    /// and says how that ended in the window's message line and the console.
    void make_from(ProcessWindow& window);
    /// Opens the source's selection as a new mask image (Selection › Selection as Image); done
    /// is called as above. Without a selection done is called at once with the reason.
    void selection_as_image(ImageSession& source, Made done);

    /// The name a mask image of the image named image gets: the image's name without a file
    /// extension, then "_star_mask" for Star Selection, "_range_mask" for Range Selection,
    /// "_mask" for another process; with no process "_selection".
    [[nodiscard]] static QString mask_name(const QString& image, const Process* process);

    /// Number of mask images being made.
    [[nodiscard]] int running() const noexcept { return running_; }

  private:
    void make(ImageSession& source, const Process* process,
              const std::optional<ParameterSet>& parameters, Made done);

    MainWindow& window_;
    int running_ = 0;
};

} // namespace starbench::app
