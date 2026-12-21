// SPDX-License-Identifier: GPL-3.0-or-later

// The histogram panel: a side panel of the main window, below the history panel, that shows the
// histogram of the active image as its view shows the document: the render of its layers, and
// while a process window shows a live preview on it, the preview's result. It counts the sample
// values from 0 to 1, not what the display stretch makes of them (the stretch only changes how
// the image is shown), and ignores the selection: always the whole image.
//
// What is counted. The image of ImageSession::shown(), whole, in the fine bins of the process
// windows' histograms (FloatBins, fine_sample_histogram), so that the panel and a stretch window
// show the same counts. LiveHistogram shares the preview counts with Curves. During a quick
// pass it samples the whole field or uses a scaled process's reduced whole image. The exact pass
// replaces the estimate.
//
// Threads. The counting runs on a thread of the global pool, one computation at a time. Changes
// that come while one runs (a slider dragged in a process window) are coalesced: when it ends,
// only the state shown then is counted. A result is shown only if it is of the image the panel
// follows and newer than the one shown, so that a result for another image or for an image that
// has been closed never replaces what is shown now. While the panel is hidden, folded or behind
// another panel's tab, nothing is counted; it catches up when it is shown again.
//
// The plot shows each channel as an area of its colour at a fifth of its strength, added up
// where the channels overlap, with the values 0 to 1 of its edges and quarters below it. Below
// the plot one line says what share of the samples is clipped at 0 and at 1, over all channels,
// and one more, for the value under the pointer, the value and each channel's share of its
// samples in the column of the plot there; without the pointer, each channel's median (from the
// statistics the session keeps with what it shows, so nothing is computed for it). The channels
// of a colour image carry their letter and a short bar of their colour. A Log switch in the
// panel's header puts the counts on a logarithmic scale; the choice is kept in the settings.
// Without an image the panel says so in one muted line instead of the plot.

#pragma once

#include "histogram_plot.h"

#include <starbench/image.h>
#include <starbench/statistics.h>

#include <QMetaObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QLabel;
class QSettings;
class QStackedWidget;
class QToolButton;

namespace starbench::app {

class ClippingBar;
class ImageSession;
class PanelHeader;

class HistogramPanel : public QWidget {
    Q_OBJECT

  public:
    /// The key in the settings of whether the counts are on a logarithmic scale.
    static const char* const logarithmic_key;

    /// Counts the samples of an image and calls done with the histogram (null if it failed), on
    /// the GUI thread, later; the panel's default counts on the global pool. Tests replace it to
    /// decide when each computation ends. done must not be called after the panel is gone.
    using Computation =
        std::function<void(std::shared_ptr<const Image> image,
                           std::function<void(std::shared_ptr<const SampleHistogram>)> done)>;

    /// The panel; store keeps the choice of the logarithmic scale.
    explicit HistogramPanel(QSettings& store, QWidget* parent = nullptr);
    ~HistogramPanel() override;

    HistogramPanel(const HistogramPanel&) = delete;
    HistogramPanel& operator=(const HistogramPanel&) = delete;
    HistogramPanel(HistogramPanel&&) = delete;
    HistogramPanel& operator=(HistogramPanel&&) = delete;

    /// The session of the active image, or null.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return session_.data(); }

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    /// Folds the panel or unfolds it; its dock widget shows it folded. A click on the header
    /// does the one or the other.
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the panel's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }

    /// Whether the counts are on a logarithmic scale; stored in the settings.
    void set_logarithmic(bool logarithmic);
    [[nodiscard]] bool logarithmic() const;

    /// Replaces how the samples are counted (for tests).
    void set_computation(Computation computation);

    // The parts of the panel and its state, for tests.
    [[nodiscard]] HistogramPlot* plot() const noexcept { return plot_; }
    [[nodiscard]] QLabel* empty_label() const noexcept { return empty_label_; }
    [[nodiscard]] QLabel* readout() const noexcept { return readout_; }
    [[nodiscard]] QLabel* clipping() const noexcept { return clipping_; }
    [[nodiscard]] QLabel* title_label() const;
    [[nodiscard]] QToolButton* logarithmic_button() const noexcept { return logarithmic_; }
    /// The histogram shown, or null.
    [[nodiscard]] const std::shared_ptr<const SampleHistogram>& histogram() const noexcept {
        return histogram_;
    }
    /// The image whose histogram is shown, or null (none shown, or the image is gone).
    [[nodiscard]] std::shared_ptr<const Image> histogram_image() const {
        return shown_image_.lock();
    }
    /// How many computations were started since the panel was made.
    [[nodiscard]] std::size_t computations_started() const noexcept { return started_; }
    /// Whether a computation is running.
    [[nodiscard]] bool computing() const noexcept { return running_; }
    /// Looks at once whether the histogram must be computed, instead of after the changes that
    /// come together (for tests; the panel does so by itself a moment after a change).
    void update_now();

  signals:
    void expanded_changed(bool expanded);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    /// Whether the histogram is to be computed: the panel is shown and unfolded.
    [[nodiscard]] bool wanted() const;
    /// Looks again, a moment later, after the changes that come together.
    void schedule();
    void update_histogram();
    void start(const std::shared_ptr<const Image>& image,
               std::shared_ptr<const std::vector<ChannelStatistics>> statistics);
    void finished(std::uint64_t epoch, std::uint64_t sequence, std::weak_ptr<const Image> image,
                  std::shared_ptr<const std::vector<ChannelStatistics>> statistics,
                  std::shared_ptr<const SampleHistogram> histogram);
    /// Forgets the histogram shown and what is computing for it, as for another image.
    void forget();
    void update_title();
    void update_page();
    void update_readout();
    void update_clipping();

    QSettings& store_;
    QPointer<ImageSession> session_;
    std::vector<QMetaObject::Connection> connections_;
    Computation computation_;
    QTimer update_timer_;

    PanelHeader* header_;
    QWidget* content_;
    QStackedWidget* pages_;
    HistogramPlot* plot_;
    QLabel* empty_label_;
    QLabel* readout_;
    QLabel* clipping_;
    ClippingBar* warnings_;
    QToolButton* logarithmic_;
    bool expanded_ = true;

    /// Counts the images followed; a result of an earlier one is not shown.
    std::uint64_t epoch_ = 0;
    /// Counts the computations; a result older than the one shown is not shown.
    std::uint64_t sequence_ = 0;
    std::uint64_t shown_sequence_ = 0;
    bool running_ = false;
    std::weak_ptr<const Image> shown_image_;
    /// The image whose computation failed, which is not counted again.
    std::weak_ptr<const Image> failed_image_;
    std::shared_ptr<const SampleHistogram> histogram_;
    std::shared_ptr<const std::vector<ChannelStatistics>> statistics_;
    /// The histogram shown before the one shown now, with its image and statistics: showing and
    /// hiding a layer goes back to that image (whose composite the render cache keeps), and its
    /// histogram is shown again without counting the samples once more.
    struct Earlier {
        std::weak_ptr<const Image> image;
        std::shared_ptr<const SampleHistogram> histogram;
        std::shared_ptr<const std::vector<ChannelStatistics>> statistics;
    };
    Earlier earlier_;
    std::size_t started_ = 0;
    /// The x of the pointer over the plot, or none.
    std::optional<double> pointer_x_;
};

} // namespace starbench::app
