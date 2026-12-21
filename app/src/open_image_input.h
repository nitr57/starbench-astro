// SPDX-License-Identifier: GPL-3.0-or-later

// An open image follows its session until a run starts. At that point the GUI
// captures the composed render and the document header for the engine.

#pragma once

#include "preprocessing_frames.h"

#include <starbench/frame_io.h>

#include <QPointer>
#include <QString>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace starbench::app {

class ImageSession;

/// Where a frame window finds the open images: their sessions, in the order of their names (the
/// main window's image windows). Without it a window offers no open image.
using OpenSessions = std::function<std::vector<ImageSession*>()>;

/// The session of the open image of the name among those the source gives: the same name, else
/// the same without regard to case; null for none.
[[nodiscard]] ImageSession* open_session_named(const OpenSessions& sessions, const QString& name);

/// The choice of an open image for an input: the image, followed while it is open (its renames
/// too), and its name, kept when it is closed.
class OpenImageChoice {
  public:
    OpenImageChoice() = default;
    /// The image of the session.
    explicit OpenImageChoice(ImageSession& session);
    /// The image of the name, looked up by refresh (a process icon keeps the name).
    explicit OpenImageChoice(QString name);

    /// Whether an open image is chosen, open or not.
    [[nodiscard]] bool chosen() const noexcept { return !name_.isEmpty(); }
    /// The image's name, as it was last seen.
    [[nodiscard]] const QString& name() const noexcept { return name_; }
    /// The session while the image is open; null when it is closed or not yet looked up.
    [[nodiscard]] ImageSession* session() const;
    /// Follows the image: the session's name while it is open, else the image of the name among
    /// those the source gives, if there is one. Returns whether the name or the session changed.
    bool refresh(const OpenSessions& sessions);

    /// What the field shows: "M31 (open image)", or "M31 (not open)" when it is closed.
    [[nodiscard]] QString field_text() const;
    /// The field's tooltip: that it is taken as it is when the run starts.
    [[nodiscard]] QString tooltip() const;

    friend bool operator==(const OpenImageChoice& a, const OpenImageChoice& b) {
        return a.name_ == b.name_ && a.session() == b.session();
    }

  private:
    QPointer<ImageSession> session_;
    QString name_;
};

/// A single safe file name derived from a session name, without adding an extension.
[[nodiscard]] QString open_image_file_name(const QString& name);

/// "M31 (open image)": an open image named in a message.
[[nodiscard]] QString open_image_text(const QString& name);

/// What the window reads of a file's header, read of the open image's document: its size, its
/// header keywords, 32-bit floating-point samples, as in a floating-point file. The
/// frame has no path.
[[nodiscard]] preprocessing::Frame open_image_frame(const ImageSession& session,
                                                    preprocessing::FrameKind kind);

/// Why the chosen image cannot be taken when a run starts, in a sentence that names the input
/// (such as "master dark"): it is not open, a step runs on it, or it has no picture yet. Empty
/// when it can be taken.
[[nodiscard]] QString open_image_problem(const OpenImageChoice& choice, const QString& input);

[[nodiscard]] FrameImage frame_snapshot(const ImageSession& session);

/// Friendly names for auxiliary inputs in a worker's report. No pixels are retained.
class FrameNames {
  public:
    std::filesystem::path add(FrameIO& io, const ImageSession& session);
    [[nodiscard]] QString named(QString text) const;
    [[nodiscard]] std::string named(const std::string& text) const;
    [[nodiscard]] QString image_at(const std::filesystem::path& path) const;

  private:
    struct Entry {
        QString name;
        std::filesystem::path file;
    };
    std::vector<Entry> entries_;
};

} // namespace starbench::app
