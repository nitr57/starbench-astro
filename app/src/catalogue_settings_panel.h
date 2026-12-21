// SPDX-License-Identifier: GPL-3.0-or-later

// The part of Edit › Settings for the star catalogue: whether Starbench may ask the Gaia archive
// over the network (ask the first time, allowed, never), with what is sent and when; the folder of
// the local catalogue (by default the downloaded catalogue) with what it holds and a button that
// opens the download window (catalogue_download.h); the size of the cache, what it holds now and
// a button that clears it; and the credit of the data. OK stores the choice (store); Clear Cache
// acts at once.

#pragma once

#include "catalogue_settings.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;

namespace starbench::app {

class SteadyText;

class CatalogueSettingsPanel : public QWidget {
    Q_OBJECT

  public:
    static QString spcc_download_text();
    static bool download_spcc(QWidget* parent);

    /// The panel shows the stored choice; cache_folder is the folder that Clear Cache empties.
    CatalogueSettingsPanel(QSettings& store, QString cache_folder, QWidget* parent = nullptr);

    /// The choice as the panel shows it.
    [[nodiscard]] CatalogueChoice choice() const;
    /// Shows a choice.
    void show_choice(const CatalogueChoice& choice);

    /// Stores what the panel shows.
    void store();
    /// Deletes the cached stars and shows the cache as empty.
    void clear_cache();
    /// Asks for the folder of a local catalogue with a folder dialog.
    void choose_folder();
    /// Shows again what the local catalogue and the cache hold.
    void update_texts();

  signals:
    /// Download... was clicked.
    void download_requested();
    /// The choice shown changed (the online queries or the folder), before it is stored.
    void choice_changed();

  private:
    /// Whether the cache is the folder of the local catalogue, which is then not cleared.
    [[nodiscard]] bool cache_is_local() const;

    QSettings& store_;
    QString cache_folder_;
    QComboBox* online_;
    QSpinBox* bulk_ask_above_;
    QLineEdit* folder_;
    SteadyText* folder_state_;
    QDoubleSpinBox* cache_budget_;
    SteadyText* cache_state_;
    QPushButton* clear_;
};

} // namespace starbench::app
