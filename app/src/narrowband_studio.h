// SPDX-License-Identifier: GPL-3.0-or-later

// Mix registered monochrome lines from open documents. Each comparison uses the same sources
// as the editable palette. Apply creates a new document and keeps optional RGB stars as a layer.

#pragma once

#include <starbench/channels.h>

#include <QPointer>
#include <QWidget>

#include <array>
#include <functional>
#include <memory>
#include <vector>

class QCheckBox;
class QComboBox;
class QPushButton;
class QThreadPool;

namespace starbench::app {

struct ChannelResult;
class DecimalSpinBox;
class ImageWindow;
class NarrowbandWheel;
class SteadyText;

class NarrowbandStudio : public QWidget {
    Q_OBJECT

  public:
    NarrowbandStudio(QThreadPool& pool, std::function<void(ChannelResult)> finished,
                     QWidget* parent = nullptr);
    ~NarrowbandStudio() override;

    void set_open_images(const std::vector<ImageWindow*>& windows);

    /// The editable mix, in H-alpha, O III, S II order, before automatic normalisation.
    using Colours = std::array<ChannelColour, 3>;
    [[nodiscard]] Colours colours() const;

    /// Portable JSON contains just the colours, contributions and normalisation choice.
    [[nodiscard]] QByteArray palette_json() const;
    bool load_palette(const QByteArray& json);

    /// The edited preview (0), then SHO, HSO, HOO and H[HO]O.
    [[nodiscard]] QImage preview_image(std::size_t index) const;

    /// Starts a full-resolution combination on a worker, unless busy or the mix is incomplete.
    bool apply();

  private:
    struct Row {
        NarrowbandWheel* wheel = nullptr;
        DecimalSpinBox* hue = nullptr;
        DecimalSpinBox* saturation = nullptr;
        DecimalSpinBox* strength = nullptr;
    };
    struct Preview;
    struct Inputs;

    void refresh_images();
    [[nodiscard]] ImageWindow* selected(std::size_t index) const;
    void set_colours(const Colours& colours);
    void transfer_palette(bool save);
    [[nodiscard]] Inputs inputs(bool with_headers = false) const;
    void update_preview(bool comparisons = true);
    void render_preview();

    QThreadPool& pool_;
    std::function<void(ChannelResult)> finished_;
    std::vector<QPointer<ImageWindow>> windows_;
    std::array<QComboBox*, 4> images_{};
    std::array<Row, 3> rows_{};
    QCheckBox* normalise_ = nullptr;
    QComboBox* blend_ = nullptr;
    QCheckBox* stretch_ = nullptr;
    SteadyText* message_ = nullptr;
    QPushButton* apply_ = nullptr;
    std::unique_ptr<Preview> preview_;
    bool applying_ = false;
};

} // namespace starbench::app
