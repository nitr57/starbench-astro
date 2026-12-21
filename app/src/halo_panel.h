// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the process window of Halo Removal (process_window.h) besides its settings: the
// button that picks the star on the image, the circles on the image, and the profile of the
// measurement (starbench/halo_findings.h).
//
// Picking. Pick on Image, in the row Position below Star y, is a state the user switches on: while
// it is on, a click with the left button on the target's image sets Star x and Star y to the point
// clicked, to a tenth of a pixel, and ends the state; Esc, over the image or in the window, or the
// button again end it without a pick. The click is not moved to a peak: the process looks for the
// star's centre itself, within halo_search_radius (16 pixels) of the position, and the circle of
// that search is drawn about the position until a measurement shows the centre found. While the
// state is off the image's clicks are the image's and its tool's (a selection, a brush), with the
// window open; while it is on, the pointer is a cross over the image, the status line of the main
// window says what a click does, and the wheel, the middle button and the left button with Space
// held still zoom and pan. Space is the pan's wherever the keyboard focus is (on the button too,
// which it does not press then). One window picks on an image at a time: switching Pick on Image on
// in another window of Halo Removal on the same image switches it off in the first. A second Pick
// on Image, in the row Disc position below Disc y and enabled with Reflection disc on, picks the
// same way the middle of the disc: the click sets Disc x and Disc y; the two buttons are one
// state, so that switching one on switches the other off.
//
// Several stars. The stars of a run are Star x and Star y and the positions of More stars
// (starbench/halo_stars.h), whose row the window hides: the row Stars below it lists them all and
// chooses one, for the plot, the readout and the full marks on the image; Pick on Image sets the
// position of the star chosen (Star x and Star y for the first). Add on Image, beside Pick on
// Image and one state with it, adds a star at each click until it is switched off (at most
// halo_most_stars in all); Remove takes the chosen star out of the list (the second becomes the
// first where the first goes). Find Stars proposes the brightest stars with a halo worth removing
// (propose_halo_stars, on a thread of its own, on the samples processes act on) and adds those
// not listed yet, the first in the place of Star x and Star y while that is not set; the
// window's message line says how many it found and added.
//
// While another window's preview is shown on the target (a crop, a rotation: its own coordinates,
// not the document's), the marks are not drawn and Pick on Image does not switch on; the status
// line of the main window says so, and both come back when that preview ends.
//
// The circles on the image, drawn over the target's view while the window is shown, following its
// zoom and position, never in the image, its export or its history: before a measurement that
// fits the settings, the position given with the circle of the search, and the reach typed with
// the ring of the background beyond it (from the reach to 1.25 times it), or no reach for an
// automatic one. After it, the star's centre, the halo's centre where it is free and lies apart,
// the core, the reach and the ring of the background, the sources left out as their discs and the
// spokes left out as their edges; with Show masked pixels (off at first) also every pixel the
// measurement left out. With Reflection disc on: before a measurement the circle of Disc bound
// about Disc x and Disc y (about the position given where they are not set), after it the disc
// found, its outer edge and its hole with a small cross at its centre, in the accent, dashed
// (nothing where no disc was found). The lines are white or in the accent over a black line
// beneath, what was left out in the colour of problems, so that they show on bright and dark
// images. The other stars of the list show as smaller crosses, with the circle of the search
// before a measurement and their reach after it.
//
// The measurement. The process measures when it runs: the Preview runs it, and so does Apply. The
// window shows the latest measurement of either, of the target (ImageSession::preview_findings,
// StepResult::findings): the preview of Result: Halo model, the "what will be subtracted" view,
// measures as the preview of the corrected image does, and a change of Result or Strength, which
// leave the measurement as it is, keeps it shown. A measurement names what it was measured on:
// the image, the layer or mask that processes act on, and that part's samples (which every change
// of them replaces): the state measured for the preview, the state the step left for Apply, so
// that the step's own measurement stays current after it and undo makes it stale. A measurement
// whose other settings differ from the window's, or that was made on another layer or another
// state of the samples, is drawn in grey, with a line that says which, and the circles on the
// image go back to the settings; another image takes it away, and a step of this window that
// ends on an image no longer the target is not shown. The cautions of a previewed measurement
// show in the message line, as those of Apply do. There is no measurement of its own: it would
// compute what the preview computes a second time.
//
// The profile plot: the brightness above the background against the distance from the halo's
// centre, both on logarithmic axes, on which the power law of the halo is close to a straight
// line: the ring medians as points, the fitted power law (dashed), the cap of each ring (dotted)
// and the model (the line in the accent), with the core, the radius where the model goes over
// from the rings to the fit, and the reach marked by vertical lines; with a reflection disc found
// also the disc's part of each ring (the mean of the disc's model over the ring, dash-dotted in
// the accent), which the model of the rings does not hold. Values at or below a tenth of
// the background's noise lie on the floor of the plot, which stays there: where the values span
// less than a decade above it, the top is raised. It shows one channel, with that channel's own
// fit, or all channels together: with Shared the rings of the summed channels the shape was
// measured from (HaloRing::shared_median, not the sum of the channels' medians) and the shape's
// fit, with the sums of the channels' caps and models; with Independent channels the sums of the
// channels' values, without a fit or blend of its own. The line below it reads the ring under the
// pointer (taken again from the pointer's place when a new measurement comes), with the disc's
// part where the disc was sought, and otherwise what the measurement found, the disc too; with Show
// masked pixels it says when the findings could not hold every pixel left out
// (HaloRemovalFindings::overlay_complete).

