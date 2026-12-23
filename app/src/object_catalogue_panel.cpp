// SPDX-License-Identifier: GPL-3.0-or-later

#include "object_catalogue_panel.h"

#include "catalogue_settings.h"
#include "catalogue_transport.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "parameter_form.h"
#include "style.h"

#include <starbench/world_coordinates.h>

#include <QCoreApplication>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPalette>
#include <QProgressBar>
#include <QPushButton>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

constexpr std::string_view annotate_identifier = "annotate";

QString folder_text() {
    return QDir::toNativeSeparators(to_qstring(object_catalogue_folder().string()));
}

std::uint64_t bytes_of(std::span<const ObjectCatalogueFile> files) {
    std::uint64_t bytes = 0;
    for (const ObjectCatalogueFile& file : files) {
        bytes += file.bytes;
    }
    return bytes;
}

std::uint64_t catalogue_bytes() { return bytes_of(object_catalogue_files()); }

/// A size in kilobytes below a megabyte, else in megabytes.
QString size_text(std::uint64_t bytes) {
    if (bytes >= 1000000) {
        return megabytes_text(bytes);
    }
    return QCoreApplication::translate("starbench::app::ObjectCataloguePanel", "%1 kB")
        .arg(std::max<std::uint64_t>(1, (bytes + 500) / 1000));
}

QString files_text(std::span<const ObjectCatalogueFile> files) {
    QString text;
    for (const ObjectCatalogueFile& file : files) {
        text += QStringLiteral("\n• ") +
                QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                            "%1 (%2) from %3, %4; licence: %5")
                    .arg(to_qstring(file.title), to_qstring(file.name), to_qstring(file.host),
                         size_text(file.bytes), to_qstring(file.licence));
    }
    return text;
}

QString checked_text() {
    return QCoreApplication::translate(
        "starbench::app::ObjectCataloguePanel",
        "Only the files are asked for, with the name and version of Starbench; nothing of your "
        "pictures is sent. Each file is checked against the checksum of the version Starbench "
        "expects and refused if it differs.");
}

void set_text_colour(QLabel& label, const QColor& colour) {
    QPalette colours = label.palette();
    colours.setColor(QPalette::WindowText, colour);
    label.setPalette(colours);
}

bool ask_with_dialog(QWidget* parent, const QString& text, std::uint64_t bytes) {
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("object_catalogue_consent"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(
        QCoreApplication::translate("starbench::app::ObjectCataloguePanel", "Download Objects?"));
    box.setText(text);
    QPushButton* download = box.addButton(
        QCoreApplication::translate("starbench::app::ObjectCataloguePanel", "Download %1")
            .arg(size_text(bytes)),
        QMessageBox::AcceptRole);
    download->setObjectName(QStringLiteral("object_catalogue_consent_download"));
    QPushButton* not_now = box.addButton(
        QCoreApplication::translate("starbench::app::ObjectCataloguePanel", "Not Now"),
        QMessageBox::RejectRole);
    box.setDefaultButton(not_now);
    box.exec();
    return box.clickedButton() == download;
}

} // namespace

ParameterSet with_field_objects(const Process& process, const ParameterSet& parameters,
                                const ImageMetadata& metadata, std::size_t width,
                                std::size_t height) {
    if (process.declaration().identifier != annotate_identifier) {
        return parameters;
    }
    const std::vector<std::string> sets = object_catalogue_set_list(parameters.text("catalogues"));
    const std::string& objects = parameters.text("objects");
    const bool objects_settled = !objects.empty() && object_list_sets(objects) == sets;
    // Poster draws no names of constellations, as annotate declares.
    const bool constellations_wanted =
        parameters.boolean("constellation_borders") ||
        (parameters.boolean("constellation_names") && parameters.choice("style") != "poster");
    const bool constellations_settled =
        !constellations_wanted || !parameters.text("constellations").empty();
    const bool figures_settled =
        !parameters.boolean("constellation_lines") || !parameters.text("figures").empty();
    if (objects_settled && constellations_settled && figures_settled) {
        return parameters;
    }
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (!reading.solution) {
        return parameters;
    }
    ParameterSet settled = parameters;
    if (!objects_settled) {
        const std::shared_ptr<const ObjectCatalogue> catalogue =
            open_object_catalogue(object_catalogue_folder(), sets);
        settled.set("objects", field_object_list(*catalogue, *reading.solution, width, height));
    }
    if (!constellations_settled) {
        settled.set("constellations", field_constellation_list(object_catalogue_folder(),
                                                               *reading.solution, width, height));
    }
    if (!figures_settled) {
        // Without the figure lines the picture is drawn without them, never refused: the layer
        // keeps that it was made without them, and the process says how to get them.
        const ObjectCatalogueSet& set =
            *find_object_catalogue_set(constellation_lines_set_identifier);
        settled.set(
            "figures",
            object_catalogue_state(object_catalogue_folder(), set.files).complete()
                ? field_figure_list(object_catalogue_folder(), *reading.solution, width, height)
                : std::string(figure_list_not_stored));
    }
    return settled;
}

