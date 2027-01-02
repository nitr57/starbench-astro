// SPDX-License-Identifier: GPL-3.0-or-later

// The actions on the layers of the active image, shared by the Layer menu of the main window, the
// buttons of the layers panel and its context menu:
//
// - New Pixel Layer from Image (a copy of the composite), New Layer from Another Image (a submenu
//   of the other open images: the composite of the one chosen, as a normal layer named after it,
//   ImageSession::add_layer_from_image), New Empty Pixel Layer (black), and New Adjustment Layer
//   with a submenu of the processes that can be one (suits_adjustment_layer, decided from each
//   process's declaration). New layers go directly above the active layer. An adjustment layer
//   made here asks for its process window (adjustment_window_requested), bound to the layer, as
//   soon as the layer exists. The submenu of other images lists every other open image, as
//   Selection from Image does; those that do not fit (layer_from_image_problem: another size or
//   pixel scale, channels without a rule) are disabled with the reason as their tip, and the
//   submenu is disabled with the reason when none fits.
//   It is in the Layer menu, the New Layer button of the layers panel and its context menu.
// - New Image from Layer: a new image window of the active layer's own pixels, or of what a group
//   makes on its own (layer_image; asked for through new_image_requested, which the main window
//   carries out); disabled for an adjustment layer and an empty group, with the reason as its
//   tip. The image itself is not changed.
// - With several layers selected (ImageSession::selected_layers), Duplicate, Remove, Group and
//   Merge Down act on all of them in one step and say how many: "Duplicate 3 Layers", "Merge 3
//   Layers". Merging is disabled, with the engine's reason as its tip, where the picture would
//   change. Every other action acts on the active layer alone.
// - Duplicate, Rename..., Remove, Move Up, Move Down, Hide or Show the active layer. Move Up and
//   Move Down move a layer past the next layer of its group, a group with everything in it, and
//   never into a group; at the top or the bottom of its group they move it out of the group, to
//   just above or below it.
// - Groups: New Group (an empty group above the active layer), Group Layer (the active layer into
//   a new group, Ctrl+G), Ungroup (Ctrl+Shift+G; the group's opacity and mask go with it, as its
//   tip says) and Merge Group (the group into one pixel layer).
// - Clip to Layer Below (Ctrl+Alt+G): the active layer then acts only on the layer below it and
//   shows only where that layer shows; on a clipped layer the same action is Release from Layer
//   Below. Disabled, with the engine's reason as its tip, for a group, the bottom layer of the
//   stack or of a group, and a layer directly above a group.
// - Masks: Add Mask from Selection, Add Mask Showing All (which also resets a mask), Mask from
//   Another Image (a submenu of the other open images: the grey of the one chosen becomes the
//   mask of the active layer, or replaces its mask, ImageSession::set_mask_from_image; images of
//   another size are disabled with the reason, as in New Layer from Another Image), Invert Mask,
//   Remove Mask, Disable Mask (Enable Mask while the mask is off: the layer then shows as without
//   its mask, which it keeps), Hide Mask (only the overlay for this layer), and Edit Mask,
//   which selects the mask for editing.
// - Edit Adjustment Layer...: the process window of the active adjustment layer, with the
//   parameters stored in it.
// - Flatten Adjustment Layer: puts the active adjustment layer into the pixels
//   (ImageSession::flatten_adjustment_layer); Merge Down merges the active layer into the one
//   below it; Flatten Image replaces all layers by one pixel layer of the composite. Each is
//   disabled, with the engine's reason as its tip, where the engine would refuse it.
//
// Every change is a step of the session (ImageSession's layer functions) with this object as its
// owner; what a step reports, or why it was refused, comes out of message. The actions follow
// the session: they are disabled while a step runs and where they would change nothing.

#pragma once

#include "layer_id_stream.h"

#include <starbench/layer.h>
#include <starbench/process.h>

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QAction;
class QMenu;
class QWidget;

namespace starbench::app {

class ImageSession;
class ImageView;
class ImageWindow;
struct StepResult;

class LayerActions : public QObject {
    Q_OBJECT

  public:
    /// dialogs is the parent of the dialog of Rename...
    explicit LayerActions(QWidget* dialogs, QObject* parent = nullptr);
    ~LayerActions() override;

    LayerActions(const LayerActions&) = delete;
    LayerActions& operator=(const LayerActions&) = delete;
    LayerActions(LayerActions&&) = delete;
    LayerActions& operator=(LayerActions&&) = delete;

    /// The session of the active image, or null.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return session_.data(); }

    /// An action by object name, for tests and for driving the actions from outside.
    [[nodiscard]] QAction* action(const QString& object_name) const;
    /// The submenu of New Adjustment Layer.
    [[nodiscard]] QMenu* adjustment_menu() const noexcept { return adjustment_menu_.get(); }
    /// The submenu of New Layer from Another Image; it lists the images when it is about to show
    /// (fill_image_menu).
    [[nodiscard]] QMenu* image_menu() const noexcept { return image_menu_.get(); }
    /// The submenu of Mask from Another Image; it lists the images when it is about to show
    /// (fill_mask_image_menu).
    [[nodiscard]] QMenu* mask_image_menu() const noexcept { return mask_image_menu_.get(); }
    /// The open image windows, of which the submenu of other images lists all but the active
    /// image's; none until it is set.
    void set_open_images(std::function<std::vector<ImageWindow*>()> images);
    /// The open image windows, as set_open_images gives them; none until it is set.
    [[nodiscard]] std::vector<ImageWindow*> open_images() const;
    /// Gives the parameters a new adjustment layer of a process starts with (first_parameters).
    void set_first_parameters(std::function<ParameterSet(const Process&)> parameters);
    /// The parameters a new adjustment layer of the process starts with: what
    /// set_first_parameters gives, the defaults until it is set.
    [[nodiscard]] ParameterSet first_parameters(const Process& process) const;
    /// Fills the menu with all actions in their groups.
    void fill_menu(QMenu* menu) const;
    /// Fills a context menu for the active layer: New Layer from Another Image, which goes above
    /// it, and its own actions.
    void fill_context_menu(QMenu* menu) const;

