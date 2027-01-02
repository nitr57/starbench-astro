// SPDX-License-Identifier: GPL-3.0-or-later

// The layers panel: a side panel of the main window, above the history panel, that lists the
// layers of the active image from the top of the stack to the bottom. Its header says, at the
// right in the muted text colour, how many layers the image has and how much memory their pixels
// and masks take ("4 · 1.25 GB"), and with several selected how many of them ("2/4 · 1.25 GB"),
// with the image's name and file in the tooltip.
//
// Below the header, above the list, one row sets how the active layer blends (whose tip says
// which mode puts stars back onto a starless image) and, at the right, its opacity in a number
// field. A separate slider below sets the tint opacity for masks and selections in all images.
// Each row of the list shows whether the layer is visible (the eye, a click shows or hides it),
// a small picture of a pixel layer or the mark of an adjustment layer, the layer's mask as
// grey if it has one (crossed out in the problem colour while it is switched off, when the row's
// second line says "mask off" as well), its name and, at the right end of the name's line in the
// muted text colour,
// what sets it apart from a plain layer: its blend mode when it is not Normal and its opacity when
// it is not 100 % ("Screen · 80 %"). An adjustment layer and a group say what they are on a second
// muted line (with the process, when the name does not say it, and the mask). The active layer is
// drawn as a selected row with an accent bar at its left edge and its name in semibold, and a
// frame in the accent colour marks what processes act on: its pixels or its mask; when the active
// layer is an adjustment layer or a group, the pixels of the pixel layer below it that processes
// act on. When a mask is present or the target is another row, a label under the name also
// identifies the editing target.
//
// Groups are rows with a chevron and a folder in place of a picture; the layers in a group are
// listed below it, indented. A click on the chevron folds the group's layers away or shows them
// again: that changes only the view, not the image, and is no step. The active layer is always
// shown: a group it is in unfolds, and folding a group makes the group active if the active
// layer was in it. Layers in a hidden group are drawn dimmed.
//
// A layer clipped to the layer below it is indented by a small bent arrow that points down to its
// base, the nearest layer below it that is not clipped; its tooltip names the base. While the base
// is hidden, its clipped layers are drawn dimmed as well, since they show nothing then. Alt+click
// on the line between two rows clips the upper layer to the lower one, or releases it, as Layer >
// Clip to Layer Below and Release from Layer Below do (Ctrl+Alt+G).
//
// Several layers can be selected together, for the commands that act on all of them in one step:
// Duplicate, Remove, Group and Merge (LayerActions). Ctrl+click on a row adds its layer or takes it
// out again, Shift+click selects the rows from the active one to the clicked one; either way the
// active layer stays active, unless it is the one taken out: then the nearest selected one is.
// Everything else acts on the active layer alone. Every selected row is drawn as selected, and the
// active one alone has its name in semibold. A plain click selects one layer again, and so does
// dragging a row. What is selected is always listed: the groups it is in unfold, and folding a
// group takes the layers in it out of the selection.
//
// A click on a row makes the layer active; a click on its mask makes the mask what processes act
// on, and Shift+click on the mask switches it off or on again, as Layer > Disable Mask and Enable
// Mask do (not a step: undo and redo leave it as it is). Double-click or F2 renames a pixel layer
// in place; double-clicking an adjustment layer opens its process window with the parameters stored
// in it (F2 renames it too). Rows are reordered by dragging them: a line shows where a row goes,
// indented to the group it goes into (in the lower half of the last row of a group, the pointer's
// distance from the left chooses between the group and the groups around it), and a frame around a
// group row shows a drop into that group, at the top of its layers. A row dragged out of the list
// and dropped on the empty workspace becomes a new image of its layer, as Layer > New Image from
// Layer makes it (not for an adjustment layer or an empty group, which the workspace does not
// take). The name tab of another image window dropped on a row makes that image's grey the mask of
// the row's layer, replacing a mask it has (mask_drop, as Mask from Another Image does): the row
// gets a frame in the accent colour and the status line says what letting go does, or why it cannot
// (another size, a running step, the image's own layers). A process dropped on the list (a process
// icon or the button Keep as Icon of a process window with its settings, a process of the tool
// panel with its defaults; process_drop) becomes an adjustment layer of the image the panel
// shows, as New Adjustment Layer makes one: on a row directly above its layer, on the empty part
// at the top of the stack; a line shows where it lands, and what cannot be an adjustment layer is
// refused with the reason, while dragging in the status line and on letting go in the panel. Below
// the list one compact row of
// symbols: new layers, new adjustment layers, masks and groups with their menus at the left; moving
// the layer up and down, and at the right end removing it. The context menu has New Layer from
// Another Image and the actions of the active layer; opened on one of several selected rows it
// keeps them selected and makes that one active. The tooltip under the pointer says what the part
// of the row does (the eye, the triangle of a group, the mask) after the row's own tooltip, or on
// no row how the list is used (help_tip.h). Every change is a step of the image's history
// (LayerActions); the panel follows the image through steps, undo, redo and moves in the history.
// The panel sits in a dock widget of the main window (panel_dock.h), which shows it folded as a
// strip.

