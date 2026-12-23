// SPDX-License-Identifier: GPL-3.0-or-later

// The object catalogue of Annotation in the program (starbench/annotation.h): the objects of a
// picture settled into the settings of the process when it is applied or becomes a layer, and
// the part of the process window below the settings that fetches the catalogue.
//
// The catalogue's data (OpenNGC, the IAU Catalog of Star Names, the Bright Star Catalogue) are
// not part of the program. The panel says whether they are stored and where; Download... asks
// first, naming each file, the server it comes from, its size and its licence, and only then
// fetches them on a thread of the pool (download_object_catalogue: each file checked against its
// SHA-256 before it is kept); From Files..., there also while the catalogue is stored, takes files
// of it and of the optional sets that the user fetched with another program, recognised by their
// checksums, and the status line names the sets they belong to. Cancel stops a download between two
// parts; what has arrived of a file is dropped, the files complete are kept.
//
// Catalogues opens a menu of the optional sets (object_catalogue_sets), each with its size: a set
// that is stored is ticked or unticked for the picture (the parameter catalogues of the form the
// panel is bound to); one that is not stored is fetched first, after the same question for its
// own files, and ticked when it arrived. The boundaries of the constellations, which the borders
// and names need, and their figure lines are fetched from the same menu.
//
// with_field_objects writes the objects of the catalogue within the field of the image into the
// parameter objects when it is empty, or holds the objects of other sets than catalogues names,
// and the image has an astrometric solution: the layer then draws the same after the catalogue
// changed or on a computer without it, and a crop or a rotation afterwards still finds the
// objects (field_object_list keeps a margin around the field). The same for the boundaries of
// the constellations in the parameter constellations, where borders or names are drawn, and for
// their figure lines in the parameter figures, where the lines are drawn: without the figure
// lines stored, figures keeps figure_list_not_stored instead, so that the layer is made, draws
// no lines and says why. The status line says so too while the settings ask for the lines.

#pragma once

#include "steady_text.h"

#include <starbench/annotation.h>
#include <starbench/process.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class QLabel;
class QMenu;
class QProgressBar;
class QPushButton;
class QToolButton;

namespace starbench::app {

class ParameterForm;

/// The parameters of annotate with the objects of the field settled into them, and the
/// boundaries of the constellations where it draws borders or names: unchanged for another
/// process, for objects given already of the sets that catalogues names, and for an image
/// without an astrometric solution (the process then says why it draws nothing). Throws
/// CatalogueError when the catalogue or a set it needs is not stored; its message says how to
/// fetch it. The figure lines are not needed: without them figures keeps figure_list_not_stored.
[[nodiscard]] ParameterSet with_field_objects(const Process& process,
                                              const ParameterSet& parameters,
                                              const ImageMetadata& metadata, std::size_t width,
                                              std::size_t height);

/// The parameters for a preview of annotate: objects kept from other sets than catalogues names
/// are emptied, so that the process reads them from the catalogues, as with_field_objects does for
/// the step. Nothing is read here, and a missing catalogue does not refuse: the preview is then
/// drawn without its objects. Unchanged for another process.
[[nodiscard]] ParameterSet without_other_objects(const Process& process,
                                                 const ParameterSet& parameters);

/// The text of the question before a download: each file with its server, size and licence.
[[nodiscard]] QString object_catalogue_consent_text();

/// The same for an optional set.
[[nodiscard]] QString object_catalogue_set_consent_text(const ObjectCatalogueSet& set);

/// The status line after files were taken by hand: the catalogue or the optional sets that the
/// files (ObjectCatalogueFile::name) belong to, and those of them that lack files in the folder.
/// Empty for no files.
[[nodiscard]] QString object_catalogue_taken_text(const std::vector<std::string>& files,
                                                  const std::filesystem::path& folder);

class ObjectCataloguePanel : public QWidget {
    Q_OBJECT

  public:
    /// Asks before a download; the default shows the question over the panel.
    using Asker = std::function<bool(QWidget* parent, const QString& text)>;

    explicit ObjectCataloguePanel(QWidget* parent = nullptr);
    ~ObjectCataloguePanel() override;

    /// Replaces the question (tests); an empty function restores the dialog.
    void set_asker(Asker asker);
    /// Replaces the program's transport (tests); null restores it.
    void set_transport(std::shared_ptr<HttpTransport> transport);

    /// Shows the state of the folder again.
    void refresh();
    /// Asks, then fetches the missing files; returns whether a download started.
    bool download();
    /// The same for an optional set; an object set that arrives is ticked.
    bool download_set(const QString& identifier);
    /// Reads and writes the sets ticked in the parameter catalogues of the form.
    void bind_form(ParameterForm& form);
    /// Ticks or unticks a set that is stored; one that is not is fetched first.
    void choose_set(const QString& identifier, bool chosen);
    /// Takes files given by hand; names the sets taken in the status line, and ticks none.
    void install(const QStringList& files);
    void cancel();
    [[nodiscard]] bool downloading() const noexcept { return running_ != nullptr; }

    [[nodiscard]] SteadyText* status() const noexcept { return status_; }
    [[nodiscard]] QPushButton* download_button() const noexcept { return download_; }
    [[nodiscard]] QPushButton* files_button() const noexcept { return files_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_; }
    [[nodiscard]] QToolButton* catalogues_button() const noexcept { return catalogues_; }
    [[nodiscard]] QMenu* catalogues_menu() const noexcept { return menu_; }
    [[nodiscard]] QProgressBar* progress() const noexcept { return progress_; }

  signals:
    /// A download ended: complete, cancelled or failed (the status line says which).
    void download_finished();

  private:
    struct Running;
    /// Runs the action on the panel on the thread of the user interface, if the panel is still
    /// there then.
    template <typename Action>
    static void on_panel(QPointer<ObjectCataloguePanel> panel, Action action);
    void show_status(const QString& text, bool problem);
    void finish(const QString& outcome, bool problem);
    /// Fetches the files after asking with the text; done names what arrived.
    bool fetch(const std::vector<ObjectCatalogueFile>& files, const QString& text,
               const QString& done, const QString& ticked);
    /// The sets ticked in the form, and setting them.
    [[nodiscard]] QStringList chosen_sets() const;
    void set_chosen_sets(const QStringList& sets);
    void fill_menu();
    /// Whether the form asks for the constellation lines, which are neither kept nor stored.
    [[nodiscard]] bool lines_missing() const;

    Asker asker_;
    std::shared_ptr<HttpTransport> transport_;
    std::shared_ptr<Running> running_;
    SteadyText* status_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* download_ = nullptr;
    QPushButton* files_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QToolButton* catalogues_ = nullptr;
    QMenu* menu_ = nullptr;
    QPointer<ParameterForm> form_;
    /// The set to tick when the download running ends well.
    QString tick_after_;
    /// Whether the status line says that the constellation lines are not stored.
    bool lines_note_ = false;
};

} // namespace starbench::app