#pragma once

#include "steady_text.h"

#include <starbench/halo_findings.h>
#include <starbench/halo_stars.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <QMetaObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <any>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QPainter;
class QPushButton;
class QShortcut;

namespace starbench::app {

class HaloOverlay;
class ImageSession;
class ImageView;
class ParameterForm;
class ProcessWindow;

/// The series of the profile plot for one channel, or for all channels together (see the top of
/// this file): per ring its radius and the median, the fit, the cap, the model and the disc's part
/// (NaN where there is none: no fit was made, the ring has no cap, no disc was sought), and the
/// radii marked (the blend NaN where all channels together have none).
struct HaloProfileSeries {
    std::vector<double> radius;
    std::vector<double> median;
    std::vector<double> fit;
    std::vector<double> cap;
    std::vector<double> model;
    std::vector<double> disc;
    double core = 0.0;
    double blend = 0.0;
    double reach = 0.0;
    /// The noise width of a pixel of the background (summed for all channels); NaN unknown.
    double noise = 0.0;
};

/// The series of the findings for a channel (an index into HaloRemovalFindings::channels), or for
/// all channels together.
[[nodiscard]] HaloProfileSeries halo_profile_series(const HaloRemovalFindings& findings,
                                                    std::optional<std::size_t> channel);

/// The fit of a channel: its own (HaloRemovalFindings::fits), or the summary of the findings
/// where they hold none for it.
[[nodiscard]] HaloFit halo_channel_fit(const HaloRemovalFindings& findings, std::size_t channel);

/// What is drawn on the image, in image coordinates (pixel (i, j) from (i, j) to (i + 1, j + 1)).
struct HaloMarks {
    /// A circle and what it shows: disc_search the circle the disc is sought in, disc its outer
    /// edge and its hole, other the reach of another star of the list.
    enum class Kind { search, core, reach, background, source, disc_search, disc, other };
    struct Circle {
        QPointF centre;
        double radius = 0.0;
        Kind kind = Kind::search;
    };
    /// The position given (before a measurement), the star's centre and the halo's centre where
    /// it is free and lies apart from the star's.
    std::optional<QPointF> given;
    std::optional<QPointF> star;
    std::optional<QPointF> halo;
    /// The centre of the reflection disc found.
    std::optional<QPointF> disc;
    /// The other stars of the list: their positions given, or their centres found.
    std::vector<QPointF> others;
    std::vector<Circle> circles;
    /// The edges of the spokes left out, each a line from its inner to its outer point.
    std::vector<std::pair<QPointF, QPointF>> spokes;
};

/// The marks for the settings, with the measurement that fits them (null for none), for the star
/// chosen (an index into the list of halo_star_positions).
[[nodiscard]] HaloMarks halo_marks(const ParameterSet& parameters,
                                   const HaloRemovalFindings* findings, std::size_t chosen = 0);

/// The stars of the settings: Star x and Star y, then the positions of More stars.
[[nodiscard]] std::vector<HaloStarPosition> halo_star_positions(const ParameterSet& parameters);
/// Sets the stars of the settings: the first to Star x and Star y, the others to More stars; at
/// least one.
void set_halo_star_positions(ParameterSet& parameters,
                             const std::vector<HaloStarPosition>& positions);
/// What a measurement found about a star of its list (HaloRemovalFindings::stars), or the
/// findings themselves for one star or where they hold no such entry.
[[nodiscard]] const HaloRemovalFindings& halo_star_findings(const HaloRemovalFindings& findings,
                                                            std::size_t star);

/// Whether a measurement with measured stands for the settings now: they differ at most in
/// Result and Strength.
[[nodiscard]] bool halo_same_measurement(const ParameterSet& measured, const ParameterSet& now);

/// The profile of a measurement (see the top of this file).
class HaloProfilePlot : public QWidget {
    Q_OBJECT

