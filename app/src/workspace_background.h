// SPDX-License-Identifier: GPL-3.0-or-later

// The background of the workspace: the plain surface, near black in the dark theme and a mid
// grey in the light one, and on it the lock-up of the program's identity (branding.h). While
// no image is open, a line says how to open images and a link starts the tutorial.
//
// Design. People judge the colour and the faint detail of images on this surface, so whatever
// lies on it must neither tint it nor make it uneven. The lock-up stays while images are open,
// at the same place, which it can because it is nearly the surface itself; the line, which is
// brighter because it is to be read, shows only in the empty state, before the first image
// opens and after the last one closes. The
// lock-up is a neutral grey a small step above the surface (workspace_logo_colour(), 1.17:1),
// with the star on the peak the one trace of the accent scheme (workspace_logo_star_colour(),
// below 8 in CIELAB chroma and 1.45:1), centred a little above the middle of the workspace and
// scaled with it. The text below it uses the quiet grey of the
// workspace (workspace_text_colour()). Each theme has its own greys for all of this, at the same
// ratios. Process icons and windows lie over all of it as over the plain surface.
//
// Recent images. Below the link, the empty workspace lists up to four of the images opened last
// (recent_images.h) under "Recently opened": each a line of its file's name, larger than the texts
// around it since it is what is clicked, and its folder, in the same grey; under the pointer the
// name is brighter and underlined, and the tooltip gives the whole path. A click opens the image as
// File › Open would. The list is text alone, with no fill, so that it does not tint the surface
// either; the lock-up and the line keep their place with and without it, and an entry that does not
// fit the workspace's height is left out rather than move them.
//
// The user chooses between the logo and the plain surface in Edit › Settings › Appearance; the
// choice applies to every workspace at once.
//
// Cost. The lock-up and its line are drawn once per size of the workspace, pixel ratio, theme,
// accent scheme and font into a pixmap that each paint copies; panning an image or dragging a
// window over the workspace repaints only the surface and that copy.

#pragma once

#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>
#include <vector>

class QAbstractScrollArea;
class QPainter;
class QPoint;
class QRect;
class QWidget;

namespace starbench::app {

class RecentImages;

/// What the workspace shows behind its windows.
enum class WorkspaceBackground {
    /// The lock-up, and the line about opening images while no image is open.
    logo,
    /// The plain surface.
    plain,
};

/// The choice of a new installation.
inline constexpr WorkspaceBackground default_workspace_background = WorkspaceBackground::logo;

/// The word a choice is stored as ("logo", "plain"), and the choice of a stored word: the
/// default for a word it does not know.
[[nodiscard]] QString workspace_background_key(WorkspaceBackground background);
[[nodiscard]] WorkspaceBackground workspace_background_of_key(const QString& key);

/// The choice in use.
[[nodiscard]] WorkspaceBackground workspace_background();
/// Uses another choice: every workspace shows it at once.
void set_workspace_background(WorkspaceBackground background);

/// The line under the lock-up, with the shortcut of File › Open as the system writes it.
[[nodiscard]] QString empty_workspace_hint();

/// Paints the background of a workspace of the size, with the device pixel ratio of the
/// painter's device, into the painter: the surface, and the lock-up with its line when the
/// choice is the logo and no image is open. What the workspace's paint draws, uncached.
void paint_workspace_background(QPainter& painter, QSize size, bool images_open,
                                WorkspaceBackground background);

/// Paints the background of a workspace (its viewport) in place of the plain fill of QMdiArea,
/// and shows the lock-up while images_open() is false. It asks images_open() again whenever a
/// window is added to the workspace or taken from it.
class WorkspaceBackgroundPainter : public QObject {
    Q_OBJECT

  public:
    WorkspaceBackgroundPainter(QAbstractScrollArea& workspace, std::function<bool()> images_open,
                               QObject* parent = nullptr);
    ~WorkspaceBackgroundPainter() override;

    WorkspaceBackgroundPainter(const WorkspaceBackgroundPainter&) = delete;
    WorkspaceBackgroundPainter& operator=(const WorkspaceBackgroundPainter&) = delete;
    WorkspaceBackgroundPainter(WorkspaceBackgroundPainter&&) = delete;
    WorkspaceBackgroundPainter& operator=(WorkspaceBackgroundPainter&&) = delete;

    /// Whether the workspace shows the lock-up now.
    [[nodiscard]] bool shows_logo() const;
    /// Whether it shows the line about opening images below it: while no image is open.
    [[nodiscard]] bool shows_hint() const;

    /// How many times the lock-up was drawn into its pixmap: once per size, pixel ratio,
    /// accent scheme and font, not once per paint.
    [[nodiscard]] int renderings() const noexcept { return renderings_; }

    /// Asks images_open() again and repaints if the answer changed.
    void check_images();
    /// Repaints the workspace, for a new choice of background.
    void refresh();

    /// Lists the first of the recent images below the line while no image is open.
    void show_recent_images(RecentImages& recent);
    /// Takes the clicks on the recent images from the widget that covers the workspace's
    /// viewport (the layer of the process icons); free says whether nothing of the widget's own
    /// lies at a point of it.
    void take_clicks_from(QWidget& cover, std::function<bool(QPoint)> free);
    /// The recent images the workspace shows now and their lines, in the viewport's
    /// coordinates; the image at a point of the viewport, or empty.
    [[nodiscard]] std::vector<std::pair<QString, QRect>> recent_image_lines() const;
    [[nodiscard]] QString recent_image_at(QPoint point) const;

    /// The tutorial link when the workspace has room for it.
    [[nodiscard]] QRect tutorial_rect() const;

  signals:
    void tutorial_requested();
    /// A recent image was clicked.
    void recent_image_chosen(const QString& file_path);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void paint(const QRect& exposed);
    /// The recent images shown while no image is open.
    [[nodiscard]] QStringList shown_recent() const;
    bool cover_event(QWidget& cover, QEvent* event);
    void set_hovered(const QString& file_path);

    QAbstractScrollArea& workspace_;
    std::function<bool()> images_open_;
    bool images_ = false;
    bool check_waiting_ = false;
    /// The lock-up with its line on the surface, and what it was drawn for.
    QPixmap logo_;
    QString logo_key_;
    int renderings_ = 0;
    QPointer<RecentImages> recent_;
    std::function<bool(QPoint)> cover_free_;
    /// The recent image under the pointer, and the one the left button went down on.
    QString hovered_;
    QString pressed_;
};

} // namespace starbench::app
