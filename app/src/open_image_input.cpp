// SPDX-License-Identifier: GPL-3.0-or-later

#include "open_image_input.h"

#include "file_io.h"
#include "image_session.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <QCoreApplication>
#include <QDir>
#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(OpenImageInput)
};

QString path_text(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

/// The image's name as a file name: characters that a file system refuses or that separate
/// folders become "_", without spaces or dots at its ends, at most 100 characters.
QString open_image_file_name(const QString& name) {
    QString made;
    for (const QChar character : name) {
        const bool refused =
            character.unicode() < 0x20 || QStringLiteral("<>:\"/\\|?*").contains(character);
        made.append(refused ? QLatin1Char('_') : character);
    }
    made = made.left(100);
    while (!made.isEmpty() &&
           (made.front() == QLatin1Char(' ') || made.front() == QLatin1Char('.'))) {
        made.remove(0, 1);
    }
    while (!made.isEmpty() &&
           (made.back() == QLatin1Char(' ') || made.back() == QLatin1Char('.'))) {
        made.chop(1);
    }
    return made.isEmpty() ? QStringLiteral("image") : made;
}

ImageSession* open_session_named(const OpenSessions& sessions, const QString& name) {
    if (!sessions || name.isEmpty()) {
        return nullptr;
    }
    const std::vector<ImageSession*> open = sessions();
    for (const Qt::CaseSensitivity sensitivity : {Qt::CaseSensitive, Qt::CaseInsensitive}) {
        for (ImageSession* session : open) {
            if (session != nullptr && session->name().compare(name, sensitivity) == 0) {
                return session;
            }
        }
    }
    return nullptr;
}

OpenImageChoice::OpenImageChoice(ImageSession& session)
    : session_(&session), name_(session.name()) {}

OpenImageChoice::OpenImageChoice(QString name) : name_(std::move(name)) {}

ImageSession* OpenImageChoice::session() const { return session_.data(); }

bool OpenImageChoice::refresh(const OpenSessions& sessions) {
    if (!chosen()) {
        return false;
    }
    const ImageSession* before = session_.data();
    const QString name = name_;
    if (session_ == nullptr) {
        // Closed, or named by an icon: the image of the name, if one is open.
        if (ImageSession* found = open_session_named(sessions, name_)) {
            session_ = found;
        }
    }
    if (session_ != nullptr) {
        name_ = session_->name();
    }
    return session_.data() != before || name_ != name;
}

QString OpenImageChoice::field_text() const {
    return session() != nullptr ? open_image_text(name_) : Texts::tr("%1 (not open)").arg(name_);
}

QString OpenImageChoice::tooltip() const {
    if (session() == nullptr) {
        return Texts::tr("%1 is not open: open it again, or choose another open image or a file.")
            .arg(name_);
    }
    return Texts::tr("The open image %1, taken as it is when the run starts, with its layers "
                     "composed and its header, directly from memory.")
        .arg(name_);
}

QString open_image_text(const QString& name) { return Texts::tr("%1 (open image)").arg(name); }

preprocessing::Frame open_image_frame(const ImageSession& session, preprocessing::FrameKind kind) {
    const Document& document = session.document();
    ImageFileInfo info;
    info.format = FileFormat::fits;
    info.width = document.width();
    info.height = document.height();
    info.channels = document.channels();
    info.sample_format = SampleFormat::float32;
    info.metadata = document.metadata();
    preprocessing::Frame frame;
    frame.kind = kind;
    frame.header = preprocessing::frame_header(info, session.name());
    return frame;
}

QString open_image_problem(const OpenImageChoice& choice, const QString& input) {
    const ImageSession* session = choice.session();
    if (session == nullptr) {
        return Texts::tr("The %1 %2 is not open: open it again, or choose another open image or "
                         "a file.")
            .arg(input, choice.name());
    }
    if (session->busy()) {
        return Texts::tr("A step runs on %1, the %2; start the run when it has ended.")
            .arg(choice.name(), input);
    }
    if (!session->image()) {
        return Texts::tr("%1, the %2, has no picture yet; start the run when it is shown.")
            .arg(choice.name(), input);
    }
    return {};
}

FrameImage frame_snapshot(const ImageSession& session) {
    return {session.image(), session.document().metadata()};
}

std::filesystem::path FrameNames::add(FrameIO& io, const ImageSession& session) {
    const auto key = std::filesystem::path("auxiliary") / std::to_string(entries_.size()) /
                     to_path(open_image_file_name(session.name()));
    io.images.emplace(key, frame_snapshot(session));
    entries_.push_back({session.name(), key});
    return key;
}

QString FrameNames::named(QString text) const {
    for (const Entry& entry : entries_) {
        const QString path = path_text(entry.file);
        const QString shown = open_image_text(entry.name);
        text.replace(QDir::toNativeSeparators(path), shown);
        text.replace(QDir::fromNativeSeparators(path), shown);
    }
    return text;
}

std::string FrameNames::named(const std::string& text) const {
    return named(QString::fromStdString(text)).toStdString();
}

QString FrameNames::image_at(const std::filesystem::path& path) const {
    for (const Entry& entry : entries_) {
        if (entry.file == path) {
            return entry.name;
        }
    }
    return {};
}

} // namespace starbench::app