ParameterSet without_other_objects(const Process& process, const ParameterSet& parameters) {
    if (process.declaration().identifier != annotate_identifier ||
        parameters.text("objects").empty() || process.check(parameters) ||
        object_list_sets(parameters.text("objects")) ==
            object_catalogue_set_list(parameters.text("catalogues"))) {
        return parameters;
    }
    ParameterSet emptied = parameters;
    emptied.set("objects", std::string());
    return emptied;
}

QString object_catalogue_consent_text() {
    return QCoreApplication::translate(
               "starbench::app::ObjectCataloguePanel",
               "Annotation names the objects of a picture from catalogues that are not part of "
               "Starbench. Download them now, %1 in all, into %2?")
               .arg(megabytes_text(catalogue_bytes()), folder_text()) +
           QStringLiteral("\n") + files_text(object_catalogue_files()) + QStringLiteral("\n\n") +
           checked_text() + QLatin1Char(' ') +
           QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                       "The labels of a picture name these sources in their "
                                       "credit line.");
}

QString object_catalogue_set_consent_text(const ObjectCatalogueSet& set) {
    const QString question =
        set.objects ? QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                                  "Annotation can draw the objects of %1 (%2), a "
                                                  "catalogue that is not part of Starbench. "
                                                  "Download it now, %3 in all, into %4?")
        : set.identifier == constellation_lines_set_identifier
            ? QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                          "The constellation lines need the %1 (%2), which are "
                                          "not part of Starbench. Download them now, %3 in all, "
                                          "into %4?")
            : QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                          "The borders and names of the constellations need %1 "
                                          "(%2), which are not part of Starbench. Download them "
                                          "now, %3 in all, into %4?");
    return question.arg(to_qstring(set.title), to_qstring(set.source),
                        size_text(bytes_of(set.files)), folder_text()) +
           QStringLiteral("\n") + files_text(set.files) + QStringLiteral("\n\n") + checked_text() +
           QLatin1Char(' ') +
           QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                       "A picture that uses it names it in its credit line.");
}

QString object_catalogue_taken_text(const std::vector<std::string>& files,
                                    const std::filesystem::path& folder) {
    QStringList taken;
    QStringList incomplete;
    const auto add = [&](const QString& title, std::span<const ObjectCatalogueFile> of_set) {
        if (std::none_of(of_set.begin(), of_set.end(), [&](const ObjectCatalogueFile& file) {
                return std::find(files.begin(), files.end(), file.name) != files.end();
            })) {
            return;
        }
        taken << title;
        if (!object_catalogue_state(folder, of_set).complete()) {
            incomplete << title;
        }
    };
    add(QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                    "Objects and star names"),
        object_catalogue_files());
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        add(to_qstring(set.title), set.files);
    }
    if (taken.isEmpty()) {
        return {};
    }
    QString text = QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                               "Taken from the files: %1.")
                       .arg(taken.join(QStringLiteral("; ")));
    if (!incomplete.isEmpty()) {
        text +=
            QLatin1Char(' ') + QCoreApplication::translate("starbench::app::ObjectCataloguePanel",
                                                           "Files are still missing for: %1.")
                                   .arg(incomplete.join(QStringLiteral("; ")));
    }
    return text;
}

/// A download on a thread of the pool. The panel may be gone when it ends: the thread reaches
/// it through a guarded pointer only, on the thread of the user interface.
struct ObjectCataloguePanel::Running {
    std::atomic<bool> cancel{false};
};

template <typename Action>
void ObjectCataloguePanel::on_panel(QPointer<ObjectCataloguePanel> panel, Action action) {
    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [panel, action = std::move(action)] {
            if (panel) {
                action(*panel);
            }
        },
        Qt::QueuedConnection);
}

