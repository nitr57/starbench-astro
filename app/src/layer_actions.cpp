// SPDX-License-Identifier: GPL-3.0-or-later

#include "layer_actions.h"

#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "process_catalogue.h"

#include <starbench/document.h>

#include <QAction>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QWidget>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

/// The processes that can be adjustment layers, by their declarations.
std::vector<const Process*> adjustment_processes() {
    std::vector<const Process*> found;
    for (const Process* process : all_processes()) {
        if (suits_adjustment_layer(process->declaration())) {
            found.push_back(process);
        }
    }
    return found;
}

QString image_menu_tip() {
    return LayerActions::tr("Adds a pixel layer above the active one that holds what another open "
                            "image of the same size and pixel scale shows, its layers flattened, "
                            "such as the stars of a star removal for the starless image. The layer "
                            "starts normal: set its blend mode to Add for a linear image, to "
                            "Screen for a stretched one.");
}

QString new_image_tip() {
    return LayerActions::tr("Opens a new image that holds only the pixels of the active layer, "
                            "without its mask and opacity; of a group, what its layers make on "
                            "their own. The image itself is not changed.");
}

QString mask_image_menu_tip() {
    return LayerActions::tr("Makes the grey of another open image of the same size the mask of "
                            "the active layer, or replaces its mask: what that image shows, its "
                            "layers flattened, a colour image by its luminance, limited to 0 to "
                            "1. The layer shows where that image is bright.");
}

// Of the commands that act on several selected layers together, for one and for several.

QString duplicate_tip(bool several = false) {
    return several ? LayerActions::tr("Adds copies of the selected layers, with their masks and "
                                      "the layers clipped to them, together above the topmost of "
                                      "them. The copies are selected then.")
                   : LayerActions::tr("Adds a copy of the active layer directly above it, with its "
                                      "mask.");
}

QString remove_tip(bool several = false) {
    return several
               ? LayerActions::tr("Removes the selected layers. An image keeps at least one pixel "
                                  "layer.")
               : LayerActions::tr("Removes the active layer. An image keeps at least one pixel "
                                  "layer.");
}

QString group_tip(bool several = false) {
    return several ? LayerActions::tr("Puts the selected layers and the layers clipped to them "
                                      "into a new group at the place of the topmost of them. The "
                                      "image looks the same if they lie directly above each other. "
                                      "A layer clipped to one that is not selected is released.")
                   : LayerActions::tr("Puts the active layer into a new group at its place. The "
                                      "image looks the same.");
}

QString merge_tip(bool several = false) {
    return several ? LayerActions::tr("Merges the selected layers and the layers clipped to them "
                                      "into the lowest of them, with their opacities, masks and "
                                      "blend modes. The image looks the same.")
                   : LayerActions::tr("Merges the active layer into the layer below it, with its "
                                      "opacity, mask and blend mode. The image looks the same.");
}

QString clip_tip() {
    return LayerActions::tr("Clips the active layer to the layer below it: it then acts only on "
                            "that layer and shows only where it shows, through that layer's "
                            "opacity, mask and blend mode. A hidden base hides its clipped layers "
                            "too.");
}

QString release_tip() {
    return LayerActions::tr("Releases the active layer from the layer below it: it acts on "
                            "everything below it again. Layers clipped above it then clip to it.");
}

} // namespace

