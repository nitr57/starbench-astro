// SPDX-License-Identifier: GPL-3.0-or-later

// The title of a section, one look for every place that has sections: the sections of process
// windows (parameter_form.h), the groups of the Settings dialog and of other dialogs (group
// boxes, which the style draws) and the groups of the side panels' lists (the tool panel). A
// title is small (a pixel smaller than the text beside it, 11 px beside 12), of medium weight
// and a little spaced, in the secondary grey; where the section folds, a chevron of 7 pixels
// stands before it, pointing down while the section is open and right while it is folded. The
// chevron's middle is 12 pixels from the left edge of the title's band and the title begins at
// 22, so that titles line up wherever they are; a title that cannot fold begins where its
// section's contents begin. The band of a title is at least 20 pixels high (the font's height
// with its padding where the font is taller), with 8 pixels of air before it.
//
// draw_section_title() draws such a title in a band, for code that paints its rows itself;
// SectionTitle is the widget of the sections of process windows: the band in the bar colour,
// since it frames controls, which a click, Space or Enter folds and unfolds.
//
// Folding moves what lies below the section. FoldTransition makes that a height transition of
// 120 ms: the rows below slide to their new places while the folded part opens or closes, and
// nothing above it moves. It is off where the system's animations are off, and the tests switch
// it off or finish it at once (set_fold_transitions, FoldTransition::finish_all).

#pragma once

#include <QAbstractButton>
#include <QFont>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>
#include <optional>

class QPainter;

namespace starbench::app {

/// The measures of a section title, in pixels at a scale of 1.
struct SectionTitleMeasures {
    /// The middle of the chevron from the left edge of the band, the chevron's width, the width
    /// of its line, and the left edge of the title.
    static constexpr int chevron_centre = 12;
    static constexpr int chevron_width = 7;
    static constexpr double chevron_line = 1.3;
    static constexpr int title_left = 22;
    /// The least height of the band, and the padding the font gets where it is taller.
    static constexpr int band_height = 20;
    static constexpr int band_padding = 5;
    /// The air above a title, and above the first title of a list.
    static constexpr int air = 8;
    static constexpr int first_air = 2;
    /// The room at the right of a count and between it and the title.
    static constexpr int right_margin = 8;
    static constexpr int count_gap = 6;
};

/// The font of a section title for a text in font: a pixel smaller, medium and a little spaced.
[[nodiscard]] QFont section_title_font(const QFont& font);
/// The font a pixel smaller than font (11 px beside 12): of titles, counts and quiet tags.
[[nodiscard]] QFont small_text_font(const QFont& font);

/// The height of the band of a title beside text in font: at least band_height, or the title
/// font's height with the padding where it is taller.
[[nodiscard]] int section_title_height(const QFont& font);

/// Draws the chevron of a section around its middle: down while open, right while folded.
void draw_section_chevron(QPainter& painter, QPointF middle, bool open, const QColor& ink);

/// Draws a section title in band, the text in the given font's title font: the chevron where
/// open has a value (in chevron_ink), the title in ink, and a count at the right in the muted
/// grey where one is given. A title without a chevron begins at the band's left edge.
void draw_section_title(QPainter& painter, const QRect& band, const QFont& font,
                        const QString& title, std::optional<bool> open, const QColor& ink,
                        const QColor& chevron_ink, const QString& count = {});

/// Whether folding a section or a group is a height transition (FoldTransition).
enum class FoldTransitions {
    /// As the system has its animations of the interface (QApplication::isEffectEnabled with
    /// Qt::UI_General): off where the system turns them off or does not say.
    system,
    on,
    /// A fold ends at once: what the tests use, so that they never wait for a transition.
    off,
};
[[nodiscard]] bool fold_transitions_enabled();
void set_fold_transitions(FoldTransitions transitions);

/// The length of the height transition of folding, in milliseconds.
inline constexpr int fold_transition_ms = 120;

/// The title of a section of a process window: on the bar colour, which sets it apart from the
/// panel's controls, the chevron and the title of draw_section_title; under the pointer both in
/// the text colour, with the keyboard's focus a frame in the focus colour. A click, or Space or
/// Enter while it has the focus, clicks it; its owner folds the section.
class SectionTitle : public QAbstractButton {
    Q_OBJECT

  public:
    explicit SectionTitle(const QString& title, QWidget* parent = nullptr);

    [[nodiscard]] bool open() const noexcept { return open_; }
    /// Shows the section open (the chevron down) or folded (right).
    void set_open(bool open);
    /// What the folded section holds, said quietly at the right of the title while it is folded
    /// (as a count is), shortened at its end where the band has no room for all of it; nothing
    /// while the section is open. The form says it in the title's accessible description.
    void set_summary(const QString& summary);
    [[nodiscard]] const QString& summary() const noexcept { return summary_; }

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  protected:
    /// A click folds on the chevron and the title, not on the empty rest of the band.
    [[nodiscard]] bool hitButton(const QPoint& position) const override;
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

  private:
    /// The band of the title, below its air.
    [[nodiscard]] QRect band() const;

    bool open_ = true;
    QString summary_;
};

/// The height transition of a fold over a part of a widget (the rows of a process window, a
/// list): a cover over the part shows, for fold_transition_ms, the part as it was or as it is
/// now with the folded rows growing or shrinking from their top and what lies below them
/// sliding with their end. What lies above the folded rows never moves, and the widgets below
/// the cover are in their end state all the while: the transition only draws. A transition
/// that is started while one runs ends that one first.
class FoldTransition : public QObject {
    Q_OBJECT

  public:
    /// A transition over area (a widget whose contents fold, such as a scroll area's viewport).
    explicit FoldTransition(QWidget& area, QObject* parent = nullptr);
    ~FoldTransition() override;

    FoldTransition(const FoldTransition&) = delete;
    FoldTransition& operator=(const FoldTransition&) = delete;
    FoldTransition(FoldTransition&&) = delete;
    FoldTransition& operator=(FoldTransition&&) = delete;

    /// Before the change: keeps a picture of the area as it is, where the rows that fold or
    /// unfold begin at top (in the area's coordinates). Does nothing while transitions are off.
    void prepare(int top);
    /// After the change, starts the transition of rows of the given height that were folded
    /// away (opening false) or opened (opening true). Without a prepared picture, or without
    /// height, nothing is shown.
    void start(int height, bool opening);

    /// Whether a transition runs now.
    [[nodiscard]] bool running() const;
    /// Ends a running transition at once, in its end state.
    void finish();

    /// Ends every running transition at once (for tests and for changes that cannot wait).
    static void finish_all();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    class Cover;
    void place_cover();
    void step(double progress);
    [[nodiscard]] Cover* cover() const;

    QPointer<QWidget> area_;
    /// The cover, a sibling of the area over it.
    QPointer<QWidget> cover_;
    QVariantAnimation animation_;
    /// The picture taken by prepare and where the rows begin in it.
    QPixmap before_;
    std::optional<int> top_;
    /// Of the transition that runs: whether rows open, their height, and whether the picture
    /// of the area's end state was taken.
    bool opening_ = false;
    int rows_ = 0;
    bool ended_ = false;
};

} // namespace starbench::app