ObjectCataloguePanel::ObjectCataloguePanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("object_catalogue_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    status_ = new SteadyText(this);
    status_->setObjectName(QStringLiteral("object_catalogue_status"));
    status_->setTextFormat(Qt::PlainText);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status_->set_least_lines(2);
    layout->addWidget(status_);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("object_catalogue_progress"));
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    progress_->hide();
    layout->addWidget(progress_);
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    download_ = new QPushButton(tr("Download..."), this);
    download_->setObjectName(QStringLiteral("object_catalogue_download"));
    download_->setToolTip(tr("Fetches the catalogues of objects and star names that Annotation "
                             "reads, after asking."));
    files_ = new QPushButton(tr("From Files..."), this);
    files_->setObjectName(QStringLiteral("object_catalogue_files"));
    files_->setToolTip(tr("Takes files of the catalogue and of the sets under Catalogues that were "
                          "fetched by other means; they are recognised by their checksums, "
                          "whatever their names."));
    cancel_ = new QPushButton(tr("Cancel"), this);
    cancel_->setObjectName(QStringLiteral("object_catalogue_cancel"));
    cancel_->hide();
    catalogues_ = new QToolButton(this);
    catalogues_->setObjectName(QStringLiteral("object_catalogue_sets"));
    catalogues_->setText(tr("Catalogues"));
    catalogues_->setToolTip(tr("Further catalogues of objects, ticked one by one; one that is not "
                               "stored is fetched first, after asking. Also the boundaries and "
                               "the figure lines of the constellations."));
    catalogues_->setPopupMode(QToolButton::InstantPopup);
    menu_ = new QMenu(catalogues_);
    menu_->setObjectName(QStringLiteral("object_catalogue_sets_menu"));
    catalogues_->setMenu(menu_);
    connect(menu_, &QMenu::aboutToShow, this, &ObjectCataloguePanel::fill_menu);
    row->addWidget(download_);
    row->addWidget(files_);
    row->addWidget(catalogues_);
    row->addWidget(cancel_);
    row->addStretch(1);
    layout->addLayout(row);
    connect(download_, &QPushButton::clicked, this, [this] { (void)download(); });
    connect(cancel_, &QPushButton::clicked, this, &ObjectCataloguePanel::cancel);
    connect(files_, &QPushButton::clicked, this, [this] {
        const QStringList chosen =
            file_dialogs::open_files(this, tr("Catalogue Files"), QString(),
                                     tr("Catalogue files (*.csv *.txt *.gz *.json *.ReadMe "
                                        "*.LICENSE);;All files (*)"));
        if (!chosen.isEmpty()) {
            install(chosen);
        }
    });
    refresh();
}

ObjectCataloguePanel::~ObjectCataloguePanel() { cancel(); }

void ObjectCataloguePanel::set_asker(Asker asker) { asker_ = std::move(asker); }

void ObjectCataloguePanel::set_transport(std::shared_ptr<HttpTransport> transport) {
    transport_ = std::move(transport);
}

void ObjectCataloguePanel::show_status(const QString& text, bool problem) {
    status_->setText(text);
    set_text_colour(*status_, problem ? problem_colour() : secondary_text_colour());
}

void ObjectCataloguePanel::bind_form(ParameterForm& form) {
    form_ = &form;
    fill_menu();
    // The note on the constellation lines follows the settings.
    const auto follow = [this] {
        if (!downloading() && lines_missing() != lines_note_) {
            refresh();
        }
    };
    connect(&form, &ParameterForm::changed, this, follow);
    connect(&form, &ParameterForm::parameters_set, this, follow);
    refresh();
}

bool ObjectCataloguePanel::lines_missing() const {
    if (!form_ || form_->parameters().declaration().identifier != annotate_identifier) {
        return false;
    }
    const ObjectCatalogueSet* lines = find_object_catalogue_set(constellation_lines_set_identifier);
    return lines != nullptr && form_->parameters().boolean("constellation_lines") &&
           form_->parameters().text("figures").empty() &&
           !object_catalogue_state(object_catalogue_folder(), lines->files).complete();
}