#pragma once

#include "layer_id_stream.h"
#include "steady_text.h"

#include <starbench/image.h>
#include <starbench/layer.h>

#include <QAbstractListModel>
#include <QImage>
#include <QListView>
#include <QMetaObject>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class QComboBox;
class QLabel;
class QMenu;
class QMimeData;
class QSlider;
class QSpinBox;
class QStackedWidget;

namespace starbench {
class Document;
} // namespace starbench

namespace starbench::app {

class HelpTip;
class ImageSession;
class ImageWindow;
class LayerActions;
class PanelHeader;

/// Where a dragged row goes in the list of the layers panel: into a gap between rows, at a depth,
/// or into a group.
struct LayerDrop {
    /// The gap (0 above the first row, rowCount() below the last); -1 for a drop into a group.
    int gap = -1;
    /// The number of groups the layer goes in, at the gap.
    int depth = 0;
    /// The row of the group it goes into, at the top of the group's layers; -1 for a gap.
    int into = -1;

    friend bool operator==(const LayerDrop&, const LayerDrop&) = default;
};

/// A place in the stack, as Document::move_layer takes it: a group (LayerId{} for the top level)
/// and the index among its layers, from the bottom.
struct LayerPlace {
    LayerId group{};
    std::size_t index = 0;
};

/// The bytes that the pixels and masks of the document's layers take, each image once (layers
/// may share one): what the header of the layers panel says.
[[nodiscard]] std::size_t layers_memory(const Document& document);

/// A number of bytes as the header of the layers panel says it, in decimal units as the
/// history's texts: "37 kB", "420 MB", "1.25 GB".
[[nodiscard]] QString memory_text(std::size_t bytes);

/// The rows of the layers panel for one session: row 0 is the top layer of the stack.
class LayersModel : public QAbstractListModel {
    Q_OBJECT

  public:
    enum Role {
        /// The layer's identifier, as qulonglong.
        id_role = Qt::UserRole + 1,
        /// Whether it is an adjustment layer.
        adjustment_role,
        /// Whether it is a group.
        group_role,
        /// The number of groups it is in: 0 at the top level.
        depth_role,
        /// For a group: whether its layers are listed below it.
        expanded_role,
        /// Whether the document has a group: then every row leaves room for the chevron of a
        /// group, so that the rows of a level line up.
        tree_role,
        /// Whether it and every group it is in are visible.
        shown_role,
        visible_role,
        /// The opacity, 0 to 1.
        opacity_role,
        /// Whether the layer is clipped to the layer below it.
        clipped_role,
        /// Whether the layer has a mask.
        mask_role,
        /// Whether its mask is switched on (Layer::mask_enabled); true without a mask.
        mask_enabled_role,
        /// Whether it is the active layer.
        active_role,
        /// Whether it is selected: the active layer and those selected with it.
        selected_role,
        /// Whether its mask is what processes act on (active layer with its mask selected).
        mask_selected_role,
        /// Whether processes act on the pixels of this layer although it is not the active one
        /// (the active layer is an adjustment layer above it).
        target_role,
        /// Everything about the layer in words: kind, process, opacity, blend mode, mask and
        /// whether it is hidden, as the tooltip says it.
        details_role,
        /// What the row shows at the right end of the name's line: the blend mode when it is not
        /// Normal and the opacity when it is not 100 %, joined by " · "; empty for neither.
        facts_role,
        /// The second line of an adjustment layer or a group, which says what it is and whether
        /// it has a mask; for a pixel layer only "Mask off" while its mask is switched off, and
        /// otherwise empty, since its picture says what it is.
        kind_role,
        /// A small picture of the pixels (QImage); null for an adjustment layer.
        thumbnail_role,
        /// The mask as a small grey picture (QImage); null without a mask.
        mask_thumbnail_role,
        /// Identifies the editing target when there is a choice of pixels and mask or the
        /// target differs from the active row.
        editing_role,
    };

