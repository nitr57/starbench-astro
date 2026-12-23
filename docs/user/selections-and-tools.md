<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Selections and tools

A selection limits where processes and painting change the image. It is made with the tools and
commands of the Selection menu. The painting tools are in the Painting Tools bar and the Layer menu.
The tool bars are Undo and Redo, Pointer and Move, Selection Tools and Painting Tools, plus Tool
Options for the settings of the current tool; the View menu shows and hides them.

## Draw a selection

| Tool | Key | How to draw |
|---|---|---|
| Rectangle Selection | R | drag from corner to corner |
| Ellipse Selection | E | drag from the centre |
| Lasso | L | hold the button and draw; releasing closes the shape |
| Polygon Lasso | Shift+L | click the corners; close with a double-click, Enter or a click on the first corner |
| Magic Wand | W | click a pixel |

The Pointer (P) gives the view back its usual dragging.

Hold a modifier at the first click to combine with the selection there is: none replaces it, Shift
adds, Ctrl subtracts, Shift+Ctrl intersects. The pointer shows +, − or ×.

While you drag a rectangle or ellipse: C switches between drawing from the corner and from the
centre, Alt rotates, Ctrl moves, and Shift keeps a square or circle and rotates in steps of 15°. A
modifier that was already held at the first click acts only after you release it and press it again.
In the polygon, Backspace removes the last corner and at least 3 corners are needed. Esc cancels any
shape. A click without dragging or modifier clears the selection. Space with the left button, or the
middle button, pans while you draw.

The **Feather** field in Tool Options softens the edge of new shapes and wand selections.

### Magic Wand

The wand selects pixels similar to the one you click:

- **Tolerance**: how different they may be.
- **Smooth**: evens out noise before comparing (2 px at first; 0 compares single pixels).
- **Contiguous** (on): only the area connected to the click.
- **Measure**: compare **As shown** (default: under the automatic display stretch, not one you set)
  or the **Sample values**.

The wand measures the composite picture, not the active layer alone.

## Selections from the image

- **Select Stars…** and **Select by Range…** find stars, or pixels by brightness, a channel or
  saturation. See [Star Selection](../processes/star_selection.md) and [Range
  Selection](../processes/brightness_selection.md). Their **Result** is **Make a mask image** at
  first (see [Layers and masks](layers-and-masks.md)); choose **Select in the target image** to get
  a selection. **New selection** then sets whether it replaces, adds to, subtracts from or
  intersects the selection; it is off while there is no selection.
- **Selection from Image** takes the grey of another open image of the same size and replaces the
  selection there is.
- **Selection as Image** opens the selection as a new image.

## Change a selection

| Command | What it does |
|---|---|
| Invert Selection | swaps selected and unselected |
| Clear Selection | removes it |
| Feather Selection… | softens the edge (radius 0.3 to 5000 px) |
| Grow Selection…, Shrink Selection… | moves the edge out or in (0.5 to 100 px) |
| Use Selection | switches its effect off and on; it stays |

These commands need a selection. Each change of the selection is a step you can undo.

## See the selection

**Hide Selection**, **Show Selection as Tint** and **Show Selection Only** choose how it is drawn,
in all image windows. A selection you are still previewing is shown as a tint. **Overlay Colour** is
Red, Blue, Green or Grey, and **Overlay Opacity** 25 % (the default), 50 %, 75 % or 100 %. Without a
selection, the overlay shows the mask of the active layer, and the label at the bottom left names
that layer. The **Tint** slider of the Layers panel sets the same opacity from 0 to 100 %. Starbench
keeps the colour and the opacity; each start shows selections as a tint.

A window says when a selection is on: a mark at the bottom left of the view, the title bar
("selection: on", "off" or "on, inverted"), the window title and the pixel read-out under the
pointer. Click the title bar mark to switch the selection off or on; right-click it for the menu.

Process windows name the target "through the selection" while a selection limits them. Check this
before you apply: a forgotten selection is the usual reason a process seems to do little.

## Paint, repair and fill

| Tool | Key | What it does |
|---|---|---|
| Brush | B | paints on the pixels or, when the mask is edited, on the mask |
| Eraser | X | takes away from a layer through its mask |
| Clone Stamp | S | copies pixels from a source you choose |
| Healing Brush | J | like Clone Stamp, but matched to the surroundings |
| Spot Healing Brush | Shift+J | repairs what you click or paint, with no source |
| Gradient | G | draws a smooth transition |
| Fill with the Brush's Paint | Shift+F | fills the selection, or everything |

**Options** in Tool Options: **Size** in pixels (default 30), **Hardness** (default 50 %),
**Opacity** (the most one stroke covers) and **Flow** (what one pass lays down). On a colour image
the brush shows R, G and B values, on a grey image one value labelled **Paint**, and on a mask
**Grey** with White and Black. Ctrl+click picks the paint from the image. These settings are kept
while the program runs.

**Keys**: [ (or Ö) makes the brush smaller, ] (or #) larger; with Shift, softer and harder. Alt+drag
with the left or right button changes size sideways and hardness up and down without painting (where
your desktop takes Alt, use Ctrl+Alt); Esc undoes that change. Esc also cancels a stroke. Space with
the left button pans.

Every stroke, gradient or fill is one step and stays inside the selection.

- **Eraser**: it adds a mask if the layer has none and paints black on it. While the pixels are
  chosen, it refuses the bottom layer of the stack and a layer whose mask is switched off; on a
  chosen mask it paints black.
- **Brush**, **Gradient** and **Fill** on pixels refuse adjustment layers and groups; paint their
  mask instead.
- Painting is refused on a hidden layer and on a layer in a hidden group.
- **Clone Stamp**: Ctrl+click sets the source. **Aligned** (on) keeps the same offset for later
  strokes. **Source** is "This layer" or "Image" (the layers up to the active one). It copies pixels
  only: it refuses masks, adjustment layers and groups, and so do the two healing brushes. A stroke
  without a source is refused. The source is forgotten when the image size changes or the image
  closes.
- **Healing Brush**: Ctrl+click a clean area as source, then paint over the fault. On release the
  copy takes on the brightness and colour around it.
- **Spot Healing Brush**: click or paint over the fault. If it cannot repair anything, it says so.
  How these repairs work is on [Retouching](../procedures/retouching.md).

### Gradient

Drag on the image: the drag sets the direction (**Linear**) or the centre and radius (**Radial**).
The options are the shape, the opacity (a percentage), **Smooth** (a gentle start and end),
**From**, **To** and **Swap**. Ctrl+click picks From, Shift+Ctrl+click picks To, Shift holds the
angle in steps of 45°, Esc cancels.

## Limits

- A selection only limits processes and painting. It does not limit moving or transforming a layer.
- A project file keeps the selection. An export or a plain picture file does not. See
  [Opening and saving](opening-and-saving.md).
- Moving and transforming layers is under [Layers and masks](layers-and-masks.md).

## See also

- [Process windows](process-windows.md)
- [History and variants](history-and-variants.md)
- [Mixing and tone range](../methods/mixing-and-tone-range.md)
