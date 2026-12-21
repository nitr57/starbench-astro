// SPDX-License-Identifier: GPL-3.0-or-later

// What the tools of the MCP server (mcp_tools.h) see of the program: the open images with their
// sessions, opening and closing images, the log, the compute devices and the thread pool. A
// small interface, so that the tools can be driven without sockets; MainWindowWorkspace is the
// program's implementation over the main window.

#pragma once

#include "integration_run.h"
#include "plate_solve.h"

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/project_file.h>
#include <starbench/star_catalogue.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <any>
#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QThreadPool;

namespace starbench::app {

struct ChannelCombination;
class ComputeDevices;
class ImageSession;
class ImageWindow;
class Log;
class MainWindow;

/// An open image as the tools name it.
struct McpImage {
    /// Number of the image, unique for the run of the program and never given to another image.
    int id = 0;
    ImageSession* session = nullptr;
    /// Whether it is the active image (the one process windows act on).
    bool active = false;
    /// The display function a file of the image saved now records, as File > Save As saves it
    /// from its window (ImageView::display_function_to_save).
    std::optional<DisplayFunction> display_function_to_save;
    /// Whether the window's display stretch takes the channels of a colour image together
    /// (ImageView::link_channels), which render_view follows.
    bool link_channels = true;
    /// The display stretch its window applies to the document's state, as File > Export applies
    /// it "As shown" (ImageView::document_display_stretch); empty when it applies none.
    std::vector<DisplayTransfer> shown_transfers;
    ProjectViewSettings project_view = {};
};

/// How an integration of McpWorkspace::integrate ended: its report and the ids of the images it
/// opened (the integrated image, then its rejection maps), or why there is none.
struct McpIntegrated {
    std::optional<IntegrationReport> report;
    /// How long the run took, in seconds.
    double seconds = 0.0;
    std::vector<int> ids;
    std::optional<Failure> failure;
};

/// How opening a file ended: the id of the image, or why it failed.
struct McpOpened {
    std::optional<int> id;
    QString error;
};

class McpWorkspace {
  public:
    McpWorkspace() = default;
    virtual ~McpWorkspace() = default;
    McpWorkspace(const McpWorkspace&) = delete;
    McpWorkspace& operator=(const McpWorkspace&) = delete;
    McpWorkspace(McpWorkspace&&) = delete;
    McpWorkspace& operator=(McpWorkspace&&) = delete;

    /// The open images, in the order they were opened.
    [[nodiscard]] virtual std::vector<McpImage> images() = 0;
    /// Opens an image of a file (an absolute path; image counted from 0, LoadOptions::image) as
    /// the user's File › Open opens each; done is called on the GUI thread when it is open or
    /// has failed.
    virtual void open(const QString& path, std::size_t image,
                      std::function<void(McpOpened)> done) = 0;
    /// Closes an image without asking about unsaved changes (the caller has decided).
    virtual void close(int id) = 0;
    /// Renames an image as the user's renaming does (MainWindow::rename_image): returns why the
    /// name was refused, or nothing.
    virtual QString rename(int id, const QString& name) = 0;
    /// Opens a copy of an image as File > Duplicate does (MainWindow::duplicate_image), with
    /// with_history as File > Duplicate with History does; returns the copy's id.
    virtual std::optional<int> duplicate(int id, bool with_history) = 0;
    /// What New Image from Layer reports when it has ended: the new image's id, or nothing and
    /// why.
    using MadeImage = std::function<void(std::optional<int> id, const QString& problem)>;
    /// Opens a new image of a layer of an image as Layer > New Image from Layer does
    /// (MainWindow::new_image_from_layer); done is called on the GUI thread when it has ended. A
    /// workspace without image windows says that it does not offer it.
    virtual void new_image_from_layer(int id, LayerId layer, MadeImage done);
    /// Opens a mask image of an image (mask_images.h): with a process that makes a selection and
    /// its parameters the selection it would make, without them (null) the image's selection as
    /// Selection > Selection as Image does; done is called on the GUI thread when it has ended.
    /// A workspace without image windows says that it does not offer it.
    virtual void new_mask_image(int id, const Process* process, const ParameterSet* parameters,
                                MadeImage done);
    /// What Join Fields reports when it has ended: the ids of the images it opened (the mosaic,
    /// then the maps), or none and why, and the lines of its report.
    using JoinedImages =
        std::function<void(std::vector<int> ids, const QString& text, const QStringList& report)>;
    /// Joins the open images that the parameters of Join Fields name into a new image, as the
    /// Join Fields window does with Make a new image (ChannelCommands::join); done is called on
    /// the GUI thread when it has ended. A workspace without image windows says that it does not
    /// offer it.
    virtual void join_fields(const ParameterSet& parameters, JoinedImages done);
    /// Makes the new images of Pixel Math, LRGB Combination, Dual-Band Separation or Join Fields
    /// with the parameters, as the process window does with the Result that makes new images
    /// (ChannelCommands::make_new_images): from the image with the id, which stays as it is
    /// (none for LRGB Combination and Join Fields), named base where it is not empty. done is
    /// called on the GUI thread when it has ended, with the ids of the images it opened, or none
    /// and why. A workspace without image windows says that it does not offer it.
    virtual void make_new_images(std::optional<int> id, const Process& process,
                                 const ParameterSet& parameters, const QString& base,
                                 JoinedImages done);
    /// What the process that made the new images found, while done of make_new_images runs
    /// (ChannelCommands::new_image_findings); empty otherwise.
    [[nodiscard]] virtual std::any new_image_findings() const { return {}; }
    /// Combines one-channel images into a colour image as Combine of the Combine Channels window
    /// does (ChannelCommands::combine) and opens it, named base where it is not empty; done is
    /// called on the GUI thread when it has ended. A workspace without image windows says that
    /// it does not offer it.
    virtual void combine_channels(ChannelCombination combination, const QString& base,
                                  JoinedImages done);
    [[nodiscard]] virtual Log& log() = 0;
    [[nodiscard]] virtual ComputeDevices& devices() = 0;
    [[nodiscard]] virtual QThreadPool& pool() = 0;
    /// Solves an image as Plate Solve does (PlateSolveCommand::solve); done is called on the GUI
    /// thread when it has ended. A workspace without the star catalogue says so.
    virtual void plate_solve(int id, const PlateSolveJob& job,
                             std::function<void(const PlateSolveOutcome&)> done);
    /// Asks the running plate solve to stop.
    virtual void cancel_plate_solve() {}
    /// The star catalogue as Plate Solve opens it (CatalogueAccess::open: the stored local
    /// catalogue, the cache and online queries as the settings allow), for a run of
    /// Preprocessing; it may be used from any thread while the workspace exists. None for a
    /// workspace without the star catalogue. Throws what opening it throws.
    [[nodiscard]] virtual std::unique_ptr<StarCatalogue> star_catalogue() { return nullptr; }
    /// Integrates image files as the Integration window does (run_integration) on a thread of
    /// the pool and opens what it made as new images (MainWindow::open_integration); done is
    /// called on the GUI thread when it has ended. Setting cancel stops it. A workspace without
    /// image windows says that it does not offer it.
    virtual void integrate(std::vector<std::filesystem::path> frames,
                           const IntegrationOptions& options,
                           std::shared_ptr<std::atomic<bool>> cancel,
                           std::function<void(McpIntegrated)> done);
};

/// The workspace of the main window.
class MainWindowWorkspace : public QObject, public McpWorkspace {
    Q_OBJECT

