// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/astro_detective.h>

#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QPushButton;
class QTableView;
class QThreadPool;

namespace starbench::app {

class DecimalSpinBox;
class ImagePair;
class ImageWindow;
class SteadyText;

class AstroDetective : public QWidget {
    Q_OBJECT

  public:
    using Publish = std::function<void(std::shared_ptr<Image>, QString)>;
    AstroDetective(QThreadPool& pool, Publish publish);
    ~AstroDetective() override;

    AstroDetective(const AstroDetective&) = delete;
    AstroDetective& operator=(const AstroDetective&) = delete;
    AstroDetective(AstroDetective&&) = delete;
    AstroDetective& operator=(AstroDetective&&) = delete;

    void set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active);

    [[nodiscard]] const DetectiveResult* result() const { return result_.get(); }
    [[nodiscard]] bool running() const { return cancel_ != nullptr; }

  private:
    class View;
    class Table;
    void inputs_changed();
    void clear();
    void start();
    void stop();
    void show_result(std::shared_ptr<DetectiveResult> result);
    void update_actions();

    QThreadPool& pool_;
    Publish publish_;
    ImagePair* inputs_;
    View* view_;
    Table* model_;
    QTableView* table_;
    DecimalSpinBox* threshold_;
    QPushButton* search_;
    QPushButton* open_;
    QPushButton* fit_;
    SteadyText* state_;
    bool opening_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::shared_ptr<DetectiveResult> result_;
    std::weak_ptr<const Image> reference_;
    std::weak_ptr<const Image> comparison_;
};

} // namespace starbench::app