    explicit LayersModel(QObject* parent = nullptr);

    /// The session whose layers are listed, or null. The model follows its history and its
    /// active layer.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return session_.data(); }

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    /// Renaming in place: asks for the step through rename_requested; the name changes when the
    /// step has succeeded.
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    /// The row of a layer, or -1.
    [[nodiscard]] int row_of(LayerId layer) const;
    /// The layer of a row.
    [[nodiscard]] LayerId layer_at(int row) const;
    /// The row of the active layer, or -1 without a session.
    [[nodiscard]] int active_row() const;
    /// The position in the stack (from the bottom, as the engine counts) of a row.
    [[nodiscard]] std::size_t position_of_row(int row) const;
    /// The number of groups the layer of a row is in.
    [[nodiscard]] int depth_at(int row) const;
    /// Whether the layer of a row is a group.
    [[nodiscard]] bool group_at(int row) const;

    /// Whether the layers of a group are listed below it. View state of the panel, kept per
    /// image while it is open; not a step. Groups are expanded at first.
    [[nodiscard]] bool expanded(LayerId group) const;
    void set_expanded(LayerId group, bool expanded);

    /// Where a drop puts a layer: the group and the index among its layers without the moved
    /// layer. Nothing for a drop outside the rows.
    [[nodiscard]] std::optional<LayerPlace> place_of(const LayerDrop& drop, LayerId moved) const;

    /// Reads the layers again.
    void refresh();

  signals:
    void rename_requested(starbench::LayerId layer, const QString& name);
    /// The rows were read again.
    void refreshed();

  private:
    struct Row {
        LayerId id{};
        QString name;
        LayerKind kind = LayerKind::pixel;
        LayerId parent{};
        int depth = 0;
        /// For a group: the number of layers directly in it.
        std::size_t children = 0;
        bool shown = true;
        QString process;
        bool visible = true;
        double opacity = 1.0;
        BlendMode blend = BlendMode::normal;
        bool mask = false;
        /// Whether the mask is switched on; true without a mask.
        bool mask_enabled = true;
        /// Whether it is clipped, the name of its base, and whether the base is hidden.
        bool clipped = false;
        QString base;
        bool base_hidden = false;
        QImage thumbnail;
        QImage mask_thumbnail;
    };
    struct Thumbnail {
        std::weak_ptr<const Image> image;
        QImage picture;
    };

    [[nodiscard]] std::vector<Row> read_rows();
    /// Reads the rows and tells the view what changed. Where only other layers are selected, that
    /// is all: without refreshed, the list stays where it is scrolled to.
    void update_rows();
    /// The small picture of an image, made once per image and kept while the image lives.
    [[nodiscard]] QImage thumbnail(const std::shared_ptr<const Image>& image, bool stretch);
    [[nodiscard]] QString details(const Row& row) const;
    [[nodiscard]] static QString facts(const Row& row);
    [[nodiscard]] QString kind_line(const Row& row) const;

    QPointer<ImageSession> session_;
    std::vector<QMetaObject::Connection> connections_;
    std::vector<Row> rows_;
    /// The groups folded away, per image.
    std::map<const ImageSession*, std::set<LayerId>> collapsed_;
    bool tree_ = false;
    LayerKind active_kind_ = LayerKind::pixel;
    LayerId active_{};
    /// The selected layers, from the bottom: the active one and those selected with it.
    std::vector<LayerId> selected_;
    bool mask_selected_ = false;
    std::optional<LayerId> target_;
    std::map<const Image*, Thumbnail> thumbnails_;
};

/// The list of the layers panel: rows are dragged to another place in it.
class LayerList : public QListView {
    Q_OBJECT

  public:
    explicit LayerList(QWidget* parent = nullptr);

    /// The MIME type of a dragged layer: its identifier as text.
    static constexpr const char* mime_type = "application/x-starbench-layer";

    /// The gap a drop at the point (in the viewport) goes to: 0 above the first row, rowCount()
    /// below the last.
    [[nodiscard]] int gap_at(const QPoint& point) const;
    /// Where a drop at the point (in the viewport) goes, with groups (see LayerDrop).
    [[nodiscard]] LayerDrop drop_at(const QPoint& point) const;
    /// Where a dragged row would go now; gap -1 and into -1 while nothing is dragged.
    [[nodiscard]] const LayerDrop& drop_shown() const noexcept { return drop_; }
    /// Forgets the row pressed before, which a movement with the button held would drag: for a
    /// press that the panel takes for itself (the eye, Ctrl+click) and that does not get here.
    void forget_press();
    /// Whether a name is being edited in place.
    [[nodiscard]] bool editing() const { return state() == EditingState; }

