// SPDX-License-Identifier: GPL-3.0-or-later

// A workspace holds references to saved images. Only the active one becomes a document on
// opening. Other windows keep a small picture and their view and pinned processes until needed.

#include "main_window.h"

#include "display_stretch_window.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "panel_dock.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "status_line.h"

#include <starbench/image_io.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace starbench::app {

using namespace Qt::StringLiterals;

namespace {

constexpr int preview_side = 128;
constexpr int max_images = 256;
constexpr int max_processes = 64;
constexpr int max_bytes = 32 * 1024 * 1024;

QJsonArray frame_data(const QRect& rect) {
    return {rect.x(), rect.y(), rect.width(), rect.height()};
}

QRect read_frame(QJsonValue data) {
    const auto a = data.toArray();
    if (a.size() != 4)
        return {};
    const int x = a[0].toInt(100001);
    const int y = a[1].toInt(100001);
    const int w = a[2].toInt();
    const int h = a[3].toInt();
    if (x < -100000 || x > 100000 || y < -100000 || y > 100000 || w < 1 || h < 1 || w > 16384 ||
        h > 16384)
        return {};
    return {x, y, w, h};
}

QRect normal_frame(QMdiSubWindow& sub) {
    const auto normal = sub.normalGeometry();
    return (sub.isMinimized() || sub.isMaximized()) && normal.isValid() ? normal : sub.geometry();
}

QRect reachable(QRect frame, const QWidget& viewport) {
    frame.moveLeft(std::clamp(frame.x(), 0, std::max(0, viewport.width() - 80)));
    frame.moveTop(std::clamp(frame.y(), 0, std::max(0, viewport.height() - 40)));
    return frame;
}

// Fixed, bounded raw RGB avoids running image decoders on embedded data.
QJsonObject thumbnail(ImageWindow& window) {
    // Sample the saved document even when a temporary process preview is on screen.
    // Keep the work on the GUI thread proportional to the preview size.
    ImageView::Thumbnail small;
    small.image = window.session().image();
    const auto width = small.image->width();
    const auto height = small.image->height();
    const auto stride = 1 + (std::max(width, height) - 1) / (4 * preview_side);
    if (stride > 1) {
        const auto grid = block_grid(width, height, stride);
        small.image = std::make_shared<Image>(pick_pixels(*small.image, grid.columns, grid.rows));
    }
    small.transfers = window.view().document_display_stretch().transfers;
    small.size = ImageView::thumbnail_size({static_cast<int>(width), static_cast<int>(height)},
                                           preview_side);
    small.scale = std::min(small.size.width() / static_cast<double>(small.image->width()),
                           small.size.height() / static_cast<double>(small.image->height()));
    const QImage image = small.render().convertToFormat(QImage::Format_RGB888);
    QByteArray bytes;
    for (int y = 0; y < image.height(); ++y)
        bytes.append(reinterpret_cast<const char*>(image.constScanLine(y)), 3 * image.width());
    return {{"width"_L1, image.width()},
            {"height"_L1, image.height()},
            {"rgb"_L1, QString::fromLatin1(bytes.toBase64())}};
}

QJsonObject stretch_settings(const ImageView& view) {
    const auto parameters = display_stretch_parameters(view.display_stretch_choice());
    QJsonObject data;
    for (const auto& entry : parameters.declaration().parameters)
        data.insert(to_qstring(entry.identifier), to_qstring(parameters.to_text(entry.identifier)));
    return data;
}

std::optional<DisplayStretchChoice> read_stretch(const QJsonObject& image) {
    const auto data = image.value("display"_L1).toObject();
    ParameterSet parameters(display_stretch_declaration());
    try {
        for (const auto& entry : parameters.declaration().parameters) {
            const auto value = data.value(to_qstring(entry.identifier));
            if (!value.isString())
                return {};
            parameters.set_from_text(entry.identifier, value.toString().toStdString());
        }
    } catch (const ParameterError&) {
        return {};
    }
    auto choice = display_stretch_choice_of(parameters);
    choice.on = image.value("stretch"_L1).toBool();
    return choice;
}

QImage read_thumbnail(const QJsonObject& data) {
    const int w = data.value("width"_L1).toInt();
    const int h = data.value("height"_L1).toInt();
    if (w < 1 || h < 1 || w > preview_side || h > preview_side)
        return {};
    const QByteArray bytes = QByteArray::fromBase64(data.value("rgb"_L1).toString().toLatin1());
    if (bytes.size() != 3 * w * h)
        return {};
    return QImage(reinterpret_cast<const uchar*>(bytes.constData()), w, h, 3 * w,
                  QImage::Format_RGB888)
        .copy();
}

bool current_file(const QJsonObject& image) {
    const QString path = image.value("path"_L1).toString();
    return QFileInfo(path).isFile() &&
           file_identity(to_path(path)) == image.value("identity"_L1).toString().toStdString();
}

QJsonObject image_data(ImageWindow& window) {
    const ImageSession& session = window.session();
    auto& view = window.view();
    const auto centre = view.image_point_at(QRectF(view.rect()).center());
    return {{"name"_L1, session.name()},
            {"chosen"_L1, session.name_chosen()},
            {"path"_L1, QFileInfo(session.file_path()).absoluteFilePath()},
            {"identity"_L1, QString::fromStdString(*session.saved_identity())},
            {"index"_L1,
             session.file_image_count() > 1 ? session.property("file_image_index").toInt() : 0},
            {"picture"_L1, session.file_contents() == FileContents::unread_project},
            {"project"_L1, session.file_contents() == FileContents::project},
            {"layersChosen"_L1, session.property("file_layers_chosen").toBool()},
            {"scaled"_L1, session.property("file_data_numbers_scaled").toBool()},
            {"scale"_L1, view.scale()},
            {"fit"_L1, static_cast<int>(view.fit())},
            {"x"_L1, centre.x()},
            {"y"_L1, centre.y()},
            {"stretch"_L1, view.display_stretch()},
            {"display"_L1, stretch_settings(view)},
            {"preview"_L1, thumbnail(window)}};
}

struct WindowSettings {
    ProcessIcon icon;
    QJsonObject data;
};

struct Workspace {
    QJsonArray images;
    QString active;
    QByteArray panels;
    QJsonArray folded;
    bool locked = false;
    std::vector<ProcessIcon> icons;
    std::vector<WindowSettings> windows;
    /// The format version of its process icons where it is newer than this build's
    /// (ProcessIconReading::newer_version).
    QString newer_icons;
};

std::optional<Workspace> read_workspace(const QByteArray& bytes) {
    if (bytes.size() > max_bytes)
        return {};
    const auto root = QJsonDocument::fromJson(bytes).object();
    if (root.value("format"_L1).toString() != "starbench-workspace"_L1 ||
        root.value("version"_L1).toInt() != 1 || !root.value("images"_L1).isArray() ||
        !root.value("windows"_L1).isArray() || !root.value("active"_L1).isString())
        return {};
    Workspace result;
    result.images = root.value("images"_L1).toArray();
    result.active = root.value("active"_L1).toString();
    result.folded = root.value("folded"_L1).toArray();
    result.locked = root.value("locked"_L1).toBool();
    result.panels = QByteArray::fromBase64(root.value("panels"_L1).toString().toLatin1());
    QMainWindow probe;
    if (result.images.size() > max_images || result.panels.size() > 1024 * 1024 ||
        !probe.restoreState(result.panels))
        return {};
    QStringList names;
    for (const auto& value : result.images) {
        const auto image = value.toObject();
        const auto name = image.value("name"_L1).toString();
        const auto path = image.value("path"_L1).toString();
        const int fit = image.value("fit"_L1).toInt(-1);
        const auto scale = image.value("scale"_L1).toDouble();
        if (name.trimmed().isEmpty() || name.size() > 4096 ||
            names.contains(name, Qt::CaseInsensitive) || !QDir::isAbsolutePath(path) ||
            path.contains(QChar::Null) || !format_from_extension(to_path(path)) ||
            image.value("identity"_L1).toString().isEmpty() ||
            image.value("index"_L1).toInt(-1) < 0 || scale <= 0 || scale > 100000 || fit < 0 ||
            fit > static_cast<int>(ImageView::Fit::whole_ratio) ||
            std::abs(image.value("x"_L1).toDouble(1e12)) > 1e10 ||
            std::abs(image.value("y"_L1).toDouble(1e12)) > 1e10 ||
            !read_frame(image.value("frame"_L1)).isValid() || !read_stretch(image) ||
            read_thumbnail(image.value("preview"_L1).toObject()).isNull())
            return {};
        names << name;
    }
    if (!result.active.isEmpty() && !names.contains(result.active))
        return {};
    const auto icons = [](const QJsonValue& value) {
        return read_process_icons(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    };
    auto collection = icons(root.value("icons"_L1));
    if (!collection.error.isEmpty() || !collection.problems.isEmpty())
        return {};
    result.icons = std::move(collection.icons);
    result.newer_icons = collection.newer_version;
    const auto windows = root.value("windows"_L1).toArray();
    if (windows.size() > max_processes)
        return {};
    for (const auto& value : windows) {
        const auto data = value.toObject();
        auto settings = icons(data.value("settings"_L1));
        const auto target = data.value("target"_L1).toString();
        if (data.contains("layer"_L1) &&
            (target.isEmpty() || !data.value("layer"_L1).toString().toULongLong()))
            return {};
        if (!settings.error.isEmpty() || !settings.problems.isEmpty() ||
            settings.icons.size() != 1 || !settings.icons.front().process ||
            !read_frame(data.value("frame"_L1)).isValid() ||
            (!target.isEmpty() && !names.contains(target)))
            return {};
        if (result.newer_icons.isEmpty())
            result.newer_icons = settings.newer_version;
        result.windows.push_back({std::move(settings.icons.front()), data});
    }
    return result;
}

void show_process(MainWindow& main, const WindowSettings& setting, QPoint origin) {
    const auto& data = setting.data;
    const auto layer = data.value("layer"_L1).toString().toULongLong();
    ProcessWindow* window = nullptr;
    if (layer != 0) {
        if (auto* image = main.active_image_window()) {
            const auto& document = image->session().document();
            const auto id = static_cast<LayerId>(layer);
            if (document.contains(id) && document.layer(id).kind() == LayerKind::adjustment &&
                document.layer(id).process() == setting.icon.process)
                window = main.open_adjustment_window(image->session(), id);
        }
        if (!window)
            return;
    } else {
        window = main.open_process_window(*setting.icon.process);
        if (!window)
            return;
        ProcessIconWorkspace::load_into(*window, setting.icon);
        window->set_new_image(data.value("new"_L1).toBool());
        window->set_all_layers(data.value("all"_L1).toBool());
        if (!data.value("target"_L1).toString().isEmpty())
            window->set_pinned(true);
    }
    if (auto* frame = main.floating_window_of(window)) {
        window->use_chosen_size();
        const auto place = read_frame(data.value("frame"_L1)).translated(origin);
        const auto position = FloatingProcessWindow::onto_screen(place, main.screen());
        if (frame->held() && !frame->lies_within_workspace(position, true))
            frame->float_free();
        frame->set_frame(position);
        if (!frame->held() && frame->lies_within_workspace(position, true))
            frame->hold();
    }
    if (data.value("minimised"_L1).toBool())
        main.minimise_process_window(window);
}

} // namespace

class WorkspacePreview final : public QWidget {
  public:
    explicit WorkspacePreview(QJsonObject image) : data(std::move(image)) {
        setObjectName("workspace_preview"_L1);
        setWindowTitle(data.value("name"_L1).toString());
        auto* layout = new QVBoxLayout(this);
        auto* picture = new QLabel(this);
        picture->setPixmap(QPixmap::fromImage(read_thumbnail(data.value("preview"_L1).toObject())));
        picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        picture->setAlignment(Qt::AlignCenter);
        layout->addWidget(picture, 1);
        load = new QPushButton(MainWindow::tr("Load Image"), this);
        load->setObjectName("load_workspace_image"_L1);
        load->setToolTip(data.value("path"_L1).toString());
        layout->addWidget(load, 0, Qt::AlignHCenter);
    }
    QJsonObject data;
    QPushButton* load;
    std::vector<WindowSettings> pinned;
};

QList<QMdiSubWindow*> MainWindow::workspace_previews() const {
    auto windows = workspace_->subWindowList();
    windows.removeIf([](QMdiSubWindow* sub) {
        return !dynamic_cast<WorkspacePreview*>(sub->widget()) || sub->isHidden();
    });
    return windows;
}

bool MainWindow::workspace_empty() const {
    return workspace_path_.isEmpty() && !opening_ && workspace_->subWindowList().isEmpty() &&
           floating_.empty() && !icons_->running();
}

bool MainWindow::confirm_workspace_icons() {
    return !icons_->icons().workspace_modified() ||
           QMessageBox::question(
               this, tr("Close Workspace"),
               tr("Discard the process icon changes since the workspace was saved?"),
               QMessageBox::Discard | QMessageBox::Cancel,
               QMessageBox::Cancel) == QMessageBox::Discard;
}

bool MainWindow::close_workspace() {
    if (opening_ || icons_->running())
        return false;
    // A bound editor may still be waiting for its settle timer. The session is not
    // marked as modified until the editor stores the change in its adjustment layer.
    for (const auto* process : process_windows()) {
        if (process->change_pending())
            return false;
    }
    for (const auto* window : image_windows()) {
        if (window->session().busy() ||
            window->session().closing_loss() != ImageSession::ClosingLoss::nothing)
            return false;
    }
    // Other tools may hold independent work (for instance a batch of frames).
    std::vector<QPointer<QWidget>> frames;
    for (const auto& frame : floating_) {
        if (frame && frame->contents()) {
            if (!frame->process_window())
                return false;
            frames.emplace_back(frame.data());
        }
    }
    for (auto* sub : workspace_->subWindowList()) {
        if (qobject_cast<FloatingProcessWindow*>(sub->widget()))
            continue;
        if (!qobject_cast<ImageWindow*>(sub->widget()) &&
            !qobject_cast<ProcessWindow*>(sub->widget()) &&
            !dynamic_cast<WorkspacePreview*>(sub->widget()))
            return false;
        frames.emplace_back(sub);
    }
    // Remove old sessions before looking up names and process targets in the next workspace.
    for (auto& frame : frames) {
        if (frame && !frame->close())
            return false;
        if (frame)
            QCoreApplication::sendPostedEvents(frame.data(), QEvent::DeferredDelete);
    }
    set_active_image(nullptr);
    icons_->icons().leave_workspace();
    workspace_path_.clear();
    workspace_identity_.reset();
    workspace_newer_icons_.clear();
    emit workspace_changed();
    return true;
}

QString MainWindow::save_workspace(const QString& path) {
    const auto destination = QFileInfo(path).absoluteFilePath();
    if (!destination.endsWith(".sbworkspace"_L1, Qt::CaseInsensitive))
        return tr("Choose a file ending in .sbworkspace.");
    if (opening_ || icons_->running())
        return tr("Wait until the images and processes have finished.");
    const auto before = file_identity(to_path(destination));
    if (destination == workspace_path_ && (!before || before != workspace_identity_))
        return tr("The workspace has changed on disk. Save it under another name.");
    QJsonArray images;
    QJsonArray windows;
    for (auto* sub : workspace_->subWindowList(QMdiArea::StackingOrder)) {
        if (sub->isHidden())
            continue;
        QJsonObject record;
        if (auto* image = qobject_cast<ImageWindow*>(sub->widget())) {
            const auto& session = image->session();
            if (session.closing_loss() == ImageSession::ClosingLoss::more_than_picture)
                return tr("Save “%1” as a Starbench project first. Its file holds only the "
                          "picture, not the steps and layers, and a workspace only refers to "
                          "saved files.")
                    .arg(session.name());
            if (session.modified() || session.busy() || session.file_path().isEmpty())
                return tr("Save “%1” first. A workspace only refers to saved files.")
                    .arg(session.name());
            if (!session.saved_identity())
                return tr("Cannot verify the saved file for “%1”.").arg(session.name());
            record = image_data(*image);
        } else if (auto* preview = dynamic_cast<WorkspacePreview*>(sub->widget())) {
            record = preview->data;
            for (const auto& setting : preview->pinned)
                windows.append(setting.data);
        } else {
            continue;
        }
        if (!current_file(record))
            return tr("The file for “%1” is missing or has changed. Check it before saving the "
                      "workspace.")
                .arg(record.value("name"_L1).toString());
        record.insert("frame"_L1, frame_data(normal_frame(*sub)));
        record.insert("maximised"_L1, sub->isMaximized());
        record.insert("minimised"_L1, sub->isMinimized());
        images.append(record);
        if (images.size() > max_images)
            return tr("A workspace can hold up to %1 images.").arg(max_images);
    }
    for (auto* process : process_windows()) {
        if (process->change_pending())
            return tr("Wait until the images and processes have finished.");
        const auto icon = process->keep_button()->icon();
        const auto settings = write_process_icons_within_limits({&icon, 1});
        if (!settings.refusal.isEmpty())
            return settings.refusal;
        const auto* floating = floating_window_of(process);
        QRect frame =
            floating ? floating->frame() : process->property("starbench_floating_frame").toRect();
        frame.translate(-workspace_on_desktop().topLeft());
        QJsonObject entry{{"settings"_L1, QJsonDocument::fromJson(settings.text).object()},
                          {"frame"_L1, frame_data(frame)},
                          {"minimised"_L1, !floating},
                          {"new"_L1, process->makes_new_image()},
                          {"all"_L1, process->all_layers()}};
        if ((process->pinned() || process->adjustment_layer()) && process->target())
            entry.insert("target"_L1, process->target()->name());
        if (const auto layer = process->adjustment_layer())
            entry.insert("layer"_L1, QString::number(static_cast<qulonglong>(*layer)));
        windows.append(entry);
    }
    if (windows.size() > max_processes)
        return tr("A workspace can hold up to %1 process windows.").arg(max_processes);
    std::vector<ProcessIcon> collection;
    for (const auto& entry : icons_->icons().entries())
        collection.push_back(entry.icon);
    const auto encoded = write_process_icons_within_limits(collection);
    if (!encoded.refusal.isEmpty())
        return encoded.refusal;
    QJsonArray folded;
    for (const auto* dock : arrangement_->docks()) {
        if (dock->folded())
            folded.append(dock->objectName());
    }
    const QJsonObject root{
        {"format"_L1, "starbench-workspace"_L1},
        {"version"_L1, 1},
        {"panels"_L1, QString::fromLatin1(saveState().toBase64())},
        {"folded"_L1, folded},
        {"locked"_L1, arrangement_->locked()},
        {"images"_L1, images},
        {"windows"_L1, windows},
        {"active"_L1, active_image_ ? active_image_->session().name() : QString()},
        {"icons"_L1, QJsonDocument::fromJson(encoded.text).object()}};
    const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (!read_workspace(bytes))
        return tr("The workspace is too large or contains settings that cannot be restored.");
    QSaveFile file(destination);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        return file.errorString();
    if (file_identity(to_path(destination)) != before)
        return tr("The workspace changed during saving. Save it under another name.");
    if (!file.commit())
        return file.errorString();
    icons_->icons().enter_workspace();
    workspace_path_ = destination;
    workspace_newer_icons_.clear();
    workspace_identity_ = file_identity(to_path(destination));
    emit workspace_changed();
    status_line_->showMessage(tr("Workspace saved to %1.").arg(destination), 8000);
    return {};
}

QString MainWindow::open_workspace(const QString& path, bool replace) {
    if (!replace && !workspace_empty())
        return tr("Close the current workspace first.");
    const auto source = QFileInfo(path).absoluteFilePath();
    const auto identity = file_identity(to_path(source));
    QFile file(source);
    if (!identity || !QFileInfo(source).isFile() || !file.open(QIODevice::ReadOnly))
        return tr("Could not read the workspace file %1.").arg(source);
    auto state = read_workspace(file.read(max_bytes + 1));
    if (!state || file.error() != QFileDevice::NoError ||
        file_identity(to_path(source)) != identity)
        return tr("The workspace is invalid, too large or uses unsupported settings.");
    if (!workspace_empty() && !close_workspace())
        return tr("Save edited images, finish running tasks and close other tools before switching "
                  "workspaces.");
    workspace_path_ = source;
    workspace_identity_ = identity;
    workspace_newer_icons_ = state->newer_icons;
    arrangement_->set_locked(false);
    // A workspace saved before there was the panel of the process icons does not name it.
    arrangement_->hide_hidden_by_default();
    restoreState(state->panels);
    for (auto* dock : arrangement_->docks())
        dock->set_folded(state->folded.contains(dock->objectName()));
    arrangement_->set_locked(state->locked);
    auto& icons = icons_->icons();
    icons.enter_workspace();
    std::vector<ProcessIcons::Id> old;
    for (const auto& entry : icons.entries())
        old.push_back(entry.id);
    icons.remove(old);
    icons.add_all(std::move(state->icons));
    icons.enter_workspace();

    WorkspacePreview* active = nullptr;
    QStringList missing;
    for (const auto& value : state->images) {
        const auto image = value.toObject();
        auto* preview = new WorkspacePreview(image);
        auto* sub = workspace_->addSubWindow(preview);
        sub->setAttribute(Qt::WA_DeleteOnClose);
        sub->setGeometry(reachable(read_frame(image.value("frame"_L1)), *workspace_->viewport()));
        sub->show();
        if (image.value("minimised"_L1).toBool())
            sub->showMinimized();
        const auto name = image.value("name"_L1).toString();
        if (name == state->active)
            active = preview;
        for (const auto& setting : state->windows) {
            if (setting.data.value("target"_L1).toString() == name)
                preview->pinned.push_back(setting);
        }
        connect(preview->load, &QPushButton::clicked, this,
                [this, preview] { load_workspace_image(*preview); });
        if (!current_file(image)) {
            missing << name;
            preview->load->setText(tr("Locate Image…"));
        }
    }
    for (const auto& setting : state->windows) {
        if (setting.data.value("target"_L1).toString().isEmpty())
            show_process(*this, setting, workspace_on_desktop().topLeft());
    }
    if (active && current_file(active->data))
        load_workspace_image(*active);
    if (!missing.isEmpty()) {
        const auto message =
            tr("Missing or changed files remain as previews: %1.").arg(missing.join(", "_L1));
        log_->warning(message);
        status_line_->showMessage(message, 15000);
    }
    if (!workspace_newer_icons_.isEmpty()) {
        const auto message = tr("%1: %2").arg(QFileInfo(source).fileName(),
                                              newer_icon_file_text(workspace_newer_icons_));
        log_->warning(message);
        status_line_->showMessage(message, 15000);
    }
    emit workspace_changed();
    return {};
}

void MainWindow::load_workspace_image(WorkspacePreview& preview) {
    auto image = preview.data;
    auto path = image.value("path"_L1).toString();
    const bool replacing = !current_file(image);
    if (replacing) {
        QPointer<WorkspacePreview> guard(&preview);
        path = file_dialogs::open_file(this, tr("Locate Missing or Changed Image"), path,
                                       image_files_filter());
        if (!guard || path.isEmpty())
            return;
        if (!preview.pinned.empty() &&
            QMessageBox::question(this, tr("Replace Workspace Image"),
                                  tr("Use the selected file without restoring the process windows "
                                     "pinned to the original?"),
                                  QMessageBox::Yes | QMessageBox::Cancel,
                                  QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        const auto identity = file_identity(to_path(path));
        if (!guard || !identity || !QFileInfo(path).isFile())
            return;
        image.insert("path"_L1, path);
        image.insert("identity"_L1, QString::fromStdString(*identity));
        image.insert("picture"_L1, false);
    }
    preview.load->setEnabled(false);
    OpenRequest request{.image = static_cast<std::size_t>(image.value("index"_L1).toInt()),
                        .as_picture = image.value("picture"_L1).toBool(),
                        .alone = true};
    if (!replacing && image.value("scaled"_L1).isBool())
        request.scale_data_numbers = image.value("scaled"_L1).toBool();
    open_file(path, request,
              [this, guard = QPointer<WorkspacePreview>(&preview), image,
               replacing](Outcome<LoadedImage>& outcome) {
                  if (!guard)
                      return;
                  auto* sub = sub_window_of(guard.data());
                  if (!sub || sub->isHidden())
                      return;
                  guard->load->setEnabled(true);
                  const auto name = image.value("name"_L1).toString();
                  const auto file = image.value("path"_L1).toString();
                  if (std::holds_alternative<Failure>(outcome)) {
                      loaded(outcome, file);
                      return;
                  }
                  auto& result = std::get<LoadedImage>(outcome);
                  if (!current_file(image) ||
                      result.identity != image.value("identity"_L1).toString().toStdString() ||
                      (result.composite_changed &&
                       (replacing || !image.value("layersChosen"_L1).toBool())) ||
                      (!replacing && image.value("project"_L1).toBool() !=
                                         (result.contents == FileContents::project)) ||
                      open_session_named(name)) {
                      const auto message =
                          tr("Check the file and image name for “%1” before loading it.").arg(name);
                      log_->warning(message);
                      status_line_->showMessage(message, 10000);
                      emit open_failed(file, message);
                      return;
                  }
                  const QRect frame = normal_frame(*sub);
                  const bool maximise = sub->isMaximized() || image.value("maximised"_L1).toBool();
                  const bool minimise = sub->isMinimized();
                  const auto pinned =
                      replacing ? std::vector<WindowSettings>{} : std::move(guard->pinned);
                  sub->close();
                  result.from_workspace = true;
                  open_loaded(std::move(result), [&](ImageWindow& window) {
                      window.session().set_name(name, image.value("chosen"_L1).toBool());
                      auto* target = sub_window_of(&window);
                      target->setGeometry(frame);
                      if (maximise)
                          target->showMaximized();
                      auto& view = window.view();
                      view.set_display_stretch_choice(*read_stretch(image));
                      switch (static_cast<ImageView::Fit>(image.value("fit"_L1).toInt())) {
                      case ImageView::Fit::none:
                          view.set_scale_at_centre(image.value("scale"_L1).toDouble());
                          view.center_on(
                              {image.value("x"_L1).toDouble(), image.value("y"_L1).toDouble()});
                          break;
                      case ImageView::Fit::whole:
                          view.zoom_to_fit();
                          break;
                      case ImageView::Fit::whole_ratio:
                          view.zoom_to_whole_ratio_fit();
                          break;
                      }
                      if (minimise)
                          target->showMinimized();
                      for (const auto& setting : pinned)
                          show_process(*this, setting, workspace_on_desktop().topLeft());
                  });
              });
}

} // namespace starbench::app
