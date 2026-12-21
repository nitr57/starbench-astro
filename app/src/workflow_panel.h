// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "guided_panel.h"

#include <starbench/layer.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include <optional>

class QComboBox;
class QPushButton;
class QTreeWidget;
class QToolButton;

namespace starbench::app {

class ImageSession;
class ProcessWindow;
class SteadyText;
struct ProcessIcon;

class WorkflowPanel final : public GuidedPanel {
    Q_OBJECT

  public:
    explicit WorkflowPanel(MainWindow& window);
    void from_history();
    void start(QJsonObject workflow, bool from_document = false);
    void run(int index);
    void append_icon(const ProcessIcon& icon);

  private:
    void refresh() override;
    void library();
    void store(int selected = -1, bool draft = false);
    void select();
    void edit(int index);
    void mark(int index, const QString& state);
    void insert(QJsonObject item);
    void transfer(bool save);
    void save_template();
    void remember_draft(const QString& id, const ProcessIcon& icon);
    void watch_step(ProcessWindow* form, ImageSession* source, const QString& id,
                    std::optional<Target> target);
    [[nodiscard]] int current() const;
    [[nodiscard]] ImageSession* session() const;
    QJsonObject workflow_;
    QJsonArray items_;
    QComboBox* choice_;
    QTreeWidget* list_;
    SteadyText* progress_;
    SteadyText* note_;
    QPushButton* open_;
    QPushButton* skip_;
    QToolButton* menu_;
    QSet<QString> complete_;
    QPointer<ImageSession> last_;
};

} // namespace starbench::app