  public:
    explicit HaloProfilePlot(QWidget* parent = nullptr);

    /// The measurement to show, the channel (none for all together) and whether it fits the
    /// settings (drawn in grey otherwise); null findings for none.
    void set_findings(std::shared_ptr<const HaloRemovalFindings> findings,
                      std::optional<std::size_t> channel, bool current);
    [[nodiscard]] const std::shared_ptr<const HaloRemovalFindings>& findings() const noexcept {
        return findings_;
    }
    [[nodiscard]] bool current() const noexcept { return current_; }
    /// The series drawn; empty without findings.
    [[nodiscard]] const HaloProfileSeries& series() const noexcept { return series_; }
    /// The words drawn in the plot without findings.
    void set_note(const QString& note);
    [[nodiscard]] const QString& note() const noexcept { return note_; }

    /// The room of the curves, in widget coordinates, and where a radius and a value lie in it
    /// (a value at or below the floor lies on the floor); nothing without findings.
    [[nodiscard]] QRectF area() const;
    [[nodiscard]] std::optional<double> x_of(double radius) const;
    [[nodiscard]] std::optional<double> y_of(double value) const;
    /// The ring whose radius lies nearest to a point of the widget across, if the point lies over
    /// the curves.
    [[nodiscard]] std::optional<std::size_t> ring_at(QPointF point) const;
    /// The ring under the pointer, marked in the plot.
    [[nodiscard]] std::optional<std::size_t> hovered() const noexcept { return hovered_; }

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    /// The ring under the pointer changed, or the pointer left (nothing).
    void ring_hovered(std::optional<std::size_t> ring);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

  private:
    struct Axes {
        double left = 0.0;
        double right = 1.0;
        double floor = 0.0;
        double top = 1.0;
    };
    [[nodiscard]] std::optional<Axes> axes() const;

    std::shared_ptr<const HaloRemovalFindings> findings_;
    HaloProfileSeries series_;
    bool current_ = false;
    QString note_;
    std::optional<std::size_t> hovered_;
    /// Where the pointer is over the plot; none once it left.
    std::optional<QPointF> pointer_;
};

class HaloPanel : public QWidget {
    Q_OBJECT