LayerActions::LayerActions(QWidget* dialogs, QObject* parent)
    : QObject(parent), dialogs_(dialogs), adjustment_menu_(std::make_unique<QMenu>()) {
    adjustment_menu_->setTitle(tr("New &Adjustment Layer"));
    adjustment_menu_->setObjectName(QStringLiteral("new_adjustment_layer"));
    adjustment_menu_->setToolTipsVisible(true);
    // In the groups of the tool panel, so that the processes are where the user knows them; the
    // commands on channels are no adjustments.
    const std::vector<const Process*> suitable = adjustment_processes();
    for (const CatalogueGroup& group : catalogue_groups(suitable, {})) {
        adjustment_menu_->addSection(group.title);
        for (const CatalogueEntry& listed : group.entries) {
            const Process* process = listed.process();
            QAction* entry = adjustment_menu_->addAction(to_qstring(process->declaration().label) +
                                                         QStringLiteral("..."));
            entry->setObjectName(QStringLiteral("adjustment_") +
                                 to_qstring(process->declaration().identifier));
            entry->setToolTip(to_qstring(process->declaration().summary));
            entry->setStatusTip(to_qstring(process->declaration().summary));
            connect(entry, &QAction::triggered, this,
                    [this, process] { new_adjustment_layer(*process); });
        }
    }

    image_menu_ = std::make_unique<QMenu>();
    image_menu_->setTitle(tr("New Layer from Ano&ther Image"));
    image_menu_->setObjectName(QStringLiteral("new_layer_from_image"));
    image_menu_->setToolTipsVisible(true);
    image_menu_->menuAction()->setObjectName(QStringLiteral("new_layer_from_image_action"));
    image_menu_->menuAction()->setStatusTip(image_menu_tip());
    connect(image_menu_.get(), &QMenu::aboutToShow, this, &LayerActions::fill_image_menu);

    mask_image_menu_ = std::make_unique<QMenu>();
    mask_image_menu_->setTitle(tr("Mask &from Another Image"));
    mask_image_menu_->setObjectName(QStringLiteral("mask_from_image"));
    mask_image_menu_->setToolTipsVisible(true);
    mask_image_menu_->menuAction()->setObjectName(QStringLiteral("mask_from_image_action"));
    mask_image_menu_->menuAction()->setStatusTip(mask_image_menu_tip());
    connect(mask_image_menu_.get(), &QMenu::aboutToShow, this, &LayerActions::fill_mask_image_menu);

    connect(add(tr("New Pixel Layer from &Image"), QStringLiteral("new_pixel_layer"),
                tr("Adds a pixel layer above the active one with a copy of what the image shows "
                   "now.")),
            &QAction::triggered, this, [this] { new_pixel_layer(true); });
    action(QStringLiteral("new_pixel_layer"))
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    connect(add(tr("New &Empty Pixel Layer"), QStringLiteral("new_empty_layer"),
                tr("Adds a black pixel layer above the active one. It covers what lies below "
                   "it until you lower its opacity or give it a mask.")),
            &QAction::triggered, this, [this] { new_pixel_layer(false); });
    connect(add(tr("&Duplicate Layer"), QStringLiteral("duplicate_layer"), duplicate_tip()),
            &QAction::triggered, this, [this] { duplicate_selected(); });
    action(QStringLiteral("duplicate_layer"))->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_J));
    connect(
        add(tr("New Image &from Layer"), QStringLiteral("new_image_from_layer"), new_image_tip()),
        &QAction::triggered, this, [this] {
            if (const auto layer = active()) {
                new_image(*layer);
            }
        });
    connect(add(tr("Re&name Layer..."), QStringLiteral("rename_layer"),
                tr("Gives the active layer another name.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    ask_name(*layer);
                }
            });
    connect(add(tr("&Remove Layer"), QStringLiteral("remove_layer"), remove_tip()),
            &QAction::triggered, this, [this] { remove_selected(); });
    connect(add(tr("Move Layer &Up"), QStringLiteral("move_layer_up"),
                tr("Moves the active layer one place up in the stack, past a whole group; at the "
                   "top of a group it moves out of it.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    move_by_one(*layer, true);
                }
            });
    action(QStringLiteral("move_layer_up"))
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketRight));
    connect(add(tr("Move Layer Do&wn"), QStringLiteral("move_layer_down"),
                tr("Moves the active layer one place down in the stack, past a whole group; at "
                   "the bottom of a group it moves out of it.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    move_by_one(*layer, false);
                }
            });
    action(QStringLiteral("move_layer_down"))
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketLeft));
    connect(add(tr("&Hide Layer"), QStringLiteral("hide_layer"),
                tr("Hides the active layer, or shows it again. A hidden layer takes no part in "
                   "what the image shows and what is saved. Showing and hiding is no step of the "
                   "history: undo and redo leave it as it is.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    set_visible(*layer, !session_->document().layer(*layer).visible());
                }
            });
    connect(add(tr("Add Mask from &Selection"), QStringLiteral("add_mask_from_selection"),
                tr("Turns the selection into a mask on the active layer and clears the selection. "
                   "Undo restores both in one step.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    add_mask(*layer, true);
                }
            });
    connect(add(tr("Add Mask Showing &All"), QStringLiteral("add_mask_showing_all"),
                tr("Gives the active layer a white mask that hides nothing, or resets its mask "
                   "to white.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    add_mask(*layer, false);
                }
            });
    connect(add(tr("In&vert Mask"), QStringLiteral("invert_mask"),
                tr("Inverts the mask of the active layer: what it showed is hidden and the "
                   "other way round.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    invert_mask(*layer);
                }
            });
    connect(add(tr("Remove &Mask"), QStringLiteral("remove_mask"),
                tr("Removes the mask of the active layer; the layer then shows everywhere.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    remove_mask(*layer);
                }
            });
    connect(add(tr("Disa&ble Mask"), QStringLiteral("disable_mask"),
                tr("Switches the mask of the active layer off, so that the layer shows as without "
                   "it, or on again. The mask is kept and can still be painted on. Switching is no "
                   "step of the history: undo and redo leave it as it is.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    set_mask_enabled(*layer, !session_->document().layer(*layer).mask_enabled());
                }
            });
    QAction* overlay = add(tr("Hide Mask"), QStringLiteral("hide_mask"),
                           tr("Hides or shows this layer’s mask overlay. The mask keeps its effect "
                              "and the editing target stays the same."));
    overlay->setShortcut(QKeySequence(Qt::Key_M));
    overlay->setAutoRepeat(false);
    connect(overlay, &QAction::triggered, this, [this] {
        if (auto* view = active_view()) {
            view->toggle_mask_overlay();
        }
    });
    QAction* on_mask = add(tr("Edit Mas&k"), QStringLiteral("act_on_mask"),
                           tr("Selects the mask for editing. Clear the check mark to edit pixels "
                              "again. The mask keeps its effect either way."));
    on_mask->setCheckable(true);
    connect(on_mask, &QAction::triggered, this, [this](bool on) {
        if (const auto layer = active()) {
            choose(*layer, on);
        }
        update_actions();
    });
    connect(add(tr("Edit Adjustment &Layer..."), QStringLiteral("edit_adjustment_layer"),
                tr("Opens the process window of the active adjustment layer with the settings "
                   "stored in it.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    edit_adjustment(*layer);
                }
            });
    connect(add(tr("&Flatten Adjustment Layer"), QStringLiteral("flatten_adjustment_layer"),
                tr("Puts what the active adjustment layer does into the pixels of the layer below "
                   "it and removes the adjustment layer. The image looks the same.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    flatten_adjustment(*layer);
                }
            });
    connect(add(tr("Merge &Down"), QStringLiteral("merge_down"), merge_tip()), &QAction::triggered,
            this, [this] { merge_selected(); });
    action(QStringLiteral("merge_down"))->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    connect(add(tr("New &Group"), QStringLiteral("new_group"),
                tr("Adds an empty group above the active layer. The layers in a group act on "
                   "what lies below it as without the group; the group's opacity and mask then "
                   "mix their result with what lies below it. Drag layers into it.")),
            &QAction::triggered, this, [this] { new_group(); });
    connect(add(tr("Group La&yer"), QStringLiteral("group_layer"), group_tip()),
            &QAction::triggered, this, [this] { group_selected(); });
    action(QStringLiteral("group_layer"))->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    connect(add(tr("Ungr&oup"), QStringLiteral("ungroup"),
                tr("Removes the active group and leaves its layers where it was. The group's "
                   "opacity and mask are dropped, and a hidden group's layers show.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    ungroup(*layer);
                }
            });
    action(QStringLiteral("ungroup"))->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    connect(add(tr("&Clip to Layer Below"), QStringLiteral("clip_layer"), clip_tip()),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    set_clipped(*layer, !session_->document().layer(*layer).clipped());
                }
            });
    action(QStringLiteral("clip_layer"))->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_G));
    connect(add(tr("Merge Grou&p"), QStringLiteral("merge_group"),
                tr("Makes the active group one pixel layer with its opacity and mask. The image "
                   "looks the same.")),
            &QAction::triggered, this, [this] {
                if (const auto layer = active()) {
                    merge_group(*layer);
                }
            });
    connect(add(tr("Flatten &Image"), QStringLiteral("flatten_image"),
                tr("Replaces all layers by one pixel layer that holds what the image shows. "
                   "Hidden layers are dropped.")),
            &QAction::triggered, this, [this] { flatten_image(); });
    action(QStringLiteral("flatten_image"))
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    update_actions();
}