QStringList ObjectCataloguePanel::chosen_sets() const {
    QStringList sets;
    if (!form_) {
        return sets;
    }
    try {
        for (const std::string& set :
             object_catalogue_set_list(form_->parameters().text("catalogues"))) {
            sets << to_qstring(set);
        }
    } catch (const CatalogueError&) {
        // A name typed by hand that is no set: the form shows the problem.
    }
    return sets;
}

void ObjectCataloguePanel::set_chosen_sets(const QStringList& sets) {
    if (!form_) {
        return;
    }
    ParameterSet parameters = form_->parameters();
    parameters.set("catalogues", sets.join(QStringLiteral(", ")).toStdString());
    form_->set_parameters(parameters);
}

void ObjectCataloguePanel::fill_menu() {
    menu_->clear();
    const std::filesystem::path folder = object_catalogue_folder();
    const QStringList chosen = chosen_sets();
    // One separator before the sets of the constellations.
    bool separated = false;
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        const QString identifier = to_qstring(set.identifier);
        const bool stored = object_catalogue_state(folder, set.files).complete();
        QString text = to_qstring(set.title);
        if (!stored) {
            text = tr("%1 (%2 to download)...").arg(text, size_text(bytes_of(set.files)));
        }
        QAction* action = menu_->addAction(text);
        action->setObjectName(QStringLiteral("object_catalogue_set_") + identifier);
        action->setToolTip(to_qstring(set.source) + QStringLiteral("; ") +
                           tr("licence: %1").arg(to_qstring(set.files.back().licence)));
        if (!set.objects) {
            if (!separated) {
                menu_->insertSeparator(action);
                separated = true;
            }
            // Stored, the boundaries serve the borders and names, the figure lines the
            // constellation lines; nothing to tick.
            action->setEnabled(!stored && !downloading());
            if (stored) {
                action->setText(tr("%1: stored").arg(to_qstring(set.title)));
            }
        } else {
            action->setCheckable(stored);
            action->setChecked(stored && chosen.contains(identifier));
            action->setEnabled((stored && form_) || (!stored && !downloading()));
        }
        connect(action, &QAction::triggered, this,
                [this, identifier](bool checked) { choose_set(identifier, checked); });
    }
}

void ObjectCataloguePanel::choose_set(const QString& identifier, bool chosen) {
    const ObjectCatalogueSet* set = find_object_catalogue_set(identifier.toStdString());
    if (set == nullptr) {
        return;
    }
    if (!object_catalogue_state(object_catalogue_folder(), set->files).complete()) {
        (void)download_set(identifier);
        return;
    }
    if (!set->objects) {
        return;
    }
    QStringList sets = chosen_sets();
    sets.removeAll(identifier);
    if (chosen) {
        sets << identifier;
    }
    set_chosen_sets(sets);
}

void ObjectCataloguePanel::refresh() {
    const ObjectCatalogueState state = object_catalogue_state(object_catalogue_folder());
    const bool complete = state.complete();
    download_->setVisible(!complete && !downloading());
    files_->setVisible(!downloading());
    catalogues_->setEnabled(!downloading());
    if (downloading()) {
        return;
    }
    if (complete) {
        QString text = tr("The catalogue of objects and star names is stored in %1. A layer of "
                          "Annotation keeps the objects of its picture.")
                           .arg(folder_text());
        // The constellation lines asked for but not stored: what to fetch, and what happens
        // without them.
        lines_note_ = lines_missing();
        if (lines_note_) {
            const ObjectCatalogueSet* lines =
                find_object_catalogue_set(constellation_lines_set_identifier);
            text += QLatin1Char(' ') +
                    tr("The constellation lines are not stored: fetch \"%1\" (%2) from "
                       "Catalogues; without them the picture is drawn without its lines.")
                        .arg(to_qstring(lines->title), size_text(bytes_of(lines->files)));
        }
        show_status(text, false);
    } else {
        show_status(tr("The catalogue of objects and star names is not stored yet (%1 to "
                       "download). Without it, the preview shows only the grid, the compass "
                       "and the scale bar, and Apply and New Adjustment Layer are refused.")
                        .arg(megabytes_text(state.missing_bytes)),
                    false);
    }
}

bool ObjectCataloguePanel::download() {
    if (downloading()) {
        return false;
    }
    const auto base = object_catalogue_files();
    if (object_catalogue_state(object_catalogue_folder()).complete()) {
        refresh();
        return false;
    }
    return fetch({base.begin(), base.end()}, object_catalogue_consent_text(),
                 tr("The catalogue was downloaded and checked."), QString());
}