    // What the actions do; false if there is no image or the session refused.
    bool new_pixel_layer(bool from_composite);
    /// The composite of source becomes a pixel layer above the active layer, named after it.
    bool new_layer_from_image(const ImageWindow& source);
    /// Lists the other open images in the submenu, as it does when it is about to show.
    void fill_image_menu();
    /// The grey of source becomes the mask of the active layer, or replaces its mask.
    bool mask_from_image(const ImageWindow& source);
    /// Lists the other open images in the submenu of Mask from Another Image.
    void fill_mask_image_menu();
    /// An adjustment layer of the process with its first_parameters.
    bool new_adjustment_layer(const Process& process);
    /// The same with these parameters (a process icon's, a process window's): an adjustment
    /// layer directly above the active layer, whose process window then opens bound to it.
    bool new_adjustment_layer(const Process& process, const ParameterSet& parameters);
    bool duplicate(LayerId layer);
    /// Asks for a new image of the layer (new_image_requested); false without an image or such
    /// a layer.
    bool new_image(LayerId layer);
    bool remove(LayerId layer);
    bool rename(LayerId layer, const QString& name);
    /// Moves the layer into the group (LayerId{} for the top level) at the index among its
    /// layers without it, from the bottom (ImageSession::move_layer).
    bool move(LayerId layer, LayerId group, std::size_t index);
    /// Moves the layer one place up or down, as Move Up and Move Down do.
    bool move_by_one(LayerId layer, bool up);
    bool new_group();
    bool group(LayerId layer);
    bool ungroup(LayerId group);
    bool merge_group(LayerId group);
    /// Shows or hides the layer; no step of the history (ImageSession::set_layer_visible).
    bool set_visible(LayerId layer, bool visible);
    bool set_opacity(LayerId layer, double opacity);
    bool set_blend_mode(LayerId layer, BlendMode mode);
    /// Clips the layer to the layer below it, or releases it (ImageSession::set_layer_clipped).
    bool set_clipped(LayerId layer, bool clipped);
    bool add_mask(LayerId layer, bool from_selection);
    bool invert_mask(LayerId layer);
    bool remove_mask(LayerId layer);
    /// Switches the mask of the layer on or off; no step of the history
    /// (ImageSession::set_layer_mask_enabled).
    bool set_mask_enabled(LayerId layer, bool enabled);
    /// Makes the layer, or its mask, the active one (not a step), and the only selected one.
    bool choose(LayerId layer, bool mask);
    /// Selects layers together, active one of them (not a step; ImageSession::select_layers).
    bool select(const std::vector<LayerId>& layers, LayerId active);
    /// Asks for the process window of the adjustment layer; false for a pixel layer.
    bool edit_adjustment(LayerId layer);
    bool flatten_adjustment(LayerId layer);
    bool merge_down(LayerId layer);
    bool flatten_image();
    /// Opens the dialog of Rename... for the layer.
    void ask_name(LayerId layer);

    /// Brings the actions up to date with the session; they do so by themselves.
    void update_actions();

  signals:
    /// The process window of an adjustment layer is wanted: a new layer was made here, or its
    /// settings are to be edited.
    void adjustment_window_requested(starbench::app::ImageSession* session,
                                     starbench::LayerId layer);
    /// A new image of the layer of the session is wanted (New Image from Layer).
    void new_image_requested(starbench::app::ImageSession* session, starbench::LayerId layer);
    /// What a step of these actions reported when it ended, or why it was refused; problem for
    /// failures and refusals.
    void message(const QString& text, bool problem);

  private:
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    /// The active layer, if there is an image.
    [[nodiscard]] std::optional<LayerId> active() const;
    /// Duplicate, Remove, Group and Merge Down as the actions carry them out: on the selected
    /// layers together if there are several, otherwise on the active one.
    bool duplicate_selected();
    bool remove_selected();
    bool group_selected();
    bool merge_selected();
    /// The layers selected together, from the bottom; empty without an image.
    [[nodiscard]] std::vector<LayerId> selected() const;
    [[nodiscard]] ImageView* active_view() const;
    QAction* add(const QString& text, const QString& name, const QString& tip);
    /// The open images but the active one, each with why it cannot be a layer of the active
    /// image (empty if it can).
    [[nodiscard]] std::vector<std::pair<ImageWindow*, QString>> other_images() const;
    /// The same for a mask of the active layer (mask_from_image_problem).
    [[nodiscard]] std::vector<std::pair<ImageWindow*, QString>> other_mask_images() const;
    /// The actions of the active layer, as the context menu has them after the new layers.
    void fill_layer_actions(QMenu* menu) const;

    QWidget* dialogs_;
    QPointer<ImageSession> session_;
    std::vector<QMetaObject::Connection> connections_;
    std::vector<QAction*> actions_;
    std::unique_ptr<QMenu> adjustment_menu_;
    std::unique_ptr<QMenu> image_menu_;
    std::unique_ptr<QMenu> mask_image_menu_;
    std::function<std::vector<ImageWindow*>()> open_images_;
    std::function<ParameterSet(const Process&)> first_parameters_;
    /// Whether the running step of these actions adds an adjustment layer.
    bool adding_adjustment_ = false;
};

} // namespace starbench::app
