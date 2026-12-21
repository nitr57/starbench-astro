// SPDX-License-Identifier: GPL-3.0-or-later

// The commands on channels, in File › Channels: Combine Channels (the floating window of
// channel_dialog.h), Split Channels and Extract Luminance. They live in the
// File menu next to Duplicate because, like it, they make new images and change none: Combine
// makes one from several images, Split three from one, the extractions one from one. The tool
// panel and the Process menu list them too, in a group "Channels" among the processes, where they
// are looked for (process_catalogue.h); their entries call run(), as the File menu does.
//
// Split and the extractions act on the active image, a colour image, as its window shows it
// without the display stretch: its composite, with all its layers. Every result opens as a new
// image, unsaved, in a window of its own; its history starts with what it was made from ("Copy of
// the red channel of M42"), its header keywords are those of its source with HISTORY entries
// (starbench/channels.h), and the console says what was made and how long it took.
//
// Two processes (their windows are process windows) can make new images instead of changing the
// target, by the Result choice of their window: LRGB Combination a colour image from its chosen
// images, Dual-Band Separation the two lines of its target, named _Ha and _OIII, with FILTER Ha
// and OIII in their headers. make_new_images makes them here, as the commands make theirs, and
// the window's message line says how that ended.

#pragma once

#include <starbench/channels.h>
#include <starbench/process.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <any>
#include <array>
#include <functional>
#include <string_view>
#include <vector>

class QAction;
class QMenu;

namespace starbench::app {

class ChannelCombineWindow;
class ChannelSplitWindow;
class ImageSession;
struct ImageOrigin;
class ImageWindow;
class MainWindow;
class ProcessWindow;
struct ChannelCombination;
struct ChannelResult;
struct RenderedDocument;

class ChannelCommands : public QObject {
    Q_OBJECT

  public:
    /// Adds the submenu Channels to the menu (File).
    ChannelCommands(MainWindow& window, QMenu& menu);

    /// Runs the command of catalogue_commands() with the identifier, as its entry in File ›
    /// Channels does, and lists it in the tool panel as used if it acted. False if it did not
    /// act (no active colour image, said in the status line) or there is no such command.
    bool run(std::string_view identifier);

    /// Opens the Combine Channels window, or activates the open one.
    ChannelCombineWindow* open_combine_window();
    /// The Combine Channels window, if it is open.
    [[nodiscard]] ChannelCombineWindow* combine_window() const;

    /// Splits the active image, or extracts its lightness or luminance, on a thread of the pool;
    /// the results open as new images. False, with a message in the status line, if there is no
    /// active colour image.
    /// Opens the wanted components of the active colour image in the space as new images, with
    /// the names given (an empty or missing one: the image's name with the component's suffix).
    bool split_active(ColourSpace space = ColourSpace::rgb,
                      std::array<bool, colour_channel_count> wanted = {true, true, true},
                      const QStringList& names = {});
    /// Opens the Split Channels window for the active colour image, or activates the open one;
    /// null, with a message in the status line, if there is no active colour image.
    ChannelSplitWindow* open_split_window();
    /// The Split Channels window, if it is open.
    [[nodiscard]] ChannelSplitWindow* split_window() const;
    bool extract_active(bool lightness);
    /// Makes the new images that a process window asks for with its Result choice
    /// (ProcessWindow::new_image_requested), with the window's settings, on a thread of the pool,
    /// and opens them; the window's message line and the console say how that ended. LRGB
    /// Combination makes a colour image from its chosen images (lrgb_combine); Dual-Band
    /// Separation separates H-alpha and O III in the composite of its target
    /// (starbench/dual_band.h) and opens them named after it with _Ha and _OIII, and the console
    /// gets the report of the separation. Join Fields makes the mosaic of its chosen fields
    /// (join_fields). Nothing for any other window.
    void make_new_images(ProcessWindow& window);
    /// Whether the process with the identifier makes new images through make_new_images: Pixel
    /// Math, LRGB Combination, Dual-Band Separation and Join Fields.
    [[nodiscard]] static bool makes_new_images(std::string_view identifier);

