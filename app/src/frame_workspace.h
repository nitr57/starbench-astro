// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "open_image_input.h"
#include "process_icon_file.h"

#include <starbench/frame_io.h>

#include <QWidget>
#include <QStringList>

#include <map>

class QComboBox;
class QLineEdit;

namespace starbench::app {

/// GUI side of FrameIO. Choices follow sessions until begin(), then only immutable
/// renders, headers and the result buffers are shared with the worker.
class FrameWorkspace final : public QWidget {
    Q_OBJECT

  public:
    enum class Mode { batch, integration, drizzle };
    explicit FrameWorkspace(QWidget* parent, Mode mode = Mode::batch);

    OpenSessions sessions;
    void refresh();
    QString remember(const QString& name);
    const OpenImageChoice* choice(const QString& key) const;
    QString label(const QString& key) const;
    QString problem(const QString& key) const;
    IconListFile entry(const QString& key, bool used = true, bool marked = false) const;

    bool files() const;
    bool opens() const;
    void use_memory();
    QString folder() const;
    QString destination(const QString& path) const;
    void keep(ProcessIcon& icon) const;
    void restore(const ProcessIcon& icon);

    FrameIO begin(const std::vector<std::filesystem::path>& paths);
    void finish(bool success);

  signals:
    void selected(const QStringList& names);
    void changed();
    void image_made(const std::shared_ptr<Image>& image, const QString& base);

  private:
    void choose();
    Mode mode_;
    QComboBox* destination_;
    QLineEdit* folder_ = nullptr;
    std::map<QString, OpenImageChoice> choices_;
    using Results = std::vector<std::vector<std::pair<std::filesystem::path, Image>>>;
    std::shared_ptr<Results> results_;
};

} // namespace starbench::app
