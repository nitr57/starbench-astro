// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "image_session.h"

#include <QDialog>
#include <QImage>

class QComboBox;
class QPushButton;
class QTreeWidget;

namespace starbench::app {

class HistoryPanel;
class SteadyText;

/// Base64 of a fixed RGB888 raster. No image decoder or file access needed to list variants.
inline constexpr QSize variant_preview_size{72, 48};
[[nodiscard]] QImage variant_thumbnail(const std::shared_ptr<const Image>& image,
                                       const Statistics& statistics);

class VariantsDialog : public QDialog {
    Q_OBJECT

  public:
    explicit VariantsDialog(HistoryPanel& panel);
    ~VariantsDialog() override;
    static void create(HistoryPanel& panel, ImageSession::VariantStart start, QWidget* parent);

  private:
    void refresh();
    void select();
    void compare();
    void settings();
    [[nodiscard]] const ProjectSnapshot* selected() const;

    HistoryPanel& panel_;
    QPointer<ImageSession> session_;
    QTreeWidget* tree_;
    QComboBox* partner_;
    QComboBox* processes_;
    QPushButton* branch_;
    QPushButton* switch_;
    QPushButton* rename_;
    QPushButton* main_;
    QPushButton* remove_;
    QPushButton* compare_;
    QPushButton* settings_;
    SteadyText* hint_;
    std::vector<HistoryStep> steps_;
    std::shared_ptr<std::atomic<bool>> loading_;
};

} // namespace starbench::app
