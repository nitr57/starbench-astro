// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_workspace.h"

#include "catalogue_settings.h"
#include "channel_commands.h"
#include "channel_dialog.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mask_images.h"
#include "selection_menu.h"
#include "source_texts.h"

#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace starbench::app {

void McpWorkspace::plate_solve(int /*id*/, const PlateSolveJob& /*job*/,
                               std::function<void(const PlateSolveOutcome&)> done) {
    PlateSolveOutcome outcome;
    outcome.message = QStringLiteral("Plate solving is not offered here.");
    done(outcome);
}

void McpWorkspace::new_image_from_layer(int /*id*/, LayerId /*layer*/, MadeImage done) {
    done(std::nullopt, QStringLiteral("New images of layers are not offered here."));
}

void MainWindowWorkspace::new_image_from_layer(int id, LayerId layer, MadeImage done) {
    ImageWindow* window = window_of(id);
    if (window == nullptr) {
        done(std::nullopt, QStringLiteral("There is no image %1.").arg(id));
        return;
    }
    const QPointer<MainWindowWorkspace> guarded(this);
    window_.new_image_from_layer(
        window, layer,
        [guarded, done = std::move(done)](ImageWindow* made, const QString& problem) {
            if (made == nullptr || guarded == nullptr) {
                done(std::nullopt, problem);
                return;
            }
            done(guarded->id_of(made), QString());
        });
}

void McpWorkspace::new_mask_image(int /*id*/, const Process* /*process*/,
                                  const ParameterSet* /*parameters*/, MadeImage done) {
    done(std::nullopt, QStringLiteral("Mask images are not offered here."));
}

void MainWindowWorkspace::new_mask_image(int id, const Process* process,
                                         const ParameterSet* parameters, MadeImage done) {
    ImageWindow* window = window_of(id);
    if (window == nullptr) {
        done(std::nullopt, QStringLiteral("There is no image %1.").arg(id));
        return;
    }
    const QPointer<MainWindowWorkspace> guarded(this);
    auto made = [guarded, done = std::move(done)](ImageWindow* opened, const QString& problem) {
        if (opened == nullptr || guarded == nullptr) {
            done(std::nullopt, problem);
            return;
        }
        done(guarded->id_of(opened), QString());
    };
    MaskImages& masks = window_.selection_menu().mask_images();
    if (process != nullptr && parameters != nullptr) {
        masks.make_mask_image(window->session(), *process, *parameters, std::move(made));
    } else {
        masks.selection_as_image(window->session(), std::move(made));
    }
}

void McpWorkspace::join_fields(const ParameterSet& /*parameters*/, JoinedImages done) {
    done({}, QStringLiteral("Join Fields is not offered here."), {});
}

std::function<void(std::vector<ImageWindow*>, const QString&, const QStringList&)>
MainWindowWorkspace::as_ids(JoinedImages done) {
    const QPointer<MainWindowWorkspace> guarded(this);
    return [guarded, done = std::move(done)](const std::vector<ImageWindow*>& opened,
                                             const QString& text, const QStringList& report) {
        std::vector<int> ids;
        if (guarded != nullptr) {
            for (ImageWindow* window : opened) {
                ids.push_back(guarded->id_of(window));
            }
        }
        done(std::move(ids), text, report);
    };
}

void MainWindowWorkspace::join_fields(const ParameterSet& parameters, JoinedImages done) {
    window_.channel_commands().join(parameters, as_ids(std::move(done)), QString(),
                                    SourceTexts::active());
}

void McpWorkspace::make_new_images(std::optional<int> /*id*/, const Process& /*process*/,
                                   const ParameterSet& /*parameters*/, const QString& /*base*/,
                                   JoinedImages done) {
    done({}, QStringLiteral("New images of processes are not offered here."), {});
}

void MainWindowWorkspace::make_new_images(std::optional<int> id, const Process& process,
                                          const ParameterSet& parameters, const QString& base,
                                          JoinedImages done) {
    ImageWindow* window = id ? window_of(*id) : nullptr;
    if (id && window == nullptr) {
        done({}, QStringLiteral("There is no image %1.").arg(*id), {});
        return;
    }
    window_.channel_commands().make_new_images(window != nullptr ? &window->session() : nullptr,
                                               process, parameters, base, SourceTexts::active(),
                                               as_ids(std::move(done)));
}

std::any MainWindowWorkspace::new_image_findings() const {
    return window_.channel_commands().new_image_findings();
}

void McpWorkspace::combine_channels(ChannelCombination /*combination*/, const QString& /*base*/,
                                    JoinedImages done) {
    done({}, QStringLiteral("Combining channels is not offered here."), {});
}

void MainWindowWorkspace::combine_channels(ChannelCombination combination, const QString& base,
                                           JoinedImages done) {
    window_.channel_commands().combine(std::move(combination), base, SourceTexts::active(),
                                       as_ids(std::move(done)));
}

void MainWindowWorkspace::plate_solve(int id, const PlateSolveJob& job,
                                      std::function<void(const PlateSolveOutcome&)> done) {
    ImageWindow* window = window_of(id);
    if (window == nullptr) {
        PlateSolveOutcome outcome;
        outcome.message = QStringLiteral("The image was closed.");
        done(outcome);
        return;
    }
    window_.plate_solve().solve(window->session(), job, std::move(done));
}

void MainWindowWorkspace::cancel_plate_solve() { window_.plate_solve().cancel(); }

std::unique_ptr<StarCatalogue> MainWindowWorkspace::star_catalogue() {
    return window_.plate_solve().access().open();
}