  public:
    /// The panel of window, whose form is form; adds the row Position with Pick on Image to it.
    HaloPanel(ParameterForm& form, ProcessWindow& window);
    ~HaloPanel() override;

    HaloPanel(const HaloPanel&) = delete;
    HaloPanel& operator=(const HaloPanel&) = delete;
    HaloPanel(HaloPanel&&) = delete;
    HaloPanel& operator=(HaloPanel&&) = delete;

    /// Brings the marks, the plot and the pick state up to date for the window's target and
    /// settings.
    void update_state();
    /// What an applied step of the window found, with its parameters, on session; ignored
    /// unless session is the target now.
    void show_step_findings(const std::any& findings, const ParameterSet& parameters,
                            ImageSession* session);

    /// The measurement shown, null for none, and whether it fits the settings.
    [[nodiscard]] const std::shared_ptr<const HaloRemovalFindings>& findings() const noexcept {
        return findings_;
    }
    /// What the measurement shown found about the star chosen; null without one.
    [[nodiscard]] const HaloRemovalFindings* star_findings() const;
    [[nodiscard]] bool current() const;
    /// Whether another window's preview is shown on the target, so that the marks and picking
    /// wait (see the top of this file).
    [[nodiscard]] bool suspended() const;

    /// Pick on Image, and its state; set_picking(false) ends the picking of the disc too.
    [[nodiscard]] QPushButton* pick_button() const noexcept { return pick_; }
    [[nodiscard]] bool picking() const noexcept { return picking_; }
    void set_picking(bool picking);
    /// Pick on Image for the disc, and whether the picking is the disc's.
    [[nodiscard]] QPushButton* pick_disc_button() const noexcept { return pick_disc_; }
    [[nodiscard]] bool picking_disc() const noexcept { return picking_ && mode_ == PickMode::disc; }
    void set_picking_disc(bool picking);
    /// Add on Image, and whether it adds stars.
    [[nodiscard]] QPushButton* add_button() const noexcept { return add_; }
    [[nodiscard]] bool adding() const noexcept { return picking_ && mode_ == PickMode::add; }
    void set_adding(bool adding);
    /// Sets the position of the star chosen (Disc x and Disc y while the disc is picked; adds a
    /// star while adding) to the point of the image under a point of the view the marks are drawn
    /// on (widget coordinates), as a click while picking does; false, changing nothing, where the
    /// point lies outside the image, there is no view or the list is full.
    bool pick_at(QPointF widget_point);

    /// The list of the stars, its choice, Remove and Find Stars.
    [[nodiscard]] QComboBox* star_box() const noexcept { return stars_; }
    [[nodiscard]] std::size_t chosen_star() const;
    void choose_star(std::size_t star);
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_; }
    void remove_chosen_star();
    [[nodiscard]] QPushButton* find_button() const noexcept { return find_; }
    /// Starts Find Stars on the target; whether one runs.
    void find_stars();
    [[nodiscard]] bool finding() const noexcept { return cancel_ != nullptr; }
    /// Adds the stars proposed that the list does not hold yet (none within halo_search_radius of
    /// one listed), as Find Stars does when it ends, and says so; returns how many it added.
    std::size_t add_proposed_stars(const std::vector<HaloStarProposal>& proposal);

    [[nodiscard]] QCheckBox* masked_box() const noexcept { return masked_; }
    [[nodiscard]] QComboBox* channel_box() const noexcept { return channel_; }
    [[nodiscard]] HaloProfilePlot* plot() const noexcept { return plot_; }
    /// The line below the plot.
    [[nodiscard]] SteadyText* readout() const noexcept { return readout_; }

    /// The view the marks are drawn on, and the widget that draws them over it; null for none.
    [[nodiscard]] ImageView* marks_view() const;
    [[nodiscard]] QWidget* overlay() const;
    /// The marks drawn now.
    [[nodiscard]] HaloMarks marks() const;
    /// Their circles as they lie on the view (widget coordinates and pixels); none without one.
    [[nodiscard]] std::vector<HaloMarks::Circle> circles_on_view() const;
    /// Draws the marks over view, in its widget coordinates.
    void paint_marks(QPainter& painter, const ImageView& view) const;