bool ObjectCataloguePanel::download_set(const QString& identifier) {
    const ObjectCatalogueSet* set = find_object_catalogue_set(identifier.toStdString());
    if (downloading() || set == nullptr) {
        return false;
    }
    if (object_catalogue_state(object_catalogue_folder(), set->files).complete()) {
        refresh();
        return false;
    }
    return fetch(set->files, object_catalogue_set_consent_text(*set),
                 tr("%1 was downloaded and checked.").arg(to_qstring(set->title)),
                 set->objects ? identifier : QString());
}

bool ObjectCataloguePanel::fetch(const std::vector<ObjectCatalogueFile>& files, const QString& text,
                                 const QString& done, const QString& ticked) {
    const std::uint64_t missing =
        object_catalogue_state(object_catalogue_folder(), files).missing_bytes;
    if (!(asker_ ? asker_(this, text) : ask_with_dialog(this, text, missing))) {
        show_status(tr("Nothing was downloaded."), false);
        return false;
    }
    tick_after_ = ticked;
    auto running = std::make_shared<Running>();
    running_ = running;
    std::shared_ptr<HttpTransport> transport = transport_ ? transport_ : catalogue_transport();
    progress_->setValue(0);
    progress_->show();
    cancel_->show();
    download_->hide();
    files_->hide();
    catalogues_->setEnabled(false);
    show_status(tr("Downloading..."), false);
    QPointer<ObjectCataloguePanel> panel(this);
    const std::filesystem::path folder = object_catalogue_folder();
    QThreadPool::globalInstance()->start([panel, running, transport, folder, files, done] {
        ObjectCatalogueControl control;
        control.cancel = &running->cancel;
        control.messages = [panel](std::string_view message) {
            const QString line = to_qstring(message);
            on_panel(panel,
                     [line](ObjectCataloguePanel& shown) { shown.show_status(line, false); });
        };
        control.progress = [panel](std::uint64_t arrived, std::uint64_t total) {
            const int value = total == 0 ? 0
                                         : static_cast<int>(1000.0 * static_cast<double>(arrived) /
                                                            static_cast<double>(total));
            on_panel(panel,
                     [value](ObjectCataloguePanel& shown) { shown.progress_->setValue(value); });
        };
        QString outcome;
        bool problem = false;
        try {
            download_object_catalogue(folder, *transport, control, files);
            outcome = done;
        } catch (const CatalogueCancelled&) {
            outcome = QCoreApplication::translate(
                "starbench::app::ObjectCataloguePanel",
                "The download was cancelled; the files complete are kept.");
        } catch (const std::exception& error) {
            outcome = to_qstring(error.what());
            problem = true;
        }
        on_panel(panel, [outcome, problem](ObjectCataloguePanel& shown) {
            shown.finish(outcome, problem);
        });
    });
    return true;
}

void ObjectCataloguePanel::finish(const QString& outcome, bool problem) {
    running_.reset();
    progress_->hide();
    cancel_->hide();
    if (!problem && !tick_after_.isEmpty()) {
        const ObjectCatalogueSet* set = find_object_catalogue_set(tick_after_.toStdString());
        if (set != nullptr &&
            object_catalogue_state(object_catalogue_folder(), set->files).complete()) {
            QStringList sets = chosen_sets();
            if (!sets.contains(tick_after_)) {
                sets << tick_after_;
                set_chosen_sets(sets);
            }
        }
    }
    tick_after_.clear();
    refresh();
    if (!outcome.isEmpty()) {
        show_status(outcome, problem);
    }
    emit download_finished();
}

void ObjectCataloguePanel::cancel() {
    if (running_) {
        running_->cancel = true;
    }
}

void ObjectCataloguePanel::install(const QStringList& files) {
    std::vector<std::filesystem::path> paths;
    for (const QString& file : files) {
        paths.emplace_back(file.toStdString());
    }
    try {
        const std::vector<std::string> taken =
            install_object_catalogue_files(object_catalogue_folder(), paths);
        refresh();
        const QString text = object_catalogue_taken_text(taken, object_catalogue_folder());
        if (!text.isEmpty()) {
            show_status(text, false);
        }
    } catch (const std::exception& error) {
        refresh();
        show_status(to_qstring(error.what()), true);
    }
}

} // namespace starbench::app