    /// What other dragged data over a row (-1 for none) would do: whether a drop there works,
    /// and the words for the status line; nothing for data that is not for this list. The panel
    /// answers for the name tabs of image windows.
    struct DataDrop {
        bool possible = false;
        QString text;
        /// A drop that cannot work is still taken, so that letting go says why (the action
        /// then refuses it with its message); no row is framed for it.
        bool refused_on_drop = false;
        /// Where a possible drop lands, shown as the line of a moved row instead of a frame
        /// around the row.
        std::optional<LayerDrop> line = std::nullopt;
    };
    using DataDropCheck = std::function<std::optional<DataDrop>(const QMimeData& data, int row)>;
    /// Carries out such a drop on a row.
    using DataDropAction = std::function<void(const QMimeData& data, int row)>;
    void set_data_drops(DataDropCheck check, DataDropAction action);
    /// The row such a drop would land on now, framed; -1 while there is none.
    [[nodiscard]] int data_drop_row() const noexcept { return data_row_; }

  signals:
    /// A layer was dropped (see drop_at).
    void layer_dropped(starbench::LayerId layer, const starbench::app::LayerDrop& drop);
    /// The words for the status line while other data is dragged over the list; empty when the
    /// drag has left it or ended.
    void data_drop_text_changed(const QString& text);

  protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

  private:
    /// Where the button went down, and on which row, while it is held: what a drag takes.
    QPoint press_point_;
    QPersistentModelIndex pressed_;
    /// Where the dragged row would go, shown as a line or a frame.
    LayerDrop drop_;
    /// Answers the drags of other data over a row (set_data_drops).
    [[nodiscard]] std::optional<DataDrop> data_drop(const QDropEvent& event) const;
    /// Frames the row and says the words, or takes both back (row -1, empty words).
    void show_data_drop(int row, const QString& text);
    /// Shows what the answer to dragged data says for the point: its line, or its row framed.
    void show_data_answer(const DataDrop& answer, const QPoint& point);
    DataDropCheck data_check_;
    DataDropAction data_action_;
    int data_row_ = -1;
    QString data_text_;
};

class LayersPanel : public QWidget {
    Q_OBJECT

  public:
    explicit LayersPanel(QWidget* parent = nullptr);
    ~LayersPanel() override;

    LayersPanel(const LayersPanel&) = delete;
    LayersPanel& operator=(const LayersPanel&) = delete;
    LayersPanel(LayersPanel&&) = delete;
    LayersPanel& operator=(LayersPanel&&) = delete;

    /// The session of the active image, or null.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return model_->session(); }

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    /// Folds the panel or unfolds it; its dock widget shows it folded. A click on the header
    /// does the one or the other.
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the panel's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }

    /// The actions on the layers, which the Layer menu of the main window shares.
    [[nodiscard]] LayerActions& actions() const noexcept { return *actions_; }

    // What clicks do, for tests and for driving the panel from outside.
    /// Makes the layer of the row active, or its mask, as a click does.
    void choose_row(int row, bool mask = false);
    /// Adds the layer of the row to the selected ones or takes it out, as Ctrl+click does; the
    /// last selected one stays.
    void toggle_selected(int row);
    /// Selects the layers of the rows from the active one to this one, as Shift+click does.
    void select_to(int row);
    /// Shows or hides the layer of the row, as a click on its eye does.
    void toggle_visible(int row);
    /// Switches the mask of the layer of a row off or on again (Shift+click on the mask).
    void toggle_mask(int row);
    /// What a double-click does: renames a pixel layer in place, opens an adjustment layer's
    /// process window.
    void open_row(int row);
    /// Starts renaming the layer of the row in place, as F2 does.
    void rename_row(int row);
    /// Moves the layer of the row into the gap (0 above the first row), as a drop does, at the
    /// depth of the row below the gap (of the top level below the last row).
    void move_row(int row, int gap);
    /// Moves the layer of the row where the drop goes, as a drop does.
    void drop_row(int row, const LayerDrop& drop);
    /// Folds the layers of the group of the row away, or shows them, as a click on its chevron
    /// does. Not a step.
    void set_row_expanded(int row, bool expanded);
    /// Sets the opacity of the active layer, as the opacity field does.
    void set_opacity(double opacity);
    /// The upper row of the line between two rows at the point (in the list's viewport), where
    /// Alt+click clips or releases; -1 away from such a line.
    [[nodiscard]] int clip_line_at(const QPoint& point) const;
    /// Clips the layer of the row to the layer below it, or releases it, as Alt+click on the
    /// line below the row does.
    bool toggle_clipped(int row);
    /// The picture of the mask of a row in the list's viewport, where a click chooses the mask
    /// and Shift+click switches it; empty for a row without a mask.
    [[nodiscard]] QRect mask_rect(int row) const;

