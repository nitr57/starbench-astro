// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icon_workspace.h"

#include "command_icons.h"
#include "compute_devices.h"
#include "direct_processes.h"
#include "display_stretch_window.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "licence_dialog.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "plate_solve.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_window.h"
#include "script_processes.h"
#include "settings.h"
#include "status_line.h"

#include <starbench/external_tools.h>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QStatusBar>

#include <algorithm>
#include <memory>
#include <optional>

namespace starbench::app {

namespace {

/// How long a message stays in the status bar, in ms.
constexpr int status_time = 10000;

QString quoted_names(const QStringList& names) {
    QStringList quoted;
    for (const QString& name : names) {
        quoted << QStringLiteral("\"%1\"").arg(name);
    }
    return quoted.join(QStringLiteral(", "));
}

QString file_filter() {
    return ProcessIconWorkspace::tr("Process icons (*.%1)")
        .arg(QString::fromLatin1(process_icon_extension));
}

} // namespace

/// The icons that are applied to one image, one after the other. Each icon with settings runs
/// through a process window of its process (ProcessIconWorkspace::window_for), which owns its
/// step and shows its progress, Cancel and result; an icon without settings is applied by the
/// run itself, the owner of its step. An icon of Plate Solve runs through the window of Plate
/// Solve (PlateSolveCommand::apply_icon), which shows the same and says when it has ended. An
/// icon of Display Stretch sets the display stretch of the image's window and makes no step.
class ProcessIconWorkspace::Run final : public QObject {
  public:
    Run(ProcessIconWorkspace& owner, ImageSession& session, std::vector<ProcessIcon> icons)
        : QObject(&owner), owner_(owner), session_(&session), icons_(std::move(icons)) {
        connect(&session, &ImageSession::step_finished, this,
                [this](QObject* step_owner, const StepResult& result) {
                    // The step of a window closed while it ran ends without its owner: the
                    // first step that ends then is that one, since no other can start before.
                    if ((step_owner != nullptr && step_owner == step_owner_) ||
                        (step_owner == nullptr && owner_closed_)) {
                        owner_closed_ = false;
                        finished(result);
                    }
                });
        connect(&session, &ImageSession::step_refused, this,
                [this](QObject* step_owner, const QString& reason) {
                    if (step_owner != nullptr && step_owner == step_owner_) {
                        fail(reason);
                    }
                });
        connect(&session, &QObject::destroyed, this,
                [this] { fail(ProcessIconWorkspace::tr("The image was closed.")); });
    }

    /// Starts the next icon; returns false if the run ended instead.
    bool step() {
        if (done_ || session_ == nullptr) {
            return false;
        }
        if (session_->following_device()) {
            // The render that follows a new device choice is no step: the icon waits for its
            // end instead of being refused.
            wait_for_session();
            return true;
        }
        owner_closed_ = false;
        disconnect(owner_watch_);
        const ProcessIcon& icon = icons_[next_];
        if (icon.command != nullptr && icon.command->identifier == "display_stretch") {
            // Display Stretch makes no step: it sets how the image's window shows it.
            for (ImageWindow* window : owner_.window_.image_windows()) {
                if (&window->session() == session_) {
                    set_display_stretch_from_icon(*window, icon);
                }
            }
            // It cannot fail: the run has started, and maybe ended, well.
            advance();
            return true;
        }
        if (icon.process == nullptr) {
            // Plate Solve, the one command applied to an image (apply refuses the others): its
            // step is the command's, followed through what it says when it has ended.
            step_owner_ = nullptr;
            const QPointer<Run> run(this);
            const auto ended = [run](const PlateSolveOutcome& outcome) {
                if (run == nullptr) {
                    return;
                }
                if (outcome.applied) {
                    run->advance();
                } else {
                    run->fail(outcome.message);
                }
            };
            owner_.window_.plate_solve().apply_icon(*session_, icon, ended);
            return !done_;
        }
        if (applies_at_once(icon.process->declaration())) {
            step_owner_ = this;
            return session_->apply(this, *icon.process, icon.parameters,
                                   owner_.window_.devices().current()) &&
                   !done_;
        }
        ProcessWindow* window = owner_.window_for(icon, *session_);
        step_owner_ = window;
        if (window->makes_new_image()) {
            // A mask image is no step of the image: the run goes on when the window says that
            // it was made. A window closed before it says so ends the run.
            const QPointer<Run> run(this);
            auto connection = std::make_shared<QMetaObject::Connection>();
            auto closed = std::make_shared<QMetaObject::Connection>();
            *connection = connect(window, &ProcessWindow::new_image_ended, this,
                                  [run, connection, closed](bool made, const QString& text) {
                                      disconnect(*connection);
                                      disconnect(*closed);
                                      if (run == nullptr) {
                                          return;
                                      }
                                      if (made) {
                                          run->advance();
                                      } else {
                                          run->fail(text);
                                      }
                                  });
            *closed = connect(window, &QObject::destroyed, this, [run, connection, closed] {
                disconnect(*connection);
                disconnect(*closed);
                if (run == nullptr) {
                    return;
                }
                // Told once the window has gone.
                QMetaObject::invokeMethod(
                    run.data(),
                    [run] {
                        run->fail(ProcessIconWorkspace::tr(
                            "Its window was closed before it said whether the new image was "
                            "made."));
                    },
                    Qt::QueuedConnection);
            });
            if (!window->apply() && !done_) {
                disconnect(*connection);
                disconnect(*closed);
                fail(window->message_label()->text());
            }
            return !done_;
        }
        // A window closed while its step runs cancels nothing: the run follows the step still,
        // which then ends without its owner.
        owner_watch_ = connect(window, &QObject::destroyed, this, [this] {
            owner_closed_ = session_ != nullptr && session_->busy() && !done_;
        });
        if (!window->apply() && !done_) {
            // Refused by the window itself (its settings do not fit the image): its message line
            // says why.
            fail(window->message_label()->text());
        }
        return !done_;
    }