  public:
    /// pool runs work besides the sessions' own (the renders of render_view).
    MainWindowWorkspace(MainWindow& window, QThreadPool& pool, QObject* parent = nullptr);

    [[nodiscard]] std::vector<McpImage> images() override;
    void open(const QString& path, std::size_t image, std::function<void(McpOpened)> done) override;
    void close(int id) override;
    QString rename(int id, const QString& name) override;
    std::optional<int> duplicate(int id, bool with_history) override;
    void new_image_from_layer(int id, LayerId layer, MadeImage done) override;
    void new_mask_image(int id, const Process* process, const ParameterSet* parameters,
                        MadeImage done) override;
    void join_fields(const ParameterSet& parameters, JoinedImages done) override;
    void make_new_images(std::optional<int> id, const Process& process,
                         const ParameterSet& parameters, const QString& base,
                         JoinedImages done) override;
    [[nodiscard]] std::any new_image_findings() const override;
    void combine_channels(ChannelCombination combination, const QString& base,
                          JoinedImages done) override;
    [[nodiscard]] Log& log() override;
    [[nodiscard]] ComputeDevices& devices() override;
    [[nodiscard]] QThreadPool& pool() override { return pool_; }
    void plate_solve(int id, const PlateSolveJob& job,
                     std::function<void(const PlateSolveOutcome&)> done) override;
    void cancel_plate_solve() override;
    [[nodiscard]] std::unique_ptr<StarCatalogue> star_catalogue() override;
    void integrate(std::vector<std::filesystem::path> frames, const IntegrationOptions& options,
                   std::shared_ptr<std::atomic<bool>> cancel,
                   std::function<void(McpIntegrated)> done) override;

  private:
    /// The id of the window, given now if it has none.
    int id_of(ImageWindow* window);
    /// The open window with the id, or null.
    [[nodiscard]] ImageWindow* window_of(int id) const;
    /// done for ChannelCommands' Joined: the windows as ids.
    [[nodiscard]] std::function<void(std::vector<ImageWindow*>, const QString&, const QStringList&)>
    as_ids(JoinedImages done);
    /// Answers the oldest request of open that waits for the file at path, if one does.
    void answer_open(const QString& path, McpOpened opened);

    MainWindow& window_;
    QThreadPool& pool_;
    std::vector<std::pair<QPointer<ImageWindow>, int>> ids_;
    int next_id_ = 1;
    /// The requests of open that wait, by absolute path, oldest first.
    std::map<QString, std::deque<std::function<void(McpOpened)>>> opening_;
};

} // namespace starbench::app