    // The parts of the panel, for tests.
    [[nodiscard]] LayersModel& model() const noexcept { return *model_; }
    [[nodiscard]] LayerList* list() const noexcept { return list_; }
    /// The facts at the right of the header: the number of layers and the memory they take.
    [[nodiscard]] QLabel* title_label() const noexcept { return title_; }
    [[nodiscard]] QLabel* empty_label() const noexcept { return empty_label_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_; }
    /// The row above the list with the blend mode and the opacity of the active layer.
    [[nodiscard]] QWidget* properties() const noexcept { return properties_; }
    [[nodiscard]] QSpinBox* opacity_box() const noexcept { return opacity_box_; }
    /// Display only, independent of layer opacity.
    [[nodiscard]] QSlider* tint_slider() const noexcept { return tint_slider_; }
    /// The choice of how the active layer mixes with what lies below it.
    [[nodiscard]] QComboBox* blend_box() const noexcept { return blend_box_; }
    /// What the panel says in its tooltips: what the part of the row under the pointer does,
    /// and on no row hint_text.
    [[nodiscard]] HelpTip* help_tip() const noexcept { return help_tip_; }
    /// What the panel says when the pointer is on no row.
    [[nodiscard]] static QString hint_text();
    /// The menu of a row, with the actions of its layer (which it makes active first).
    [[nodiscard]] std::unique_ptr<QMenu> context_menu(int row);
    /// What dropping the name tab of source on a row (-1 for none) does: the grey of what it
    /// shows becomes the mask of the row's layer, or replaces its mask
    /// (ImageSession::set_mask_from_image); whether it can, and the words for the status line.
    [[nodiscard]] LayerList::DataDrop mask_drop(const ImageWindow& source, int row) const;
    /// Carries out that drop, as letting go over the row does; false if it cannot.
    bool drop_mask(const ImageWindow& source, int row);
    /// What dropping a process on a row (-1 for the empty part of the list) does: a process
    /// icon (from the workspace, or the button Keep as Icon of a process window) with its
    /// settings, or a process from the tool panel with its defaults, becomes an adjustment layer
    /// of the image the panel shows, directly above the row's layer (at the top of the stack on
    /// the empty part), as New Adjustment Layer makes one. Nothing for other data; a process that
    /// cannot be an adjustment layer, a command and several icons are refused with the reason.
    [[nodiscard]] std::optional<LayerList::DataDrop> process_drop(const QMimeData& dragged,
                                                                  int row) const;
    /// Carries out that drop, as letting go over the row does: one step, after which the process
    /// window opens bound to the new layer, as after the menu; a refusal is said in the panel.
    /// Returns whether the layer is being added.
    bool drop_process(const QMimeData& dragged, int row);

  signals:
    void expanded_changed(bool expanded);
    /// The words for the status line while an image's name tab is dragged over the list;
    /// empty when it has left or been dropped.
    void drop_text_changed(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void update_title();
    void update_properties();
    void show_message(const QString& text, bool problem);
    void show_context_menu(const QPoint& point);
    void commit_opacity();
    void commit_blend_mode();
    /// What the panel says about the part of the row under the pointer, empty for nothing.
    void describe(const QString& text);

    LayersModel* model_;
    LayerActions* actions_;
    PanelHeader* header_;
    QLabel* title_;
    QWidget* content_;
    QStackedWidget* pages_;
    LayerList* list_;
    QLabel* empty_label_;
    QWidget* properties_;
    QSpinBox* opacity_box_;
    QSlider* tint_slider_;
    QComboBox* blend_box_;
    SteadyText* message_;
    HelpTip* help_tip_ = nullptr;
    std::vector<QMetaObject::Connection> connections_;
    bool expanded_ = true;
};

} // namespace starbench::app
