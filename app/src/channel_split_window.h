// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Split Channels window: takes the active colour image apart into the components of a colour
// space (starbench/channels.h). The space is chosen, each component can be left out, and each
// new image can be given a name; a name left empty is the image's name with the suffix of the
// component, which the field shows. The window asks its owner to split; it runs nothing itself.
#pragma once

#include <starbench/channels.h>

#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace starbench::app {

class SteadyText;

/// What the window asks for: the space, which components, and the names of their images (empty
/// for the name the engine's suffix gives).
struct ChannelSplitRequest {
    ColourSpace space = ColourSpace::rgb;
    std::array<bool, colour_channel_count> wanted{true, true, true};
    std::array<QString, colour_channel_count> names;
};

class ChannelSplitWindow : public QWidget {
    Q_OBJECT

  public:
    explicit ChannelSplitWindow(std::function<void(const ChannelSplitRequest&)> split,
                                QWidget* parent = nullptr);

    /// The image that would be split: its name, or an empty one if the active image is not a
    /// colour image, with which nothing can be split.
    void set_source(const QString& name);

    void choose_space(ColourSpace space);
    [[nodiscard]] ColourSpace space() const;
    void set_wanted(std::size_t component, bool wanted);
    void set_name(std::size_t component, const QString& name);
    /// The request as the window stands.
    [[nodiscard]] ChannelSplitRequest request() const;
    /// The name the image of the component gets with its field left empty.
    [[nodiscard]] QString default_name(std::size_t component) const;
    [[nodiscard]] bool can_split() const;
    /// Asks the owner to split; false if there is nothing to split.
    bool split();

    [[nodiscard]] QPushButton* split_button() const noexcept { return split_button_; }
    [[nodiscard]] QString message() const;

  private:
    void update_rows();

    std::function<void(const ChannelSplitRequest&)> split_;
    QString source_;
    QComboBox* space_box_ = nullptr;
    std::array<QCheckBox*, colour_channel_count> boxes_{};
    std::array<QLineEdit*, colour_channel_count> names_{};
    SteadyText* message_ = nullptr;
    QPushButton* split_button_ = nullptr;
};

} // namespace starbench::app