void McpWorkspace::integrate(std::vector<std::filesystem::path> /*frames*/,
                             const IntegrationOptions& /*options*/,
                             std::shared_ptr<std::atomic<bool>> /*cancel*/,
                             std::function<void(McpIntegrated)> done) {
    McpIntegrated outcome;
    outcome.failure =
        Failure{Failure::Kind::failed, QStringLiteral("Integration is not offered here.")};
    done(std::move(outcome));
}

void MainWindowWorkspace::integrate(std::vector<std::filesystem::path> frames,
                                    const IntegrationOptions& options,
                                    std::shared_ptr<std::atomic<bool>> cancel,
                                    std::function<void(McpIntegrated)> done) {
    // On the device of the Device menu, as the Integration window runs it.
    IntegrationDevice device{window_.devices().current(), window_.devices().pool()};
    run_integration(
        pool_, this, std::move(frames), options, std::move(cancel),
        [this, done = std::move(done)](IntegrationOutcome outcome) {
            McpIntegrated integrated;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                integrated.failure = std::move(*failure);
                done(std::move(integrated));
                return;
            }
            IntegratedDocuments& made = *std::get<std::shared_ptr<IntegratedDocuments>>(outcome);
            integrated.report = made.report;
            integrated.seconds = made.seconds;
            for (ImageWindow* opened : window_.open_integration(made)) {
                integrated.ids.push_back(id_of(opened));
            }
            done(std::move(integrated));
        },
        {}, {}, std::move(device));
}

MainWindowWorkspace::MainWindowWorkspace(MainWindow& window, QThreadPool& pool, QObject* parent)
    : QObject(parent), window_(window), pool_(pool) {
    // Ids follow the order in which images open, also those the user opens.
    connect(&window_, &MainWindow::image_opened, this, [this](ImageWindow* opened) {
        const int id = id_of(opened);
        const QString path = opened->session().file_path();
        if (!path.isEmpty()) {
            answer_open(path, McpOpened{id, {}});
        }
    });
    connect(&window_, &MainWindow::open_failed, this,
            [this](const QString& failed, const QString& message) {
                answer_open(failed, McpOpened{std::nullopt, message});
            });
}

int MainWindowWorkspace::id_of(ImageWindow* window) {
    std::erase_if(ids_, [](const auto& entry) { return entry.first.isNull(); });
    const auto found = std::find_if(ids_.begin(), ids_.end(),
                                    [&](const auto& entry) { return entry.first == window; });
    if (found != ids_.end()) {
        return found->second;
    }
    ids_.emplace_back(window, next_id_);
    return next_id_++;
}

std::vector<McpImage> MainWindowWorkspace::images() {
    const ImageWindow* active = window_.active_image_window();
    std::vector<McpImage> result;
    for (ImageWindow* window : window_.image_windows()) {
        result.push_back(McpImage{id_of(window), &window->session(), window == active,
                                  window->view().display_function_to_save(),
                                  window->view().link_channels(),
                                  window->view().document_display_stretch().transfers,
                                  window->view().project_view_settings()});
    }
    std::sort(result.begin(), result.end(),
              [](const McpImage& a, const McpImage& b) { return a.id < b.id; });
    return result;
}

void MainWindowWorkspace::open(const QString& path, std::size_t image,
                               std::function<void(McpOpened)> done) {
    // The main window makes the path absolute the same way.
    const QString absolute = QFileInfo(QDir::cleanPath(path)).absoluteFilePath();
    // Each open of the path answers one request, the oldest waiting: two requests for the same
    // path get a window each.
    opening_[absolute].push_back(std::move(done));
    window_.open_file_image(absolute, image);
}

void MainWindowWorkspace::answer_open(const QString& path, McpOpened opened) {
    const auto found = opening_.find(path);
    if (found == opening_.end()) {
        return;
    }
    std::function<void(McpOpened)> done = std::move(found->second.front());
    found->second.pop_front();
    if (found->second.empty()) {
        opening_.erase(found);
    }
    done(std::move(opened));
}

ImageWindow* MainWindowWorkspace::window_of(int id) const {
    for (const auto& [window, number] : ids_) {
        if (number == id && window != nullptr) {
            return window;
        }
    }
    return nullptr;
}

QString MainWindowWorkspace::rename(int id, const QString& name) {
    ImageWindow* window = window_of(id);
    // The reasons the window gives are the server's texts (source_texts.h).
    const SourceTexts texts(SourceTexts::active(), SourceTexts::Reach::everywhere);
    return window != nullptr ? window_.rename_image(window, name)
                             : QStringLiteral("There is no image %1.").arg(id);
}

std::optional<int> MainWindowWorkspace::duplicate(int id, bool with_history) {
    ImageWindow* window = window_of(id);
    if (window == nullptr) {
        return std::nullopt;
    }
    // The copy's windows and panels, its history panel's first row among them, show in the
    // user's language; the answer is the server's.
    const TranslatedTexts translated;
    ImageWindow* copy = window_.duplicate_image(window, std::nullopt, with_history);
    return copy != nullptr ? std::optional<int>(id_of(copy)) : std::nullopt;
}

void MainWindowWorkspace::close(int id) {
    for (const auto& [window, number] : ids_) {
        if (number == id && window != nullptr) {
            const bool confirm = window_.confirms_discard();
            window_.set_confirm_discard(false);
            window_.close_image_window(window);
            window_.set_confirm_discard(confirm);
            return;
        }
    }
}

Log& MainWindowWorkspace::log() { return window_.log(); }

ComputeDevices& MainWindowWorkspace::devices() { return window_.devices(); }

} // namespace starbench::app