  private:
    /// Starts the icon that is due once the session is free: after the handlers of the end of
    /// what runs (ImageSession::busy_changed), as the session's own follow-up runs.
    void wait_for_session() {
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection =
            connect(session_, &ImageSession::busy_changed, this, [this, connection](bool busy) {
                if (busy) {
                    return;
                }
                disconnect(*connection);
                QMetaObject::invokeMethod(
                    this, [this] { static_cast<void>(step()); }, Qt::QueuedConnection);
            });
    }

    void finished(const StepResult& result) {
        if (result.kind != StepResult::Kind::applied) {
            fail(result.message);
            return;
        }
        if (next_ + 1 < icons_.size()) {
            // The next icon starts once the window of the step has heard that it ended too (it
            // follows the session after the run does): an icon of its process, or of the other
            // process of its shared window, runs in it then instead of in a second window.
            QMetaObject::invokeMethod(this, [this] { advance(); }, Qt::QueuedConnection);
            return;
        }
        advance();
    }

    /// The icon that ran was applied: the next one starts, or the run has ended.
    void advance() {
        if (done_) {
            return;
        }
        applied_ << icons_[next_].name;
        ++next_;
        if (next_ < icons_.size()) {
            step();
            return;
        }
        done_ = true;
        const QString image = session_ != nullptr ? session_->name() : QString();
        const QString message =
            icons_.size() == 1
                ? ProcessIconWorkspace::tr("The icon \"%1\" was applied to %2.")
                      .arg(icons_.front().name, image)
                : ProcessIconWorkspace::tr("These icons were applied to %1 in order: %2.")
                      .arg(image, quoted_names(applied_));
        owner_.run_ended(this, true, message);
    }

    void fail(const QString& reason) {
        if (done_) {
            return;
        }
        done_ = true;
        const ProcessIcon& icon = icons_[next_];
        const QString label = icon.label();
        const QString image =
            session_ != nullptr ? session_->name() : ProcessIconWorkspace::tr("the image");
        QString message;
        if (icons_.size() == 1) {
            message = ProcessIconWorkspace::tr("The icon \"%1\" (%2) was not applied to %3: %4")
                          .arg(icon.name, label, image, reason);
        } else {
            message = ProcessIconWorkspace::tr(
                          "Step %1 of %2, the icon \"%3\" (%4), was not applied to %5: %6")
                          .arg(next_ + 1)
                          .arg(icons_.size())
                          .arg(icon.name, label, image, reason);
            message += QLatin1Char('\n');
            if (applied_.isEmpty()) {
                message += ProcessIconWorkspace::tr("No icon was applied before it.");
            } else {
                message += ProcessIconWorkspace::tr(
                               "Applied before it, as steps of the history that Edit › Undo takes "
                               "back: %1.")
                               .arg(quoted_names(applied_));
            }
            QStringList left;
            for (std::size_t i = next_ + 1; i < icons_.size(); ++i) {
                left << icons_[i].name;
            }
            if (!left.isEmpty()) {
                message +=
                    QLatin1Char(' ') +
                    ProcessIconWorkspace::tr("Not applied after it: %1.").arg(quoted_names(left));
            }
        }
        owner_.run_ended(this, false, message);
    }