    /// Every text Find Stars puts on the window's message line (stars_found).
    [[nodiscard]] static QStringList message_texts();
    [[nodiscard]] std::vector<std::pair<QWidget*, QString>> helped_parts() const;

  signals:
    /// What a click on the image does while picking, or what is in the way, or empty: for the
    /// status line of the main window (ProcessWindow::image_hint).
    void hint_changed(const QString& text);
    /// A measurement of the preview came (for its cautions).
    void preview_measured(const std::shared_ptr<const HaloRemovalFindings>& findings);
    /// What Find Stars found, for the window's message line.
    void stars_found(const QString& text);

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class HaloOverlay;

    /// What a click on the image does while picking.
    enum class PickMode { star, disc, add };

    /// What a measurement was made on (see the top of this file).
    struct Source {
        QPointer<ImageSession> session;
        std::optional<Target> target;
        std::weak_ptr<const Image> samples;
    };
    [[nodiscard]] static Source source_of(ImageSession* session);
    /// Whether the measurement shown was made on the target as it is now.
    [[nodiscard]] bool same_source() const;

    [[nodiscard]] ImageSession* session() const;
    /// Follows whether another window's preview is shown, saying so as it begins and ends.
    void update_suspension();
    /// Watches the keys of the whole program while picking, for Space.
    void set_watching_keys(bool watching);
    /// Puts the marks on the target's view while the panel is shown, or takes them away.
    void update_overlay();
    /// Follows the target: its preview's findings.
    void watch_target();
    void take_preview_findings();
    void show_findings(std::shared_ptr<const HaloRemovalFindings> findings,
                       const ParameterSet& parameters, ImageSession* session);
    void update_plot();
    void update_readout();
    void update_channels();
    [[nodiscard]] std::optional<std::size_t> chosen_channel() const;
    void hover(std::optional<QPointF> position);
    [[nodiscard]] QString pick_hint() const;
    [[nodiscard]] static QString disc_pick_hint();
    [[nodiscard]] static QString add_hint();
    /// Switches picking on or off, in a mode.
    void set_pick_state(bool picking, PickMode mode);
    /// Brings the list of the stars up to date with the settings.
    void update_star_list();

    ParameterForm& form_;
    ProcessWindow& window_;
    QPushButton* pick_ = nullptr;
    QPushButton* pick_disc_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* find_ = nullptr;
    QPushButton* remove_ = nullptr;
    QComboBox* stars_ = nullptr;
    QCheckBox* masked_ = nullptr;
    QComboBox* channel_ = nullptr;
    HaloProfilePlot* plot_ = nullptr;
    SteadyText* readout_ = nullptr;
    QShortcut* escape_ = nullptr;
    bool picking_ = false;
    PickMode mode_ = PickMode::star;
    bool space_ = false;
    bool watching_keys_ = false;
    bool suspended_ = false;
    std::optional<std::size_t> hovered_ring_;

    std::shared_ptr<const HaloRemovalFindings> findings_;
    std::optional<ParameterSet> measured_;
    std::optional<Source> measured_on_;
    /// Whether the measurement shown is the preview's.
    bool previewed_ = false;
    /// The preview request (ImageSession::exact_generation) whose findings were taken last: a
    /// kept result shown again brings the same findings with a new request, and its cautions are
    /// said again.
    std::uint64_t taken_generation_ = 0;

    QPointer<HaloOverlay> overlay_;
    QPointer<ImageView> filtered_;
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> target_connections_;
    /// The cancellation of Find Stars while it runs; null otherwise.
    std::shared_ptr<std::atomic<bool>> cancel_;
};

} // namespace starbench::app