LayerActions::~LayerActions() {
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
}

QAction* LayerActions::add(const QString& text, const QString& name, const QString& tip) {
    auto* entry = new QAction(text, this);
    entry->setObjectName(name);
    entry->setStatusTip(tip);
    entry->setToolTip(tip);
    actions_.push_back(entry);
    return entry;
}

QAction* LayerActions::action(const QString& object_name) const {
    for (QAction* entry : actions_) {
        if (entry->objectName() == object_name) {
            return entry;
        }
    }
    return nullptr;
}

void LayerActions::fill_menu(QMenu* menu) const {
    menu->setToolTipsVisible(true);
    menu->addAction(action(QStringLiteral("new_pixel_layer")));
    menu->addMenu(image_menu_.get());
    menu->addAction(action(QStringLiteral("new_empty_layer")));
    menu->addMenu(adjustment_menu_.get());
    menu->addAction(action(QStringLiteral("new_group")));
    menu->addSeparator();
    fill_layer_actions(menu);
}

void LayerActions::fill_context_menu(QMenu* menu) const {
    menu->setToolTipsVisible(true);
    menu->addMenu(image_menu_.get());
    menu->addSeparator();
    fill_layer_actions(menu);
}

void LayerActions::fill_layer_actions(QMenu* menu) const {
    for (const char* name :
         {"duplicate_layer", "new_image_from_layer", "rename_layer", "remove_layer"}) {
        menu->addAction(action(QString::fromLatin1(name)));
    }
    menu->addSeparator();
    for (const char* name : {"move_layer_up", "move_layer_down", "hide_layer", "clip_layer"}) {
        menu->addAction(action(QString::fromLatin1(name)));
    }
    menu->addSeparator();
    for (const char* name : {"group_layer", "ungroup", "merge_group"}) {
        menu->addAction(action(QString::fromLatin1(name)));
    }
    menu->addSeparator();
    menu->addAction(action(QStringLiteral("add_mask_from_selection")));
    menu->addAction(action(QStringLiteral("add_mask_showing_all")));
    menu->addMenu(mask_image_menu_.get());
    for (const char* name :
         {"invert_mask", "remove_mask", "disable_mask", "hide_mask", "act_on_mask"}) {
        menu->addAction(action(QString::fromLatin1(name)));
    }
    menu->addSeparator();
    menu->addAction(action(QStringLiteral("edit_adjustment_layer")));
    menu->addAction(action(QStringLiteral("flatten_adjustment_layer")));
    menu->addSeparator();
    menu->addAction(action(QStringLiteral("merge_down")));
    menu->addAction(action(QStringLiteral("flatten_image")));
}