    ProcessIconWorkspace& owner_;
    QPointer<ImageSession> session_;
    /// The owner of the step that runs: the process window, or this run.
    QPointer<QObject> step_owner_;
    /// Whether the window that owns the running step was closed while it ran, and the
    /// connection that tells it.
    bool owner_closed_ = false;
    QMetaObject::Connection owner_watch_;
    std::vector<ProcessIcon> icons_;
    std::size_t next_ = 0;
    QStringList applied_;
    bool done_ = false;
};

ProcessIconWorkspace::ProcessIconWorkspace(MainWindow& window, QMdiArea& workspace)
    : QObject(&window), window_(window), workspace_(workspace) {
    icons_ = new ProcessIcons(this);
    layer_ = new ProcessIconLayer(*icons_, *workspace.viewport());
    workspace.viewport()->installEventFilter(this);
    for (QMdiSubWindow* sub : workspace.subWindowList()) {
        watch(sub);
    }

    load_action_ = new QAction(tr("&Load Process Icons..."), this);
    load_action_->setObjectName(QStringLiteral("load_process_icons"));
    load_action_->setStatusTip(tr("Adds the process icons of a file to the workspace."));
    connect(load_action_, &QAction::triggered, this, &ProcessIconWorkspace::load_with_dialog);
    save_action_ = new QAction(tr("Save Process &Icons..."), this);
    save_action_->setObjectName(QStringLiteral("save_process_icons"));
    save_action_->setStatusTip(
        tr("Saves the selected process icons, or all of them, to a file to keep or share."));
    connect(save_action_, &QAction::triggered, this, [this] { save_with_dialog(false); });
    arrange_action_ = new QAction(tr("&Arrange Process Icons"), this);
    arrange_action_->setObjectName(QStringLiteral("arrange_process_icons"));
    arrange_action_->setStatusTip(
        tr("Puts the process icons in rows at the bottom of the workspace, in their order."));
    connect(arrange_action_, &QAction::triggered, icons_, &ProcessIcons::arrange);
    in_front_action_ = new QAction(tr("Process Icons in &Front"), this);
    in_front_action_->setObjectName(QStringLiteral("process_icons_in_front"));
    in_front_action_->setCheckable(true);
    in_front_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    in_front_action_->setStatusTip(
        tr("Shows the process icons in front of the windows, to reach those the windows cover."));
    connect(in_front_action_, &QAction::toggled, layer_, &ProcessIconLayer::set_in_front);
    connect(layer_, &ProcessIconLayer::in_front_changed, in_front_action_, &QAction::setChecked);

    connect(layer_, &ProcessIconLayer::open_requested, this, &ProcessIconWorkspace::activate);
    connect(layer_, &ProcessIconLayer::background_double_clicked, this,
            &ProcessIconWorkspace::background_double_clicked);
    connect(layer_, &ProcessIconLayer::context_menu_requested, this,
            &ProcessIconWorkspace::show_context_menu);
    connect(layer_, &ProcessIconLayer::files_dropped, this, &ProcessIconWorkspace::load_files);
    // What the icon under the pointer holds is an explanation: it does not wipe out a message.
    connect(layer_, &ProcessIconLayer::hint_changed, this,
            [this](const QString& text) { window_.status_line().set_explanation(layer_, text); });
    connect(icons_, &ProcessIcons::store_failed, this, [this](const QString& message) {
        window_.log().warning(
            tr("The process icons could not be kept for the next start: %1").arg(message));
    });
    connect(icons_, &ProcessIcons::store_kept_aside, this, [this](const QString& path) {
        report(tr("Process icons kept in %1: %2")
                   .arg(QDir::toNativeSeparators(icons_->store_file()),
                        ProcessIcons::tr("The file as it was is kept as %1.")
                            .arg(QDir::toNativeSeparators(path))),
               false);
    });
    // A window that comes to the front, such as a newly opened image, ends the icons' turn in
    // front.
    connect(&workspace, &QMdiArea::subWindowActivated, this, [this](QMdiSubWindow* sub) {
        if (sub != nullptr) {
            layer_->set_in_front(false);
        }
    });
}

ProcessIconWorkspace::~ProcessIconWorkspace() {
    icons_->write_store();
    // The layer shows the icons, which go with this object.
    delete layer_.data();
}

ProcessIconLayer& ProcessIconWorkspace::layer() const { return *layer_; }

void ProcessIconWorkspace::use_store_file(const QString& path) {
    const ProcessIconReading reading = icons_->set_store_file(path);
    const QString shown = QDir::toNativeSeparators(path);
    if (!reading.error.isEmpty()) {
        window_.log().warning(
            tr("The process icons kept in %1 could not be read: %2").arg(shown, reading.error));
    }
    for (const QString& problem : reading.problems) {
        window_.log().warning(tr("Process icons kept in %1: %2").arg(shown, problem));
    }
}

void keep_icons_as_set(ProcessIconWorkspace& workspace, Settings& settings,
                       const QString& store_file) {
    if (settings.keep_process_icons()) {
        workspace.use_store_file(store_file);
    }
    QObject::connect(&settings, &Settings::keep_process_icons_changed, &workspace,
                     [&workspace, store_file](bool kept) {
                         workspace.icons().keep_in_store_file(kept ? store_file : QString());
                     });
}

bool ProcessIconWorkspace::running() const {
    return std::any_of(runs_.begin(), runs_.end(), [](const QPointer<Run>& run) { return run; });
}

QString ProcessIconWorkspace::unique_name(const QString& name) const {
    const auto taken = [this](const QString& candidate) {
        return std::any_of(
            icons_->entries().begin(), icons_->entries().end(),
            [&](const ProcessIcons::Entry& entry) { return entry.icon.name == candidate; });
    };
    if (!taken(name)) {
        return name;
    }
    for (int number = 2;; ++number) {
        const QString candidate = QStringLiteral("%1 %2").arg(name).arg(number);
        if (!taken(candidate)) {
            return candidate;
        }
    }
}

ProcessIcons::Id ProcessIconWorkspace::add_icon(const Process& process,
                                                const ParameterSet& parameters,
                                                const QString& name) {
    return add_icon(ProcessIcon{&process, parameters, name, std::nullopt});
}

ProcessIcons::Id ProcessIconWorkspace::add_icon(ProcessIcon icon) {
    const QString cleaned = clean_icon_name(icon.name);
    icon.name = unique_name(cleaned.isEmpty() ? icon.label() : cleaned);
    icon.position = std::nullopt;
    const ProcessIcons::Id id = icons_->add(std::move(icon));
    const std::vector<ProcessIcons::Id> one{id};
    icons_->set_selection(one);
    layer_->set_current(id);
    return id;
}

ProcessIcons::Id ProcessIconWorkspace::keep(const ProcessWindow& window) {
    // The settings and the window's choices, as the handle carries them in a drag.
    return keep(window.keep_button()->icon());
}

ProcessIcons::Id ProcessIconWorkspace::keep(ProcessIcon icon) {
    const ProcessIcons::Id id = add_icon(std::move(icon));
    window_.statusBar()->showMessage(
        tr("Kept as the process icon \"%1\" on the workspace. View › Process Icons in Front "
           "shows icons that windows cover.")
            .arg(icons_->find(id)->icon.name),
        status_time);
    return id;
}

void ProcessIconWorkspace::load_into(ProcessWindow& window, const ParameterSet& parameters) {
    window.form().set_parameters(parameters);
    window.form().unfold_changed_sections();
}

void ProcessIconWorkspace::load_into(ProcessWindow& window, const ProcessIcon& icon) {
    load_into(window, icon.parameters);
    load_choices(window, icon);
}

void ProcessIconWorkspace::load_choices(ProcessWindow& window, const ProcessIcon& icon) {
    // An icon carries no choice of all layers: the window acts on the active layer.
    window.set_all_layers(false);
    if (QComboBox* removed = window.removed_part_box()) {
        removed->setCurrentIndex(std::max(0, removed->findData(static_cast<int>(icon.removed))));
    }
    window.set_kept_model(icon.model);
    window.set_combination(icon.combination);
    if (icon.process != nullptr && icon.process->declaration().makes_selection) {
        window.set_new_image(icon.mask_image);
    }
}

void ProcessIconWorkspace::activate(ProcessIcons::Id id) {
    // An icon of a process without parameters has nothing to show in a window: opening it
    // applies it, as choosing the process does (direct_processes.h).
    const ProcessIcons::Entry* entry = icons_->find(id);
    if (entry != nullptr && entry->icon.process != nullptr &&
        applies_at_once(entry->icon.process->declaration())) {
        apply_to_active({id});
    } else {
        open_window(id);
    }
}

QWidget* ProcessIconWorkspace::open_window(ProcessIcons::Id id) {
    const ProcessIcons::Entry* entry = icons_->find(id);
    if (entry == nullptr) {
        return nullptr;
    }
    const ProcessIcon icon = entry->icon;
    if (icon.process == nullptr) {
        return open_command(icon);
    }
    ProcessWindow* window = window_.open_process_window(*icon.process);
    load_into(*window, icon);
    window_.start_preview(*window);
    return window;
}

ProcessWindow* ProcessIconWorkspace::open(ProcessIcons::Id id) {
    return qobject_cast<ProcessWindow*>(open_window(id));
}

QWidget* ProcessIconWorkspace::open_command(const ProcessIcon& icon) {
    if (icon.command == nullptr) {
        return nullptr;
    }
    // The one window of the command: if it is open, the icon's settings replace its own.
    const bool open_before = window_.command_window(icon.command->identifier) != nullptr;
    QWidget* contents = window_.open_command_window(icon.command->identifier);
    if (contents != nullptr) {
        load_command(*contents, icon, open_before);
    }
    return contents;
}

bool ProcessIconWorkspace::load_command(QWidget& contents, const ProcessIcon& icon,
                                        bool replacing) {
    auto* target = dynamic_cast<CommandIconWindow*>(&contents);
    if (target == nullptr || icon.command != &target->icon_command()) {
        return false;
    }
    const ProcessIcon before = target->icon();
    IconMissing missing;
    if (!target->load_icon(icon, missing)) {
        report(tr("The settings of the icon \"%1\" were not taken: %2 runs in its window. Wait "
                  "until it has finished, or cancel it.")
                   .arg(icon.name, icon.label()),
               true);
        return false;
    }
    // What the window holds now: the lists and paths the icon does not hold stayed, and the
    // window keeps paths as it shows them.
    const ProcessIcon after = target->icon();
    if (!missing.empty()) {
        QStringList parts;
        if (!missing.fields.isEmpty()) {
            // The paths stay in their fields, where the window names them as problems too.
            parts << tr("The icon \"%1\" names files that are not there. They stay in the fields "
                        "of %2, where others can be chosen:")
                             .arg(icon.name, icon.label()) +
                         QLatin1Char('\n') + missing.fields.join(QLatin1Char('\n'));
        }
        if (!missing.left_out.isEmpty()) {
            parts << tr("The icon \"%1\" names files of the lists of %2 that are not there. They "
                        "were left out; the others were loaded:")
                             .arg(icon.name, icon.label()) +
                         QLatin1Char('\n') + missing.left_out.join(QLatin1Char('\n'));
        }
        if (!missing.marked.isEmpty()) {
            parts << tr("The icon \"%1\" names files of the list of %2 that are not there. They "
                        "stay in the list, marked as not there:")
                             .arg(icon.name, icon.label()) +
                         QLatin1Char('\n') + missing.marked.join(QLatin1Char('\n'));
        }
        report(parts.join(QLatin1Char('\n')), true);
    } else if (replacing &&
               (before.parameters != after.parameters || before.fields != after.fields ||
                before.lists != after.lists || before.paths != after.paths)) {
        window_.statusBar()->showMessage(
            tr("The icon \"%1\" replaced the settings of the open window of %2.")
                .arg(icon.name, icon.label()),
            status_time);
    }
    return true;
}

ProcessWindow* ProcessIconWorkspace::window_for(const ProcessIcon& icon, ImageSession& session) {
    ProcessWindow* window = nullptr;
    // An open window of the process, else one of the shared window that the icon's method takes
    // over (process_catalogue.h, WindowMethod).
    ProcessWindow* shared = nullptr;
    const std::string_view serving = window_process(icon.process->declaration().identifier);
    for (ProcessWindow* open : window_.process_windows()) {
        if (open->adjustment_layer() || open->step_running()) {
            continue;
        }
        if (&open->process() == icon.process) {
            window = open;
            break;
        }
        if (shared == nullptr &&
            window_process(open->process().declaration().identifier) == serving) {
            shared = open;
        }
    }
    // Whether the settings the window had give way to others than they are: of its own process
    // the icon's, of the other process of a shared window any it was given.
    bool replaced = window != nullptr && window->form().parameters() != icon.parameters;
    if (window == nullptr && shared != nullptr) {
        const bool changed = shared->form().parameters() != shared->process().default_parameters();
        window = window_.switch_method(*shared, method_of(*icon.process, icon.parameters));
        replaced = window != nullptr && changed;
    }
    if (window == nullptr) {
        window = window_.open_process_window(*icon.process);
    } else {
        // The settings it had give way to the icon's: the status line says so.
        if (replaced) {
            window_.statusBar()->showMessage(
                tr("The icon \"%1\" runs in the open window of %2, whose settings it replaced.")
                    .arg(icon.name, window->windowTitle()),
                status_time);
        }
        // Held, floating or minimised: in front.
        window_.show_tool_window(window);
    }
    load_into(*window, icon);
    // Fixed on the image the icons run on, whichever image becomes active meanwhile.
    window->set_pinned(false);
    window->set_active_session(&session);
    window->set_pinned(true);
    ImageWindow* active = window_.active_image_window();
    window->set_active_session(active != nullptr ? &active->session() : nullptr);
    return window;
}

bool ProcessIconWorkspace::apply(ImageSession& session, std::vector<ProcessIcon> icons) {
    if (icons.empty()) {
        return false;
    }
    // Icons of commands that work on files are not applied, nor the other icons with them.
    for (const ProcessIcon& icon : icons) {
        if (icon.process != nullptr || icon.command->applies_to_image) {
            continue;
        }
        QString message = tr("The icon \"%1\" (%2) was not applied: %2 works on files, not on an "
                             "image. A double-click on the icon opens its window with its "
                             "settings.")
                              .arg(icon.name, icon.label());
        if (icons.size() > 1) {
            message += QLatin1Char(' ') + tr("No icon was applied.");
        }
        report(message, true);
        emit run_finished(false, message);
        return false;
    }
    // Every licence agreement the icons need is accepted before the first of them runs, so that
    // a run does not stop half-way for one.
    for (const ProcessIcon& icon : icons) {
        if (icon.process == nullptr) {
            continue;
        }
        if (!ask_for_script_approval(&window_, *icon.process)) {
            const QString message =
                tr("The icon \"%1\" (%2) was not applied: its script runs only after you have "
                   "allowed it.")
                    .arg(icon.name, to_qstring(icon.process->declaration().label));
            report(message, true);
            emit run_finished(false, message);
            return false;
        }
        const std::string& tool = icon.process->declaration().external_tool;
        if (tool.empty() || ask_for_licence(&window_, tool) == LicenceAnswer::may_run) {
            continue;
        }
        const QString message =
            tr("The icon \"%1\" (%2) was not applied: %3 runs only after you have accepted its "
               "licence agreement.")
                .arg(icon.name, to_qstring(icon.process->declaration().label),
                     to_qstring(find_external_tool(tool)->name));
        report(message, true);
        emit run_finished(false, message);
        return false;
    }
    auto* run = new Run(*this, session, std::move(icons));
    runs_.emplace_back(run);
    return run->step();
}

bool ProcessIconWorkspace::apply_to_active(const std::vector<ProcessIcons::Id>& ids) {
    ImageWindow* target = window_.active_image_window();
    if (target == nullptr) {
        report(tr("There is no image to apply the process icons to. Open an image first."), true);
        return false;
    }
    return apply(target->session(), icons_->icons(icons_->in_reading_order(ids)));
}

void ProcessIconWorkspace::run_ended(Run* run, bool success, const QString& message) {
    std::erase_if(runs_, [run](const QPointer<Run>& item) { return item == run || !item; });
    run->deleteLater();
    report(message, !success);
    emit run_finished(success, message);
}

void ProcessIconWorkspace::report(const QString& message, bool problem) {
    last_message_ = message;
    if (problem) {
        window_.log().warning(message);
        auto* box = new QMessageBox(QMessageBox::Warning, tr("Process Icons"), message,
                                    QMessageBox::Close, &window_);
        box->setObjectName(QStringLiteral("process_icon_problem"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    } else {
        window_.log().info(message);
    }
    window_.statusBar()->showMessage(QString(message).replace(QLatin1Char('\n'), QLatin1Char(' ')),
                                     status_time);
}

// --- Drops on windows -------------------------------------------------------------------------

namespace {

/// The icons of dragged data, in their order; none if the data carries none.
std::vector<ProcessIcon> dragged_icons(const QMimeData& data) {
    const QString type = QString::fromLatin1(process_icon_mime_type);
    if (!data.hasFormat(type)) {
        return {};
    }
    return read_process_icons(data.data(type)).icons;
}

/// The process of data dragged from the tool panel, or null.
const Process* dragged_process(const QMimeData& data) {
    const QString type = QString::fromLatin1(process_mime_type);
    if (!data.hasFormat(type)) {
        return nullptr;
    }
    const QByteArray identifier = data.data(type);
    return find_process(
        std::string_view(identifier.constData(), static_cast<std::size_t>(identifier.size())));
}

/// The command of data dragged from the tool panel that acts on the active image, or null.
const CatalogueCommand* dragged_image_command(const QMimeData& data) {
    const QString type = QString::fromLatin1(process_mime_type);
    if (!data.hasFormat(type)) {
        return nullptr;
    }
    const QByteArray identifier = data.data(type);
    const CatalogueCommand* command = find_command(
        std::string_view(identifier.constData(), static_cast<std::size_t>(identifier.size())));
    return command != nullptr && command->on_image ? command : nullptr;
}

} // namespace

bool ProcessIconWorkspace::accepts(const QWidget* contents, const QMimeData& data) {
    if (qobject_cast<const ImageWindow*>(contents) != nullptr) {
        return !dragged_icons(data).empty() || dragged_process(data) != nullptr ||
               dragged_image_command(data) != nullptr;
    }
    if (const auto* process_window = qobject_cast<const ProcessWindow*>(contents)) {
        const std::vector<ProcessIcon> icons = dragged_icons(data);
        if (icons.size() != 1 || icons.front().process == nullptr) {
            return false;
        }
        const Process& own = process_window->process();
        if (icons.front().process == &own) {
            return true;
        }
        // An icon of the other process of a shared window changes its method, where it can.
        return window_process(icons.front().process->declaration().identifier) ==
                   window_process(own.declaration().identifier) &&
               !process_window->step_running() && !process_window->adjustment_layer();
    }
    if (const auto* command_window = dynamic_cast<const CommandIconWindow*>(contents)) {
        const std::vector<ProcessIcon> icons = dragged_icons(data);
        return icons.size() == 1 && icons.front().command == &command_window->icon_command();
    }
    return false;
}

bool ProcessIconWorkspace::drop(QWidget* contents, const QMimeData& data) {
    if (!accepts(contents, data)) {
        return false;
    }
    if (auto* image = qobject_cast<ImageWindow*>(contents)) {
        if (const Process* process = dragged_process(data)) {
            window_.activate(image);
            if (applies_at_once(process->declaration())) {
                // Nothing to set: applied to the image it was dropped on.
                window_.direct_processes().apply(*process, image->session());
                return true;
            }
            ProcessWindow* opened = window_.open_process_window(*process);
            opened->set_pinned(true);
            window_.start_preview(*opened);
            return true;
        }
        if (const CatalogueCommand* command = dragged_image_command(data)) {
            window_.open_command_for(*command, *image);
            return true;
        }
        apply(image->session(), dragged_icons(data));
        return true;
    }
    if (auto* process_window = qobject_cast<ProcessWindow*>(contents)) {
        const ProcessIcon icon = dragged_icons(data).front();
        ProcessWindow* target = process_window;
        if (icon.process != &process_window->process()) {
            // The window of the icon's process in its place.
            target =
                window_.switch_method(*process_window, method_of(*icon.process, icon.parameters));
            if (target == nullptr) {
                return false;
            }
        }
        load_into(*target, icon);
        return true;
    }
    if (contents != nullptr) {
        // The window of the icon's command.
        load_command(*contents, dragged_icons(data).front(), true);
        return true;
    }
    return false;
}

void ProcessIconWorkspace::watch_floating(FloatingProcessWindow& window) { watch(&window); }

void ProcessIconWorkspace::watch(QWidget* window) {
    if (window == nullptr || window->property("starbench_icon_drops").toBool()) {
        return;
    }
    window->setProperty("starbench_icon_drops", true);
    window->setAcceptDrops(true);
    window->installEventFilter(this);
}

bool ProcessIconWorkspace::eventFilter(QObject* watched, QEvent* event) {
    if (watched == workspace_.viewport()) {
        if (event->type() == QEvent::ChildPolished) {
            watch(qobject_cast<QMdiSubWindow*>(static_cast<QChildEvent*>(event)->child()));
        }
        return QObject::eventFilter(watched, event);
    }
    // The contents of a window of the workspace, or of a floating process window.
    QWidget* contents = nullptr;
    if (auto* sub = qobject_cast<QMdiSubWindow*>(watched)) {
        contents = sub->widget();
        // A tool window the workspace holds is inside its frame.
        if (auto* frame = qobject_cast<FloatingProcessWindow*>(contents)) {
            contents = frame->contents();
        }
    } else if (auto* floating = qobject_cast<FloatingProcessWindow*>(watched)) {
        contents = floating->contents();
    } else {
        return QObject::eventFilter(watched, event);
    }
    // The button Keep as Icon dragged over its own window: nothing to load there.
    const ProcessIconHandle* handle = ProcessIconHandle::dragged();
    const bool own = handle != nullptr && contents != nullptr && contents->isAncestorOf(handle);
    // Data that is not for these drops, such as an image's name tab (image_drops.h), goes on to
    // the window's other handlers.
    switch (event->type()) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        auto* drag = static_cast<QDragMoveEvent*>(event);
        if (!own && accepts(contents, *drag->mimeData())) {
            drag->setDropAction(Qt::CopyAction);
            drag->accept();
            return true;
        }
        drag->ignore();
        return false;
    }
    case QEvent::Drop: {
        auto* dropped = static_cast<QDropEvent*>(event);
        if (!own && drop(contents, *dropped->mimeData())) {
            dropped->setDropAction(Qt::CopyAction);
            dropped->accept();
            return true;
        }
        dropped->ignore();
        return false;
    }
    default:
        return QObject::eventFilter(watched, event);
    }
}

// --- Menus and files --------------------------------------------------------------------------

QMenu* ProcessIconWorkspace::context_menu(const std::vector<ProcessIcons::Id>& ids,
                                          std::function<void(ProcessIcons::Id)> rename_icon) {
    if (!rename_icon) {
        rename_icon = [this](ProcessIcons::Id id) { layer_->start_rename(id); };
    }
    auto* menu = new QMenu(&window_);
    menu->setObjectName(QStringLiteral("process_icon_menu"));
    ImageWindow* target = window_.active_image_window();
    if (!ids.empty()) {
        // Icons of processes without parameters have no window to open; they are applied. Icons
        // of commands open the window of their command.
        std::vector<ProcessIcons::Id> with_window;
        for (const ProcessIcons::Id id : ids) {
            const ProcessIcons::Entry* entry = icons_->find(id);
            if (entry != nullptr && (entry->icon.process == nullptr ||
                                     !applies_at_once(entry->icon.process->declaration()))) {
                with_window.push_back(id);
            }
        }
        QAction* open_action = nullptr;
        if (!with_window.empty()) {
            open_action =
                menu->addAction(with_window.size() == 1 ? tr("&Open")
                                                        : tr("&Open %n Windows", nullptr,
                                                             static_cast<int>(with_window.size())),
                                this, [this, with_window] {
                                    for (const ProcessIcons::Id id : with_window) {
                                        open(id);
                                    }
                                });
            open_action->setObjectName(QStringLiteral("open_icon"));
            menu->setDefaultAction(open_action);
        }
        // An icon of a command that works on files is not applied to an image.
        const auto command_icon = std::find_if(ids.begin(), ids.end(), [this](auto id) {
            const ProcessIcons::Entry* entry = icons_->find(id);
            return entry != nullptr && entry->icon.process == nullptr &&
                   !entry->icon.command->applies_to_image;
        });
        QString apply_text;
        if (command_icon != ids.end()) {
            apply_text =
                tr("Apply: %1 works on files").arg(icons_->find(*command_icon)->icon.label());
        } else if (target == nullptr) {
            apply_text = tr("Apply: no image is open");
        } else {
            QString name = target->session().name();
            name.replace(QLatin1Char('&'), QStringLiteral("&&"));
            apply_text = ids.size() == 1 ? tr("&Apply to %1").arg(name)
                                         : tr("&Apply %n Selected in Order to %1", nullptr,
                                              static_cast<int>(ids.size()))
                                               .arg(name);
        }
        QAction* apply_action =
            menu->addAction(apply_text, this, [this, ids] { apply_to_active(ids); });
        apply_action->setObjectName(QStringLiteral("apply_icons"));
        apply_action->setEnabled(target != nullptr && command_icon == ids.end());
        if (open_action == nullptr) {
            menu->setDefaultAction(apply_action);
        }
        menu->addSeparator();
        QAction* rename = menu->addAction(
            tr("&Rename"), this,
            [rename_icon = std::move(rename_icon), id = ids.front()] { rename_icon(id); });
        rename->setObjectName(QStringLiteral("rename_icon"));
        rename->setShortcut(QKeySequence(Qt::Key_F2));
        rename->setEnabled(ids.size() == 1);
        QAction* duplicate = menu->addAction(
            tr("D&uplicate"), this, [this, ids] { icons_->set_selection(icons_->duplicate(ids)); });
        duplicate->setObjectName(QStringLiteral("duplicate_icons"));
        duplicate->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
        QAction* remove =
            menu->addAction(tr("&Delete"), this, [this, ids] { icons_->remove(ids); });
        remove->setObjectName(QStringLiteral("delete_icons"));
        remove->setShortcut(QKeySequence(Qt::Key_Delete));
        menu->addSeparator();
        QAction* save = menu->addAction(tr("&Save Selected Icons..."), this,
                                        [this] { save_with_dialog(false); });
        save->setObjectName(QStringLiteral("save_selected_icons"));
    } else {
        QAction* select_all = menu->addAction(tr("Select &All Icons"), this, [this] {
            std::vector<ProcessIcons::Id> all;
            for (const ProcessIcons::Entry& entry : icons_->entries()) {
                all.push_back(entry.id);
            }
            icons_->set_selection(all);
        });
        select_all->setObjectName(QStringLiteral("select_all_icons"));
        select_all->setEnabled(icons_->size() > 0);
        menu->addAction(arrange_action_);
        menu->addAction(in_front_action_);
        menu->addSeparator();
        menu->addAction(load_action_);
        menu->addAction(save_action_);
    }
    return menu;
}

void ProcessIconWorkspace::show_context_menu(QPoint global,
                                             const std::vector<ProcessIcons::Id>& ids) {
    QMenu* menu = context_menu(ids);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(global);
}

void ProcessIconWorkspace::save_with_dialog(bool all) {
    std::vector<ProcessIcons::Id> ids = all ? std::vector<ProcessIcons::Id>{} : icons_->selection();
    if (icons_->size() == 0) {
        report(tr("There are no process icons to save."), true);
        return;
    }
    const auto title = tr("Save Process Icons");
    QString path;
    std::optional<bool> replace;
    for (bool chosen = false; !chosen;) {
        path = file_dialogs::save_file(&window_, title, {}, file_filter(), nullptr, false);
        if (path.isEmpty()) {
            return;
        }
        if (QFileInfo(path).suffix().isEmpty()) {
            path += QLatin1Char('.') + QString::fromLatin1(process_icon_extension);
        }
        replace = file_dialogs::confirm_save(&window_, title, path);
        if (!replace)
            return;
        const QString newer = *replace ? read_process_icon_file(path).newer_version : QString();
        if (newer.isEmpty())
            break;
        QMessageBox question(
            QMessageBox::Warning, title,
            tr("“%1” was written by a newer version of Starbench (format version %2). Saving "
               "here loses what this version does not know of it. Save As lets you keep both "
               "files.")
                .arg(QDir::toNativeSeparators(path), newer),
            QMessageBox::Save | QMessageBox::Cancel, &window_);
        question.setObjectName(QStringLiteral("newer_icon_file"));
        const QAbstractButton* other =
            question.addButton(tr("Save &As..."), QMessageBox::ActionRole);
        question.setDefaultButton(QMessageBox::Cancel);
        question.exec();
        chosen = question.clickedButton() == question.button(QMessageBox::Save);
        if (!chosen && question.clickedButton() != other)
            return;
    }
    const QString error = icons_->save(path, ids, *replace);
    if (!error.isEmpty()) {
        report(tr("The process icons were not saved: %1").arg(error), true);
        return;
    }
    const int count = static_cast<int>(ids.empty() ? icons_->size() : ids.size());
    report(
        tr("%n process icon(s) saved to %1.", nullptr, count).arg(QDir::toNativeSeparators(path)),
        false);
}

void ProcessIconWorkspace::load_with_dialog() {
    const QStringList paths =
        file_dialogs::open_files(&window_, tr("Load Process Icons"), QString(), file_filter());
    load_files(paths);
}

void ProcessIconWorkspace::load_files(const QStringList& paths) {
    std::vector<ProcessIcons::Id> loaded;
    QStringList problems;
    for (const QString& path : paths) {
        const QString shown = QDir::toNativeSeparators(path);
        const std::size_t before = icons_->size();
        const ProcessIconReading reading = icons_->load(path);
        const std::vector<ProcessIcons::Id> ids = icons_->selection();
        if (icons_->size() > before) {
            loaded.insert(loaded.end(), ids.begin(), ids.end());
        }
        if (!reading.error.isEmpty()) {
            problems << tr("%1 was not loaded. %2").arg(shown, reading.error);
            continue;
        }
        window_.log().info(tr("%n process icon(s) loaded from %1.", nullptr,
                              static_cast<int>(reading.icons.size()))
                               .arg(shown));
        for (const QString& problem : reading.problems) {
            problems << tr("%1: %2").arg(shown, problem);
        }
        if (!reading.newer_version.isEmpty()) {
            problems << tr("%1: %2").arg(shown, newer_icon_file_text(reading.newer_version));
        }
    }
    icons_->set_selection(loaded);
    if (!problems.isEmpty()) {
        report(tr("%n process icon(s) loaded. Not everything could be read:", nullptr,
                  static_cast<int>(loaded.size())) +
                   QLatin1Char('\n') + problems.join(QLatin1Char('\n')),
               true);
    } else if (!paths.isEmpty()) {
        report(tr("%n process icon(s) loaded.", nullptr, static_cast<int>(loaded.size())), false);
    }
}

} // namespace starbench::app