    /// What making new images reports: the windows it opened, or none and why; text is the
    /// sentence for a message line, report the lines of its report as the console gets them.
    using Joined = std::function<void(std::vector<ImageWindow*> opened, const QString& text,
                                      const QStringList& report)>;
    /// Makes the new images of such a process with the parameters, as Apply does with the
    /// Result that makes new images, without a process window (the MCP server): from source,
    /// the target (Pixel Math, Dual-Band Separation; LRGB Combination and Join Fields need none
    /// and may get null), which stays as it is. A base that is not empty names the new image in
    /// place of the name the window gives it (made unique as every new image's name): for
    /// Dual-Band Separation it stands for the target's name in "<base>_Ha" and "<base>_OIII",
    /// for Join Fields for "Mosaic". With english, the texts given to done are in the English of
    /// the source (source_texts.h); the names and histories of the new images are as the window
    /// makes them. done is called on the GUI thread when it has ended, also for a refusal.
    void make_new_images(ImageSession* source, const Process& process,
                         const ParameterSet& parameters, const QString& base, bool english,
                         Joined done);

    /// What the process found that made the new images done is given, for a caller that shows
    /// it as data (the MCP server): Pixel Math's SampleRangeFindings (starbench/sample_range.h)
    /// where its new image holds samples outside 0 to 1. Set only while done runs; empty
    /// otherwise.
    [[nodiscard]] const std::any& new_image_findings() const noexcept {
        return new_image_findings_;
    }

    /// Number of splits and extractions running.
    [[nodiscard]] int running() const noexcept { return running_; }

    /// Opens a document made by these commands as a new image named after base (made unique),
    /// unsaved, its history starting from origin; returns its window.
    ImageWindow* open_result(RenderedDocument document, const QString& base,
                             const ImageOrigin& origin);

    /// Joins the open images that the parameters of Join Fields name (join_fields in
    /// starbench/sky_mosaic.h) on a thread of the pool and opens the mosaic, named "Mosaic" (or
    /// base), and with the maps the coverage and the field index as two more; the console gets
    /// the report of the join. done (Joined: the mosaic first, then the maps) is called on the
    /// GUI thread when it has ended, also for a refusal; with english its refusals are in the
    /// English of the source.
    void join(const ParameterSet& parameters, Joined done, const QString& base = {},
              bool english = false);

    /// Combines one-channel images into a colour image as Combine of the Combine Channels
    /// window does (combine_channel_images), without the window (the MCP server), and opens the
    /// result as Combine opens it, named base if it is not empty (made unique), otherwise by its
    /// mix ("SHO"); the console says what was combined. done is called on the GUI thread when it
    /// has ended; with english its texts are in the English of the source.
    void combine(ChannelCombination combination, const QString& base, bool english, Joined done);

  private:
    void make_lrgb_image(const ParameterSet& parameters, const QString& base, bool english,
                         Joined done);
    void separate_dual_band(ImageSession* source, const ParameterSet& parameters,
                            const QString& base, bool english, Joined done);
    /// Pixel Math's new image: the expression on the target, which stays as it is.
    void make_pixel_math_image(ImageSession* source, const ParameterSet& parameters,
                               const QString& base, bool english, Joined done);
    void update_actions();
    void update_split_window();
    /// The active image if it has three channels; otherwise null, with a message.
    [[nodiscard]] ImageWindow* active_colour_image();
    /// Opens a combination's result, named base if it is not empty; returns its window.
    ImageWindow* finished(ChannelResult result, const QString& base = {});

    MainWindow& window_;
    QMenu* menu_ = nullptr;
    QAction* combine_ = nullptr;
    QAction* split_ = nullptr;
    QAction* luminance_ = nullptr;
    QPointer<ChannelCombineWindow> combine_window_;
    QPointer<ChannelSplitWindow> split_window_;
    int running_ = 0;
    std::any new_image_findings_;
};

} // namespace starbench::app