void LayerActions::set_session(ImageSession* session) {
    if (session == session_ && session != nullptr) {
        update_actions();
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    adding_adjustment_ = false;
    session_ = session;
    if (session_) {
        connections_.push_back(connect(session_.data(), &ImageSession::history_changed, this,
                                       &LayerActions::update_actions));
        connections_.push_back(connect(session_.data(), &ImageSession::active_layer_changed, this,
                                       &LayerActions::update_actions));
        connections_.push_back(connect(session_.data(), &ImageSession::selected_layers_changed,
                                       this, &LayerActions::update_actions));
        connections_.push_back(connect(session_.data(), &ImageSession::busy_changed, this,
                                       &LayerActions::update_actions));
        connections_.push_back(connect(session_.data(), &ImageSession::step_finished, this,
                                       &LayerActions::step_finished));
        connections_.push_back(connect(session_.data(), &ImageSession::step_refused, this,
                                       &LayerActions::step_refused));
        connections_.push_back(connect(session_.data(), &QObject::destroyed, this, [this] {
            connections_.clear();
            update_actions();
        }));
    }
    update_actions();
}

std::optional<LayerId> LayerActions::active() const {
    if (!session_) {
        return std::nullopt;
    }
    return session_->document().active_layer();
}

std::vector<LayerId> LayerActions::selected() const {
    return session_ ? session_->selected_layers() : std::vector<LayerId>{};
}

ImageView* LayerActions::active_view() const {
    for (ImageWindow* window : open_images()) {
        if (&window->session() == session_) {
            return &window->view();
        }
    }
    return nullptr;
}

void LayerActions::update_actions() {
    const ImageSession* current = session_.data();
    const bool free = current != nullptr && !current->busy();
    const Document* document = current != nullptr ? &current->document() : nullptr;
    const Layer* layer = document != nullptr ? &document->layer(document->active_layer()) : nullptr;
    const std::size_t count = document != nullptr ? document->layer_count() : 0;
    const std::vector<LayerId> together = selected();
    const bool several = together.size() > 1;
    const bool has_mask = layer != nullptr && layer->mask() != nullptr;
    const auto set = [this](const char* name, bool enabled) {
        action(QString::fromLatin1(name))->setEnabled(enabled);
    };
    set("new_pixel_layer", free);
    set("new_empty_layer", free);
    adjustment_menu_->setEnabled(free);
    for (QAction* entry : adjustment_menu_->actions()) {
        entry->setEnabled(free);
    }
    const bool group = layer != nullptr && layer->kind() == LayerKind::group;
    // Moving one place stops only at the top or the bottom of the stack's top level.
    const bool top_level = layer != nullptr && layer->parent() == LayerId{};
    const std::size_t siblings = layer != nullptr ? document->children(layer->parent()).size() : 0;
    const std::size_t index = layer != nullptr ? index_in_group(*document, layer->id()) : 0;
    set("duplicate_layer", free);
    set("rename_layer", free);
    set("remove_layer", free && !removes_every_pixel_layer(*document, together));
    set("move_layer_up", free && layer != nullptr && (!top_level || index + 1 < siblings));
    set("move_layer_down", free && layer != nullptr && (!top_level || index > 0));
    set("new_group", free);
    set("group_layer", free);
    set("ungroup", free && group);
    set("merge_group", free && group && !document->children(layer->id()).empty());
    // The commands on several layers say on how many they act.
    const auto word = [this](const char* name, const QString& text, const QString& tip) {
        QAction* entry = action(QString::fromLatin1(name));
        entry->setText(text);
        entry->setStatusTip(tip);
        entry->setToolTip(tip);
    };
    const QString number = QString::number(together.size());
    word("remove_layer",
         several ? tr("&Remove %1 Layers").arg(number)
         : group ? tr("&Remove Group")
                 : tr("&Remove Layer"),
         remove_tip(several));
    word("duplicate_layer",
         several ? tr("&Duplicate %1 Layers").arg(number)
         : group ? tr("&Duplicate Group")
                 : tr("&Duplicate Layer"),
         duplicate_tip(several));
    word("group_layer", several ? tr("Group %1 La&yers").arg(number) : tr("Group La&yer"),
         group_tip(several));
    word("merge_down", several ? tr("&Merge %1 Layers").arg(number) : tr("Merge &Down"),
         merge_tip(several));
    action(QStringLiteral("new_image_from_layer"))
        ->setText(group ? tr("New Image &from Group") : tr("New Image &from Layer"));
    action(QStringLiteral("rename_layer"))
        ->setText(group ? tr("Re&name Group...") : tr("Re&name Layer..."));
    action(QStringLiteral("move_layer_up"))
        ->setText(group ? tr("Move Group &Up") : tr("Move Layer &Up"));
    action(QStringLiteral("move_layer_down"))
        ->setText(group ? tr("Move Group Do&wn") : tr("Move Layer Do&wn"));
    set("hide_layer", free);
    const bool hidden = layer != nullptr && !layer->visible();
    action(QStringLiteral("hide_layer"))
        ->setText(group ? (hidden ? tr("S&how Group") : tr("&Hide Group"))
                        : (hidden ? tr("S&how Layer") : tr("&Hide Layer")));
    set("add_mask_from_selection", free && document->selection().has_value());
    set("add_mask_showing_all", free);
    action(QStringLiteral("add_mask_showing_all"))
        ->setText(has_mask ? tr("Reset Mask to Show &All") : tr("Add Mask Showing &All"));
    set("invert_mask", free && has_mask);
    set("remove_mask", free && has_mask);
    set("disable_mask", free && has_mask);
    action(QStringLiteral("disable_mask"))
        ->setText(has_mask && !layer->mask_enabled() ? tr("Ena&ble Mask") : tr("Disa&ble Mask"));
    const auto* view = has_mask ? active_view() : nullptr;
    const bool shows_selection = view && !current->shown().mask;
    QAction* overlay = action(QStringLiteral("hide_mask"));
    overlay->setEnabled(view && !shows_selection);
    overlay->setText(view && !shows_selection && view->overlay_in_use() == SelectionOverlay::hidden
                         ? tr("Show Mask")
                         : tr("Hide Mask"));
    overlay->setToolTip(shows_selection
                            ? tr("The overlay shows a selection. Click the mask thumbnail to "
                                 "view the mask.")
                            : overlay->statusTip());
    set("act_on_mask", free && has_mask);
    action(QStringLiteral("act_on_mask"))
        ->setChecked(has_mask && document != nullptr && document->mask_selected());
    set("edit_adjustment_layer", layer != nullptr && layer->kind() == LayerKind::adjustment);
    // Where the engine would refuse, the action says why in its tip.
    const auto set_with_problem = [&](const char* name, const std::optional<QString>& problem) {
        QAction* entry = action(QString::fromLatin1(name));
        entry->setEnabled(free && !problem);
        entry->setToolTip(problem ? *problem : entry->statusTip());
    };
    const auto engine = [](const std::optional<std::string>& problem) {
        return problem ? std::optional<QString>(to_qstring(*problem)) : std::nullopt;
    };
    std::optional<QString> flatten_problem = tr("The active layer is not an adjustment layer.");
    std::optional<QString> merge_problem = QString();
    std::optional<QString> flatten_image_problem = QString();
    if (layer != nullptr) {
        if (layer->kind() == LayerKind::adjustment) {
            flatten_problem = engine(document->flatten_problem(layer->id()));
        }
        merge_problem = engine(several ? document->merge_layers_problem(together)
                                       : document->merge_down_problem(layer->id()));
        flatten_image_problem.reset();
        if (count == 1 && !saving_flattens(*document) &&
            document->layer_at(0).blend_mode() == BlendMode::normal) {
            flatten_image_problem = tr("The image is a single layer already.");
        }
    }
    // Making an image reads the layer only: it works while a step runs, as File > Duplicate.
    const QString image_of_layer_problem =
        layer != nullptr ? layer_image_problem(*document, layer->id()) : QString();
    QAction* image_of_layer = action(QStringLiteral("new_image_from_layer"));
    image_of_layer->setEnabled(current != nullptr && layer != nullptr &&
                               image_of_layer_problem.isEmpty());
    // Why it is disabled shows in the status line too: this command has no other place to say it.
    const QString image_of_layer_tip =
        image_of_layer_problem.isEmpty() ? new_image_tip() : image_of_layer_problem;
    image_of_layer->setToolTip(image_of_layer_tip);
    image_of_layer->setStatusTip(image_of_layer_tip);
    // Clip to Layer Below, or Release from Layer Below on a clipped layer.
    const bool clipped = layer != nullptr && layer->clipped();
    QAction* clip = action(QStringLiteral("clip_layer"));
    clip->setText(clipped ? tr("&Release from Layer Below") : tr("&Clip to Layer Below"));
    clip->setStatusTip(clipped ? release_tip() : clip_tip());
    std::optional<QString> clip_problem = QString();
    if (layer != nullptr) {
        clip_problem = clipped ? std::nullopt : engine(document->clip_problem(layer->id()));
    }
    set_with_problem("clip_layer", clip_problem);
    set_with_problem("flatten_adjustment_layer", flatten_problem);
    set_with_problem("merge_down", merge_problem);
    set_with_problem("flatten_image", flatten_image_problem);

    // The submenu of other images, disabled with the reason when no image fits.
    std::optional<QString> image_problem;
    if (current != nullptr) {
        const std::vector<std::pair<ImageWindow*, QString>> others = other_images();
        if (others.empty()) {
            image_problem = tr("No other image is open. Open the image whose picture is to "
                               "become a layer, such as the stars of a star removal.");
        } else if (std::none_of(others.begin(), others.end(),
                                [](const auto& other) { return other.second.isEmpty(); })) {
            image_problem = others.size() == 1
                                ? others.front().second
                                : tr("None of the other open images fits: a layer from another "
                                     "image needs the size of %1, %2 × %3 pixels, its pixel scale "
                                     "where both images give one, and its channels or a single "
                                     "one.")
                                      .arg(current->name())
                                      .arg(document->width())
                                      .arg(document->height());
        }
    }
    QAction* image_entry = image_menu_->menuAction();
    image_entry->setEnabled(free && !image_problem);
    image_entry->setToolTip(image_problem ? *image_problem : image_entry->statusTip());

    // The same for a mask: only the size matters.
    std::optional<QString> mask_problem;
    if (current != nullptr) {
        const std::vector<std::pair<ImageWindow*, QString>> others = other_mask_images();
        if (others.empty()) {
            mask_problem = tr("No other image is open. Open the image whose grey is to become "
                              "the mask.");
        } else if (std::none_of(others.begin(), others.end(),
                                [](const auto& other) { return other.second.isEmpty(); })) {
            mask_problem = others.size() == 1
                               ? others.front().second
                               : tr("None of the other open images fits: a mask from another "
                                    "image needs the size of %1, %2 × %3 pixels.")
                                     .arg(current->name())
                                     .arg(document->width())
                                     .arg(document->height());
        }
    }
    QAction* mask_entry = mask_image_menu_->menuAction();
    mask_entry->setEnabled(free && !mask_problem);
    mask_entry->setToolTip(mask_problem ? *mask_problem : mask_entry->statusTip());
}

bool LayerActions::new_pixel_layer(bool from_composite) {
    return session_ && session_->add_pixel_layer(this, from_composite);
}

std::vector<ImageWindow*> LayerActions::open_images() const {
    return open_images_ ? open_images_() : std::vector<ImageWindow*>{};
}

void LayerActions::set_open_images(std::function<std::vector<ImageWindow*>()> images) {
    open_images_ = std::move(images);
    update_actions();
}

void LayerActions::set_first_parameters(std::function<ParameterSet(const Process&)> parameters) {
    first_parameters_ = std::move(parameters);
}

ParameterSet LayerActions::first_parameters(const Process& process) const {
    return first_parameters_ ? first_parameters_(process) : process.default_parameters();
}

std::vector<std::pair<ImageWindow*, QString>> LayerActions::other_images() const {
    std::vector<std::pair<ImageWindow*, QString>> others;
    if (!session_ || !open_images_) {
        return others;
    }
    for (ImageWindow* window : open_images_()) {
        if (window == nullptr || &window->session() == session_.data() ||
            !window->session().image()) {
            continue;
        }
        others.emplace_back(window,
                            layer_from_image_problem(
                                session_->document(), session_->name(), *window->session().image(),
                                window->session().document().metadata(), window->session().name()));
    }
    return others;
}

void LayerActions::fill_image_menu() {
    image_menu_->clear();
    for (const auto& [window, problem] : other_images()) {
        const Image& image = *window->session().image();
        const QString name = window->session().name();
        const Document& document = session_->document();
        QString text = name;
        if (!problem.isEmpty()) {
            // In the order layer_from_image_problem checks: size, pixel scale, channels.
            const std::optional<double> scale =
                image_pixel_scale(window->session().document().metadata());
            const std::optional<double> own_scale = image_pixel_scale(document.metadata());
            if (image.width() != document.width() || image.height() != document.height()) {
                text = tr("%1 (%2 × %3: another size)")
                           .arg(name)
                           .arg(image.width())
                           .arg(image.height());
            } else if (scale && own_scale && pixel_scales_differ(*scale, *own_scale)) {
                text = tr("%1 (%2″ per pixel: another scale)")
                           .arg(name, QString::number(*scale, 'f', 3));
            } else {
                // A single channel always fits: this image has several.
                text = tr("%1 (%2 channels)").arg(name).arg(image.channels());
            }
        }
        const QString conversion = layer_from_image_conversion(document, image);
        // A '&' in a name would mark a shortcut letter.
        QAction* entry =
            image_menu_->addAction(QString(text).replace(QLatin1Char('&'), QStringLiteral("&&")));
        entry->setEnabled(problem.isEmpty() && !session_->busy());
        entry->setToolTip(!problem.isEmpty() ? problem
                          : conversion.isEmpty()
                              ? tr("Adds what %1 shows as a layer above the active one.").arg(name)
                              : tr("Adds what %1 shows as a layer above the active one: %2.")
                                    .arg(name, conversion));
        const QPointer<ImageWindow> source(window);
        connect(entry, &QAction::triggered, this, [this, source] {
            if (source) {
                new_layer_from_image(*source);
            }
        });
    }
}

bool LayerActions::new_layer_from_image(const ImageWindow& source) {
    return session_ && session_->add_layer_from_image(this, source.session().image(),
                                                      source.session().document().metadata(),
                                                      source.session().name());
}

std::vector<std::pair<ImageWindow*, QString>> LayerActions::other_mask_images() const {
    std::vector<std::pair<ImageWindow*, QString>> others;
    if (!session_ || !open_images_) {
        return others;
    }
    for (ImageWindow* window : open_images_()) {
        if (window == nullptr || &window->session() == session_.data() ||
            !window->session().image()) {
            continue;
        }
        others.emplace_back(window, mask_from_image_problem(session_->document(), session_->name(),
                                                            *window->session().image(),
                                                            window->session().name()));
    }
    return others;
}

void LayerActions::fill_mask_image_menu() {
    mask_image_menu_->clear();
    for (const auto& [window, problem] : other_mask_images()) {
        const Image& image = *window->session().image();
        const QString name = window->session().name();
        const QString text =
            problem.isEmpty()
                ? name
                : tr("%1 (%2 × %3: another size)").arg(name).arg(image.width()).arg(image.height());
        // A '&' in a name would mark a shortcut letter.
        QAction* entry = mask_image_menu_->addAction(
            QString(text).replace(QLatin1Char('&'), QStringLiteral("&&")));
        entry->setEnabled(problem.isEmpty() && !session_->busy());
        entry->setToolTip(
            problem.isEmpty()
                ? tr("Makes the grey of what %1 shows the mask of the active layer.").arg(name)
                : problem);
        const QPointer<ImageWindow> source(window);
        connect(entry, &QAction::triggered, this, [this, source] {
            if (source) {
                mask_from_image(*source);
            }
        });
    }
}

bool LayerActions::mask_from_image(const ImageWindow& source) {
    const auto layer = active();
    return layer && session_->set_mask_from_image(this, *layer, source.session().image(),
                                                  source.session().name());
}

bool LayerActions::new_adjustment_layer(const Process& process) {
    return new_adjustment_layer(process, first_parameters(process));
}

bool LayerActions::new_adjustment_layer(const Process& process, const ParameterSet& parameters) {
    if (!session_) {
        return false;
    }
    adding_adjustment_ = session_->add_adjustment_layer(this, process, parameters);
    return adding_adjustment_;
}

bool LayerActions::duplicate_selected() {
    const std::vector<LayerId> layers = selected();
    return layers.size() > 1 ? session_->duplicate_layers(this, layers)
                             : !layers.empty() && duplicate(layers.front());
}

bool LayerActions::remove_selected() {
    const std::vector<LayerId> layers = selected();
    return layers.size() > 1 ? session_->remove_layers(this, layers)
                             : !layers.empty() && remove(layers.front());
}

bool LayerActions::group_selected() {
    const std::vector<LayerId> layers = selected();
    return layers.size() > 1 ? session_->group_layers(this, layers)
                             : !layers.empty() && group(layers.front());
}

bool LayerActions::merge_selected() {
    const std::vector<LayerId> layers = selected();
    return layers.size() > 1 ? session_->merge_layers(this, layers)
                             : !layers.empty() && merge_down(layers.front());
}

bool LayerActions::duplicate(LayerId layer) {
    return session_ && session_->duplicate_layer(this, layer);
}

bool LayerActions::new_image(LayerId layer) {
    if (!session_ || !session_->document().contains(layer)) {
        return false;
    }
    emit new_image_requested(session_.data(), layer);
    return true;
}

bool LayerActions::remove(LayerId layer) { return session_ && session_->remove_layer(this, layer); }

bool LayerActions::rename(LayerId layer, const QString& name) {
    return session_ && session_->rename_layer(this, layer, name);
}

bool LayerActions::move(LayerId layer, LayerId group, std::size_t index) {
    return session_ && session_->move_layer(this, layer, group, index);
}

bool LayerActions::move_by_one(LayerId layer, bool up) {
    if (!session_ || !session_->document().contains(layer)) {
        return false;
    }
    const Document& document = session_->document();
    const LayerId parent = document.layer(layer).parent();
    const std::size_t index = index_in_group(document, layer);
    const std::size_t siblings = document.children(parent).size();
    if (up ? index + 1 < siblings : index > 0) {
        // Past the next layer of the group, a group with everything in it.
        return move(layer, parent, up ? index + 1 : index - 1);
    }
    if (parent == LayerId{}) {
        return false;
    }
    // Out of the group, to just above or below it.
    const LayerId outer = document.layer(parent).parent();
    const std::size_t group_index = index_in_group(document, parent);
    return move(layer, outer, up ? group_index + 1 : group_index);
}

bool LayerActions::new_group() { return session_ && session_->add_group(this); }

bool LayerActions::group(LayerId layer) { return session_ && session_->group_layer(this, layer); }

bool LayerActions::ungroup(LayerId group) { return session_ && session_->ungroup(this, group); }

bool LayerActions::merge_group(LayerId group) {
    return session_ && session_->merge_group(this, group);
}

bool LayerActions::set_visible(LayerId layer, bool visible) {
    return session_ && session_->set_layer_visible(this, layer, visible);
}

bool LayerActions::set_opacity(LayerId layer, double opacity) {
    return session_ && session_->set_layer_opacity(this, layer, opacity);
}

bool LayerActions::set_blend_mode(LayerId layer, BlendMode mode) {
    return session_ && session_->set_layer_blend_mode(this, layer, mode);
}

bool LayerActions::set_clipped(LayerId layer, bool clipped) {
    return session_ && session_->set_layer_clipped(this, layer, clipped);
}

bool LayerActions::add_mask(LayerId layer, bool from_selection) {
    return session_ && session_->add_layer_mask(this, layer, from_selection);
}

bool LayerActions::invert_mask(LayerId layer) {
    return session_ && session_->invert_layer_mask(this, layer);
}

bool LayerActions::remove_mask(LayerId layer) {
    return session_ && session_->remove_layer_mask(this, layer);
}

bool LayerActions::set_mask_enabled(LayerId layer, bool enabled) {
    return session_ && session_->set_layer_mask_enabled(this, layer, enabled);
}

bool LayerActions::choose(LayerId layer, bool mask) {
    return session_ && session_->set_active_layer(this, layer, mask);
}

bool LayerActions::select(const std::vector<LayerId>& layers, LayerId active) {
    return session_ && session_->select_layers(this, layers, active);
}

bool LayerActions::edit_adjustment(LayerId layer) {
    if (!session_ || !session_->document().contains(layer) ||
        session_->document().layer(layer).kind() != LayerKind::adjustment) {
        return false;
    }
    emit adjustment_window_requested(session_.data(), layer);
    return true;
}

bool LayerActions::flatten_adjustment(LayerId layer) {
    return session_ && session_->flatten_adjustment_layer(this, layer);
}

bool LayerActions::merge_down(LayerId layer) {
    return session_ && session_->merge_down(this, layer);
}

bool LayerActions::flatten_image() { return session_ && session_->flatten_image(this); }

void LayerActions::ask_name(LayerId layer) {
    if (!session_ || !session_->document().contains(layer)) {
        return;
    }
    // Not modal for the program: the dialog is opened, not run.
    auto* dialog = new QInputDialog(dialogs_);
    dialog->setObjectName(QStringLiteral("rename_layer_dialog"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Rename Layer"));
    dialog->setLabelText(tr("New name of the layer:"));
    dialog->setInputMode(QInputDialog::TextInput);
    dialog->setTextValue(to_qstring(session_->document().layer(layer).name()));
    const QPointer<ImageSession> session = session_;
    connect(dialog, &QInputDialog::textValueSelected, this,
            [this, session, layer](const QString& name) {
                if (session && session == session_) {
                    rename(layer, name);
                }
            });
    dialog->open();
}

void LayerActions::step_finished(QObject* owner, const StepResult& result) {
    update_actions();
    if (owner != this) {
        return;
    }
    const bool problem =
        result.kind == StepResult::Kind::failed || result.kind == StepResult::Kind::gpu_failed;
    emit message(result.message, problem);
    const bool adjustment = adding_adjustment_;
    adding_adjustment_ = false;
    if (adjustment && result.kind == StepResult::Kind::applied && result.layer && session_) {
        emit adjustment_window_requested(session_.data(), *result.layer);
    }
}

void LayerActions::step_refused(QObject* owner, const QString& reason) {
    update_actions();
    if (owner == this) {
        adding_adjustment_ = false;
        emit message(reason, true);
    }
}

} // namespace starbench::app
