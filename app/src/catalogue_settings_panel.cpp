// SPDX-License-Identifier: GPL-3.0-or-later

// Before the Qt signals macro.
#include <starbench/star_colour.h>

#include "catalogue_settings_panel.h"

#include "catalogue_transport.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"
#include "steady_text.h"

#include <starbench/spcc_database.h>
#include <starbench/star_catalogue.h>

#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>

namespace starbench::app {

namespace {

/// A sentence below a control, in the width of the dialog.
QLabel* explanation(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

constexpr double gib = 1024.0 * 1024.0 * 1024.0;

QString mib_text(std::uint64_t bytes) {
    return QLocale::c().toString(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1);
}

QString magnitude_text(double magnitude) { return QLocale::c().toString(magnitude, 'g', 4); }

/// A sentence that changes as the panel is used: it keeps the room of its longest text, at least
/// the lines given, so that the rows below it do not move (steady_text.h).
SteadyText* state_sentence(const QString& name, int lines, QWidget* parent) {
    auto* label = new SteadyText(parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->set_least_lines(lines);
    return label;
}

/// What the local catalogue holds; where names it.
QString folder_state_text(const QString& where, const CatalogueCoverage& coverage) {
    return coverage.tiles == 0
               ? CatalogueSettingsPanel::tr("%1 has no stars yet.").arg(where)
               : CatalogueSettingsPanel::tr("%1 has %n sky tile(s), %2 square degrees, complete "
                                            "through G = %3; %4 stars, %5 with a spectrum; %6 "
                                            "MiB.",
                                            nullptr, static_cast<int>(coverage.tiles))
                     .arg(where, QLocale::c().toString(coverage.area, 'f', 0),
                          magnitude_text(coverage.faintest_common),
                          QLocale::c().toString(static_cast<qulonglong>(coverage.sources)),
                          QLocale::c().toString(static_cast<qulonglong>(coverage.spectra)),
                          mib_text(coverage.bytes));
}

/// How much the cache takes, in its folder; local: it is the local catalogue's folder too.
QString cache_state_text(std::uint64_t used, const QString& folder, bool local) {
    QString state = CatalogueSettingsPanel::tr("In use now: %1 MiB in %2.")
                        .arg(mib_text(used), QDir::toNativeSeparators(folder));
    if (local) {
        state += QLatin1Char(' ') +
                 CatalogueSettingsPanel::tr("This is also the folder of the local catalogue, "
                                            "which is never trimmed or cleared from here.");
    }
    return state;
}

} // namespace

QString CatalogueSettingsPanel::spcc_download_text() { return tr("Download Siril SPCC Database…"); }

bool CatalogueSettingsPanel::download_spcc(QWidget* parent) {
    const auto title = tr("Siril SPCC Database");
    QMessageBox question(
        QMessageBox::Question, title,
        tr("Download additional camera, filter and white reference curves from "
           "https://gitlab.com/free-astro/siril-spcc-database (about 2 MB)? GitLab receives your "
           "IP address and the download request. No images or sky positions are sent. Starbench "
           "stores the verified database locally for reuse. This permission applies only to this "
           "download. Individual sources have their own terms, including CC BY-NC-SA 4.0 for RIT "
           "camera data."),
        QMessageBox::Cancel, parent);
    question.setObjectName(QStringLiteral("spcc_consent"));
    question.setTextFormat(Qt::PlainText);
    auto* accept = question.addButton(tr("Download"), QMessageBox::AcceptRole);
    question.setDefaultButton(QMessageBox::Cancel);
    question.exec();
    if (question.clickedButton() != accept) {
        return false;
    }

    try {
        std::atomic<bool> cancelled{false};
        QProgressDialog progress(tr("Downloading and verifying the Siril SPCC database…"),
                                 tr("Cancel"), 0, 0, parent);
        progress.setWindowTitle(title);
        progress.setWindowModality(Qt::WindowModal);
        connect(&progress, &QProgressDialog::canceled, &progress, [&] { cancelled = true; });
        progress.show();
        download_spcc_database(*catalogue_transport(), true, &cancelled);
    } catch (const CatalogueCancelled&) {
        return false;
    } catch (const std::exception& error) {
        QMessageBox message(
            QMessageBox::Warning, title,
            tr("Could not install the Siril SPCC database.\n%1").arg(to_qstring(error.what())),
            QMessageBox::Ok, parent);
        message.setTextFormat(Qt::PlainText);
        message.exec();
        return false;
    }
    QMessageBox::information(parent, title,
                             tr("The Siril SPCC database is installed. Reopen other calibration "
                                "windows to refresh their choices."));
    return true;
}

CatalogueSettingsPanel::CatalogueSettingsPanel(QSettings& store, QString cache_folder,
                                               QWidget* parent)
    : QWidget(parent), store_(store), cache_folder_(std::move(cache_folder)) {
    setObjectName(QStringLiteral("catalogue_settings"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::section_spacing);

    auto* online_box = new QGroupBox(tr("Online Services"), this);
    online_ = new QComboBox(online_box);
    online_->setObjectName(QStringLiteral("catalogue_online"));
    online_->addItem(tr("Ask the first time"), static_cast<int>(OnlineCatalogueAccess::ask));
    online_->addItem(tr("Allowed"), static_cast<int>(OnlineCatalogueAccess::allowed));
    online_->addItem(tr("Never"), static_cast<int>(OnlineCatalogueAccess::never));
    auto* online_layout = new QFormLayout(online_box);
    online_layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    online_layout->addRow(tr("Online queries:"), online_);
    bulk_ask_above_ = new WholeSpinBox(online_box);
    bulk_ask_above_->setObjectName(QStringLiteral("catalogue_bulk_ask_above"));
    bulk_ask_above_->setRange(0, 100000);
    bulk_ask_above_->setSingleStep(100);
    bulk_ask_above_->setSuffix(QStringLiteral(" MB"));
    online_layout->addRow(tr("Ask before downloading more than:"), bulk_ask_above_);
    online_layout->addRow(explanation(
        tr("Plate solving and colour calibration need stars of the Gaia catalogue. Where the "
           "local catalogue and the cache below do not have them, Starbench can ask the Gaia "
           "archive of the European Space Agency (gea.esac.esa.int) over HTTPS. When the archive "
           "does not answer in time, it reads the files of Gaia DR3 that the agency publishes "
           "for bulk download (cdn.gea.esac.esa.int), then asks VizieR at the CDS in Strasbourg "
           "(vizier.cds.unistra.fr) and the VizieR mirrors at CfA (USA), IDIA (South Africa) and "
           "IUCAA (India), which serve the same data, and leaves a service that did not answer "
           "out for ten minutes. Each of the files covers a region of the sky: a first run in a "
           "new region can download hundreds of megabytes (stars about 210 to 235 MB a file, "
           "spectra 13 to 77 MB a file), once, and the cache keeps only what Starbench uses. "
           "Above the size set here Starbench asks first (0 asks every time); only the window "
           "Download the Star Catalogue does not ask, but leaves out files above it. The default, "
           "500 "
           "MB, lets a typical field through and asks for a field in the Milky Way, which can "
           "touch several files. A query can include a position, a radius and the faintest "
           "magnitude, Gaia source numbers or regional file names. This setting also covers "
           "H-alpha cutouts from CDS, which require the field centre, size, scale and "
           "orientation. Services see your IP address and the Starbench version. Images and "
           "local file names stay on your computer."),
        online_box));
    layout->addWidget(online_box);

    auto* spcc = new QGroupBox(tr("Siril SPCC Database"), this);
    auto* row = new QHBoxLayout(spcc);
    auto* status = new QLabel(spcc);
    auto* button = new QPushButton(spcc_download_text(), spcc);
    button->setObjectName(QStringLiteral("spcc_download"));
    const auto refresh = [status] {
        status->setText(spcc_database_installed() ? tr("Additional curves installed")
                                                  : tr("Basic curves only"));
    };
    refresh();
    row->addWidget(status, 1);
    row->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this, refresh] {
        if (download_spcc(this)) {
            refresh();
        }
    });
    layout->addWidget(spcc);

    auto* temperatures = new QGroupBox(tr("Stellar Colour Temperature"), this);
    auto* controls = new QVBoxLayout(temperatures);
    controls->addWidget(explanation(
        tr("For stars without a spectrum, use the formula or import a local BP-RP and Teff table. "
           "Import replaces the saved pairs immediately. Use Formula removes only the saved copy."),
        temperatures));
    auto* current = explanation({}, temperatures);
    current->setTextFormat(Qt::PlainText);
    current->setObjectName(QStringLiteral("temperature_status"));
    controls->addWidget(current);
    auto* actions = new QHBoxLayout;
    auto* import_table = new QPushButton(tr("Import Table…"), temperatures);
    import_table->setObjectName(QStringLiteral("temperature_import"));
    auto* reset = new QPushButton(tr("Use Formula"), temperatures);
    reset->setObjectName(QStringLiteral("temperature_reset"));
    actions->addWidget(import_table);
    actions->addWidget(reset);
    actions->addStretch();
    controls->addLayout(actions);
    const auto refresh_scale = [current, reset] {
        std::string problem;
        const auto scale = temperature_scale(&problem);
        reset->setEnabled(scale->size() != 0 || !problem.empty());
        if (!problem.empty()) {
            current->setText(
                tr("Invalid local table. Using the formula. %1").arg(to_qstring(problem)));
        } else if (scale->size() == 0) {
            current->setText(tr("Montalto formula with Starbench extensions"));
        } else {
            current->setText(tr("Local table (%1 rows)").arg(scale->size()));
        }
    };
    refresh_scale();
    const auto change_scale = [this, refresh_scale](bool use_formula) {
        try {
            if (use_formula) {
                reset_temperature_table();
            } else {
                const auto file =
                    file_dialogs::open_file(this, tr("Import Colour Temperature Table"), {},
                                            tr("Tables (*.txt *.csv *.tsv);;All files (*)"));
                if (file.isEmpty()) {
                    return;
                }
                import_temperature_table(to_path(file));
            }
            refresh_scale();
        } catch (const std::exception& e) {
            QMessageBox message(
                QMessageBox::Warning, tr("Stellar Colour Temperature"),
                tr("Could not change the temperature scale. %1").arg(to_qstring(e.what())),
                QMessageBox::Ok, this);
            message.setTextFormat(Qt::PlainText);
            message.exec();
        }
    };
    connect(import_table, &QPushButton::clicked, this, [change_scale] { change_scale(false); });
    connect(reset, &QPushButton::clicked, this, [change_scale] { change_scale(true); });
    layout->addWidget(temperatures);

    auto* local_box = new QGroupBox(tr("Local Catalogue"), this);
    folder_ = new QLineEdit(local_box);
    folder_->setObjectName(QStringLiteral("catalogue_local_folder"));
    folder_->setPlaceholderText(tr("The downloaded catalogue"));
    folder_->setClearButtonEnabled(true);
    auto* choose = new QPushButton(tr("Choose..."), local_box);
    choose->setObjectName(QStringLiteral("choose_catalogue_folder"));
    connect(choose, &QPushButton::clicked, this, &CatalogueSettingsPanel::choose_folder);
    auto* folder_row = new QHBoxLayout;
    form_layout::set_row(*folder_row);
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(choose);
    folder_state_ = state_sentence(QStringLiteral("catalogue_local_state"), 2, local_box);
    auto* download = new QPushButton(tr("Download..."), local_box);
    download->setObjectName(QStringLiteral("catalogue_download"));
    connect(download, &QPushButton::clicked, this, &CatalogueSettingsPanel::download_requested);
    auto* download_row = new QHBoxLayout;
    form_layout::set_row(*download_row);
    download_row->addWidget(folder_state_, 1);
    download_row->addWidget(download, 0, Qt::AlignTop);
    auto* local_layout = new QFormLayout(local_box);
    local_layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    local_layout->addRow(tr("Folder:"), folder_row);
    local_layout->addRow(explanation(
        tr("Stars fetched once for use without a network: the whole sky down to a magnitude, "
           "or a region with spectra, downloaded with Download... (or with "
           "'starbench-cli catalogue download' or starbench.download_catalogue in Python). "
           "Where it has the stars a process needs, it is used first, and the size of the "
           "cache never deletes anything from it. Leave the folder empty for the downloaded "
           "catalogue, or choose a folder made with 'starbench-cli catalogue build'."),
        local_box));
    local_layout->addRow(download_row);
    layout->addWidget(local_box);

    auto* cache_box = new QGroupBox(tr("Cache"), this);
    cache_budget_ = new DecimalSpinBox(cache_box);
    cache_budget_->setObjectName(QStringLiteral("catalogue_cache_budget"));
    cache_budget_->setDecimals(1);
    cache_budget_->setRange(0.1, 1000.0);
    cache_budget_->setSingleStep(0.5);
    cache_budget_->setSuffix(QStringLiteral(" GiB"));
    clear_ = new QPushButton(tr("Clear Cache"), cache_box);
    clear_->setObjectName(QStringLiteral("catalogue_clear_cache"));
    connect(clear_, &QPushButton::clicked, this, &CatalogueSettingsPanel::clear_cache);
    auto* budget_row = new QHBoxLayout;
    form_layout::set_row(*budget_row);
    budget_row->addWidget(cache_budget_);
    budget_row->addStretch(1);
    budget_row->addWidget(clear_);
    cache_state_ = state_sentence(QStringLiteral("catalogue_cache_state"), 2, cache_box);
    auto* cache_layout = new QFormLayout(cache_box);
    cache_layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    cache_layout->addRow(tr("Size:"), budget_row);
    cache_layout->addRow(
        explanation(tr("Stars that came from the online services are kept here, so that a field is "
                       "fetched once; beyond this size, those used least recently are deleted. "
                       "The command line and Python use the same cache."),
                    cache_box));
    cache_layout->addRow(cache_state_);
    layout->addWidget(cache_box);

    auto* credit = explanation(
        tr("Star data: ESA/Gaia/DPAC, Gaia Data Release 3, under the licence CC BY-NC 3.0 IGO. "
           "This work has made use of data from the European Space Agency (ESA) mission Gaia, "
           "processed by the Gaia Data Processing and Analysis Consortium (DPAC), served by "
           "the Gaia archive and its files for bulk download. Where VizieR "
           "served them: this research has made use of the VizieR catalogue access tool, CDS, "
           "Strasbourg, France (DOI: 10.26093/cds/vizier)."),
        this);
    credit->setObjectName(QStringLiteral("catalogue_credit"));
    layout->addWidget(credit);

    connect(folder_, &QLineEdit::editingFinished, this, [this] {
        update_texts();
        emit choice_changed();
    });
    connect(online_, &QComboBox::currentIndexChanged, this,
            &CatalogueSettingsPanel::choice_changed);
    connect(bulk_ask_above_, &QSpinBox::valueChanged, this,
            &CatalogueSettingsPanel::choice_changed);
    show_choice(stored_catalogue_choice(store_));
}

CatalogueChoice CatalogueSettingsPanel::choice() const {
    CatalogueChoice choice;
    choice.online = static_cast<OnlineCatalogueAccess>(online_->currentData().toInt());
    choice.local_folder = QDir::fromNativeSeparators(folder_->text().trimmed());
    choice.cache_budget = static_cast<std::uint64_t>(std::llround(cache_budget_->value() * gib));
    choice.bulk_ask_above = static_cast<std::uint64_t>(bulk_ask_above_->value()) * 1'000'000U;
    return choice;
}

void CatalogueSettingsPanel::show_choice(const CatalogueChoice& choice) {
    online_->setCurrentIndex(online_->findData(static_cast<int>(choice.online)));
    folder_->setText(QDir::toNativeSeparators(choice.local_folder));
    cache_budget_->setValue(static_cast<double>(choice.cache_budget) / gib);
    bulk_ask_above_->setValue(static_cast<int>(
        std::min<std::uint64_t>(choice.bulk_ask_above / 1'000'000U,
                                static_cast<std::uint64_t>(bulk_ask_above_->maximum()))));
    update_texts();
}

void CatalogueSettingsPanel::store() { store_catalogue_choice(store_, choice()); }

void CatalogueSettingsPanel::clear_cache() {
    if (cache_is_local()) {
        return;
    }
    try {
        clear_catalogue(to_path(cache_folder_));
    } catch (const std::exception& error) {
        cache_state_->setText(
            tr("The cache could not be cleared: %1").arg(to_qstring(error.what())));
        return;
    }
    update_texts();
}

void CatalogueSettingsPanel::choose_folder() {
    const QString chosen =
        file_dialogs::choose_folder(this, tr("Local Catalogue"), choice().local_folder);
    if (!chosen.isEmpty()) {
        folder_->setText(QDir::toNativeSeparators(chosen));
        update_texts();
        emit choice_changed();
    }
}

void CatalogueSettingsPanel::update_texts() {
    const QString folder = effective_local_folder(choice());
    // The longest the states can be with these folders: their room, kept until the folders
    // change.
    CatalogueCoverage most;
    most.tiles = 49152;
    most.area = 41253.0;
    most.faintest_common = 20.95;
    most.sources = 1999999999;
    most.spectra = 999999999;
    most.bytes = 999999999999;
    folder_state_->set_possible_texts({folder_state_text(
        tr("The downloaded catalogue (%1)").arg(QDir::toNativeSeparators(folder)), most)});
    cache_state_->set_possible_texts({cache_state_text(most.bytes, cache_folder_, true)});
    const QString where =
        choice().local_folder.isEmpty()
            ? tr("The downloaded catalogue (%1)").arg(QDir::toNativeSeparators(folder))
            : tr("The folder");
    try {
        const CatalogueCoverage coverage = describe_catalogue(to_path(folder));
        folder_state_->setText(folder_state_text(where, coverage));
    } catch (const std::exception& error) {
        folder_state_->setText(to_qstring(error.what()));
    }
    std::uint64_t used = 0;
    try {
        used = catalogue_size(to_path(cache_folder_));
    } catch (const std::exception&) {
        // An unreadable cache shows as empty; clearing it reports the problem.
    }
    cache_state_->setText(cache_state_text(used, cache_folder_, cache_is_local()));
    clear_->setEnabled(used > 0 && !cache_is_local());
}

bool CatalogueSettingsPanel::cache_is_local() const {
    // Where the cache and the local data location are one folder (both set to the same place
    // on Linux), the cache holds the downloaded catalogue.
    return QDir::cleanPath(cache_folder_) == QDir::cleanPath(effective_local_folder(choice()));
}

} // namespace starbench::app
