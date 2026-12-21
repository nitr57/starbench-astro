<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Image windows

This page holds text moved from the former documentation and is not rewritten yet.

## Name tab, duplicates and zoom

<!-- MOVED FROM README.md 463-483 -->

Every image window has a strip along its left edge. The **name tab** at its top shows the image's
name, at first the file name without its extension ("M31" for M31.fits; its tooltip gives the file);
double-click it (or File › Rename, or its context menu) to give the image a name of its own, which
titles, buttons, panels, the console and assistants use from then on. Names of open images differ: a
second file with a taken name, such as M31.xisf beside M31.fits, gets a number in brackets ("M31
[2]"). Save As names an image after its new file unless you named it yourself. The Open and Save As
dialogs start in the folder you opened or saved an image in last, also after a restart. Drag the
name tab onto the empty workspace, or choose File › Duplicate, to open a copy of the image with its
layers, selection and zoom; it shares the original's pixels, has no file until you save it, and its
history starts with "Copy of *name*". File › Duplicate with History (also in the tab's context menu)
takes the history along: the same steps, with undo and redo, the first state saying where it
began and whose it was ("Opened (history of *name*)", or "Copy of *first* (history of *name*)" for
a copy of a copy), independent of the original from then on. Dropped on another image's name
tab, it shows that image at the same zoom and around the same place (View › Match View of does the
same), to compare the two.
Four buttons at the bottom of the strip, also in the View menu, fit the window to the image at its
zoom (Ctrl+Shift+F), zoom to fit the workspace (Ctrl+0), zoom to the largest of 1:1, 1:2, 1:3 … that
fits, which shows whole pixels without resampling blur (Ctrl+Shift+R), and show actual pixels
(Ctrl+1). The mouse wheel zooms around the pointer by whole ratios, one per notch (… 1:3, 1:2, 1:1,
2:1, 3:1 …), and so comes back to that fit from either side. Zoomed in beyond the window, the view
shows scroll bars, which move it as dragging the image does.

## The graphical program

<!-- MOVED FROM docs/architecture.md 11741-11882; 11896-11943 -->

- **Image windows.** One per open image, titled with the image's name. The view zooms with the wheel
  around the pointer, pans by dragging (with the middle button also while a selection tool is
  chosen), and fits the image or shows it at 1:1. The wheel and Zoom In and Zoom Out go by whole
  ratios only, one per notch: … 1:3, 1:2, 1:1, 2:1, 3:1 … (`ImageView::zoom_steps`), so that every
  zoom they reach shows whole image pixels or whole screen pixels, and from a zoom between two
  ratios (Zoom to Fit gives one) the first step goes to the next ratio. Arriving at the ratio that
  fits the view fits the image as Zoom to Whole-Ratio Fit does, so that the fit is never out of
  reach of the wheel. The zoom goes from 1:50 to 50:1. A newly opened image is shown whole in a
  window fitted to it (`ImageWindow::open_whole`): the zoom is the largest of 1:1, 1:2, 1:3 … at
  which the whole image fits into the room from the window's corner to the far edges of the
  workspace (less 8 pixels of air), as Zoom to Whole-Ratio Fit chooses it, so that every screen
  pixel shows whole image pixels from the start, and the window is as large as the image needs at
  that zoom, at least its least size. An image a little larger than the room gets 1:2 and a window
  of about half the room. The view then goes on fitting by that rule when the window is resized, as
  after the command, until it is zoomed or panned: the zoom stays a whole ratio whatever the size of
  the window, and a new window behaves as one the command has fitted. The corner is the first of (8,
  8), (32, 32) … (128, 128) that no shown window has, so that windows opened one after the other,
  also several files opened at once, never lie on top of each other and each keeps its title bar and
  name tab in view. While the workspace is not shown yet the window is fitted when it is; a window
  that opens maximised (the workspace shows new windows maximised while one is) fits the image into
  the view at a whole ratio and is fitted when it is first restored. A copy keeps the size and zoom
  of its source's window. `image_window_test.cpp` checks the zoom and the window for an image larger
  than the workspace, one shown at 1:1, a very wide, a very tall and a tiny one and one a little
  wider than the room, several opened at once, one opened before the workspace is shown and a copy
  into a maximised workspace, and that the view goes on fitting at a whole ratio when the window is
  resized.
- **The title bar of an image window** (`title_bar_contents.{h,cpp}`) shows what goes on in the
  image instead of its name, which the name tab shows: at the left the pixel under the pointer
  and its sample values, at the right, in cells divided by lines, the zoom, the size, the colour
  model, the display stretch, the layers, the running step and the selection status. For a
  preview of another size it says so ("preview 4150 × 2780 of 6224 × 4168"). The bar of a
  `QMdiSubWindow` is drawn by the style and cannot hold widgets, so the window publishes the
  texts (`TitleBarSource`, a Qt interface) and the style draws them into the room of the title,
  while the fill, the frame, the accent line of the active window, the buttons, moving,
  maximising by a double click, the system menu, shading and the window list stay those of every
  floating window. Numbers keep their room as they change; in a narrow window whole cells give
  way in order of colour model, size, display stretch, layers, zoom and running step. The
  selection status keeps a symbol beside the window buttons when the words no longer fit.
  Its tooltip gives the full state regardless of the overlay. A click triggers Use Selection
  on the clicked image, an undoable step. A selection preview cannot toggle the selection.
  A right-click opens the Selection menu. Display Stretch changes only the view, with a
  right-click opening its settings. Both switches use the accent fill when on. The tutorial
  guide reserves space for the display stretch switch. A maximised image window keeps its bar
  (`SH_Workspace_FillSpaceOnMaximize` for it alone), and a minimised or shaded one shows its
  title, the name, as other windows do; so does the bar's readout, while the pointer is not on
  the image, when the window is too short for the name tab. The window's title stays the name for
  the lists of windows, messages and the MCP tools.
- **Minimised windows** (`minimised_windows.{h,cpp}`, `image_thumbnail.{h,cpp}`). A minimised
  window stays minimised in the sense of `QMdiSubWindow` (its contents hidden, `isMinimized`, in
  the window lists, Ctrl+Tab and the MCP tools as before), but `MinimisedWindows` decides where
  it lies, for every floating window alike. A window is minimised where its bar was: the top
  left corner of the minimised window is the corner the window had (`corner_place`; the frame
  is noted while the window is not minimised), moved below the minimised windows that lie
  there, 4 pixels apart; minimised again, a window goes back to the place it had when it was
  minimised last, also one the user dragged it to, wherever the restored window was moved or
  resized to meanwhile. A process
  window, which exists on the workspace only minimised, is put
  where its bar floated if that corner was over the workspace (`move_to_corner`); otherwise
  where it was left minimised last, or at the first free place along the bottom edge of the
  workspace from the right, row by row upwards (the process icons fill the bottom from the
  left), which is also where a window goes that finds no room below the others. Dragging it
  with the left button by its bar (not its buttons) or by what lies below the bar moves it,
  live, as a window is moved by its bar; that place is kept until it is restored, and it
  cannot be dragged beyond the edges of the visible workspace. Where it is shown is its place
  kept inside the workspace, as for the process icons: when the workspace becomes smaller the
  window moves in as far as needed, and back to its place when it grows again; also a window
  minimised while the workspace is too small for its place keeps that place (only the user's
  drag, or the move below another minimised window, gives it a new one). A double click on
  it restores it, as does the restore button of its bar; the bar keeps the buttons to restore,
  maximise and close it, and a click with the right button, also below the bar, opens the
  window's menu (restore, maximise, stay on top, close). The tooltip gives the whole title, which
  the bar cuts with an ellipsis. Minimised windows lie in front of every window that is not
  minimised, a maximised one too: the workspace lowers a minimised window below all others when
  another becomes active, and raises every window made active or opened, so `MinimisedWindows`
  keeps its own order of the minimised windows (one minimised or made active goes in front of
  the others) and restacks them in front whenever a window of the workspace changes its place
  in the stacking or is shown; widgets of the viewport that are no windows and lie in front of
  all windows (the layer of the process icons brought in front) stay there. They keep their
  places while another window is maximised and restored, and switching to
  one of them with Ctrl+Tab maximises it, as the workspace does with every window while one is
  maximised. A minimised process window is its bar; a minimised image window shows below its
  bar a picture of its image that fills the window within its frame of 1 pixel, directly below
  the bar, without air around it: what its view shows (the layers composed, or a preview's
  result) with the display stretch the view uses, without the selection overlay and the marks,
  as wide as the window (194 pixels in a window of 196) and as high as the image's aspect ratio
  gives (130 pixels for 3:2). A picture of an image higher than wide is as high as the window is
  wide and lies in the middle between bands of the colour around images in the view, as the view
  shows a narrow image, so that a minimised window is never higher than its width and its bar; a
  very wide image gives a low strip. The aspect ratio is kept in every case. The window keeps
  the width the workspace gives every minimised window, so that a row of minimised windows lines
  up and several fit side by side at 1366 × 768: 196 pixels, or more where the font needs it to
  leave the title room for six average characters of the title weight and an ellipsis beside the
  four buttons and, for a process window, the symbol of its process
  (`PM_MdiSubWindowMinimizedWidth`, `style_windows.cpp`). The picture is the view's
  own conversion (`ImageView::thumbnail`, the area mean of `starbench/display.h`) at the zoom and
  position at which a view of the picture's size fits the image, so it equals what such a view
  shows; it reads every pixel of the image once, runs on a thread of the pool, and only while
  the window is minimised with its
  picture on and the picture is out of date: after a step, undo or redo, a change of the layers
  or of the display stretch. A window that is not minimised converts nothing. A picture of
  another shape (after a crop) gives the window another height. What this relies on, as Qt 6.10
  shows in tests: minimising resizes the window to its bar and has the workspace place all
  minimised windows in rows from the bottom left, again whenever the workspace is resized or
  scrolled or another window is minimised or restored, by moving them; a minimised window cannot
  be moved by its bar; restoring gives back the geometry from before minimising. `MinimisedWindows`
  therefore fits and places a window once the workspace has minimised it (queued, after Qt has
  stored the geometry to restore; becoming active or inactive also changes the window state and
  is ignored) and moves it back whenever something else moves it while it is minimised. The
  floating window shows the part of its bar under the pointer only a moment after it was last
  resized.
  `app/tests/minimised_windows_test.cpp` checks the picture against a view of its size (at most
  1 of 255 apart: the same conversion of the same image), with and without the display stretch,
  after a step, undo and a crop; that it fills the window (every pixel between the bar and the
  frame, along the edges too, is the picture's), and the pictures of very wide and very tall
  images; that nothing is converted while the window is not minimised or its picture is off;
  dragging by the bar and by the picture; the place after resizing and scrolling the workspace,
  after minimising and restoring others and after restoring and minimising the window again; the
  limits of the workspace; restoring by double click, button and menu; the window lists and
  switching to the next window; a maximised neighbour; a minimised process window, without the
  button and the entry; the button and the menu entry, also opened from the keyboard, switching
  the picture off and on, the window's size and place following, a click and a double click on
  the button neither dragging nor restoring the window; the button's fill under the pointer and
  pressed against the restore button's; the choice carried to the next window minimised, kept by
  a window that made its own, and through the settings to a new main window; windows with and
  without pictures placed apart; and four letters of a long title left at the least width.
  - *The picture off and on.* The bar of a minimised image window has a fourth button, left of
    restore, maximise and close and of their size, that folds the picture away and unfolds it
    again, as the shade buttons fold a window to its bar (a chevron up while the picture is
    shown, down while it is not; the tooltip says which). The window's menu has the same command
    as the entry Show Picture, which it checks while the picture is shown; the menu opens by a
    click with the right button on the bar or the picture, or by the menu key or Shift+F10 on the
    active window, which has the keyboard focus. Off, the window is its bar alone, as a
    minimised process window, and the picture's widget is hidden, so that nothing is converted
    for it; on again, the picture is converted
    if it is out of date. The bar stays where it is, so that the button stays under the pointer.
    The choice is the window's own once it was made on it, also when the window is restored and
    minimised again; a window minimised without one takes the choice made last on any window,
    which the settings keep for the next start (`workspace/minimised_pictures`). The place of a
    window minimised for the first time is found with the size it has then, with or without its
    picture, so that none covers another when placed; switching the picture on later lets the
    window grow downwards from its bar (upwards as far as the workspace's edge makes it), and it
    may then cover a neighbour, as a window dragged there would.
  - *Selected together.* `MinimisedWindows` keeps a selection of minimised windows, image and
    tool windows alike, as the process icons have one; a window leaves it when it is restored,
    maximised, shaded or closed, and nothing of it is stored. A click on a window (bar or
    picture, not a button) selects it alone, Ctrl+click adds or takes it away, Shift+click adds
    it; a click on one of several selected windows keeps them all while the button is down and
    selects it alone when it is released without a drag. Dragging a selected window moves the
    others by the distance it moved, each kept inside the workspace; it snaps only to the
    windows that stay. The rubber band of the process icons' layer selects the windows it
    touches as well: the layer covers the whole viewport, behind the windows or in front of them,
    so it receives every press on the empty background (and, in front, every press at all), and
    it reports the press and the band (`background_pressed`, `rubber_band_changed`,
    `selection_cleared` for Escape), which the main window passes to `MinimisedWindows`. While
    several are selected, the menu of a selected window begins with Restore Selected, Close
    Selected and Show or Hide Pictures; on the active selected window Enter restores them,
    Delete closes them and Escape clears the selection (taken before the shortcuts of the
    menus). Closing goes through a closer the main window sets: it asks once about the unsaved
    changes of all the images among them (`MainWindow::confirm_discard`) and closes all or
    none. The style draws the bar of a selected window with the fill of a selected row and the
    frame, also around its picture, in the accent colour (`MinimisedWindows::selected_state`
    reads a property the object sets), unlike the muted frame and the accent line of the active
    window. The status line says once what several selected windows can do. The tests check the
    clicks with and without Ctrl and Shift, the end of the selection on restoring and closing,
    the drag of several, the band with the layer behind and in front, the menu entries, Restore
    Selected, Close Selected and Delete with one question or none, Enter, Escape, Select All
    Minimised Windows and the drawn fill and frame.
- **The strip.** Along the left edge of every image window (`image_window_strip.{h,cpp}`) runs a
  narrow strip: at the top the name tab, the image's name written from top to bottom (cut with an
  ellipsis when the window is short, the whole name and the file in its tool tip), at the bottom
  four small buttons for the view commands, which the View menu offers for the active image too.
  Their symbols are icons of the set (`icons.h`). The strip is a bar a step brighter than the
  view, with a divider along all of it; the buttons stand at its bottom, a pixel above the
  window's lower edge. In a short window the tab gives way first; the buttons stay. The tab is
  shown while it has room for three letters of a cut name, or for the whole of a shorter name
  such as "M31".
  - *Fit Window to Image* (Ctrl+Shift+F) keeps the zoom and resizes the window so that its view
    is the whole image at that zoom, at most the workspace (the view then scrolls), moving it as
    far as needed to lie inside the workspace.
  - *Zoom to Fit* (Ctrl+0) zooms to the largest zoom at which the whole image fits into the
    visible workspace and resizes and moves the window to hug the image there. *Zoom to
    Whole-Ratio Fit* (Ctrl+Shift+R) does the same at the largest of 1:1, 1:2, 1:3 … that fits,
    never above 1:1: at such a zoom every screen pixel shows whole image pixels, without the
    softening of resampling by a ratio that is not whole. Both go on fitting by their rule when the window is
    resized (`ImageView::Fit`), until the view is zoomed or panned.
  - *Actual Pixels (1:1)* (Ctrl+1) shows one image pixel per screen pixel around the centre of the
    view; the window keeps its size.
  - A maximised or minimised window cannot be resized: Zoom to Fit and Whole-Ratio Fit fit the
    image into the view as it is, and Fit Window to Image says in the status bar why nothing
    happened.

<!-- MOVED FROM docs/architecture.md 11967-11985 -->

- **Names.** Every open image has a name (`ImageSession::name`), at first the name it has from
  its file (`ImageSession::default_name`): the file name without the folder and without the
  extension of an image format. One function, `name_without_extension` (`file_io.h`), says what
  that extension is: the last suffix, in any case, when the engine's table of formats
  (`format_from_extension`) has it, so .fits, .fit, .fts, .xisf, .tif and .tiff; "NGC
  7000.Ha.fits" gives "NGC 7000.Ha", and a name without such a suffix stays whole. The engine reads
  no compressed files, so there is no double extension such as .fits.gz. The name is what titles,
  the apply buttons of process windows, the headers of the panels, messages, the console and the
  MCP tools show and accept; the file keeps its path, which the tooltips of the name tab and the
  panel headers give whole. Double-clicking the name tab, File › Rename or the tab's context menu
  shows a text field next to the tab with the name selected: Enter takes the name, Escape or
  leaving the field gives up. A name is trimmed, must not be empty, must have at most 200
  characters and no line breaks, and must differ from the names of the other open images without
  regard to case; a refused name is explained next to the field, which stays open. A name equal
  to the default name counts as the program's, any other (also the file name with its extension)
  as chosen by the user (`ImageSession::name_chosen`). Renaming is not a step of the history and
  does not mark the image as modified. Save As gives an image the new file's default name unless
  the user chose its name. An image opened under a name that is taken gets the first free number
  in brackets. For example, M31.fits and M31.xisf open together as "M31" and "M31 [2]".

<!-- MOVED FROM docs/architecture.md 11996-12034; 12035-12038 segments 1, 3; 12039-12060 -->

- **Copies.** Dragging the name tab (`QDrag` with Starbench's own data type, the name as the
  picture) onto the empty workspace opens a copy of the image where it is dropped, with its name
  tab under the pointer; a drop elsewhere does nothing, and Escape cancels. File › Duplicate and
  the tab's context menu open one beside the image. A copy (`ImageSession::make_copy`,
  `Document::copy_of_current_state`) has all layers with their masks, groups and adjustment
  layers, the selection, the display stretch and the zoom of its source; its pixels are shared,
  so that it costs no memory until one of the two changes: copying the 6224 × 4168 RGB image with
  three layers takes 4 ms and no measurable resident memory. Its history starts with one state,
  "Copy of <name>"; it has no file (Save As asks for one), counts as modified, and is named
  "<name> copy", with a number in brackets if that is taken. File › Duplicate with History and
  the entry of that name in the tab's context menu (`make_copy` with `with_history`) copy the
  `Document` instead, which takes the whole history along (see Copies under the document model):
  the same steps at the same position, the steps undone included, with undo and redo, the
  render and the statistics of the states; it shares every state's images and files, so that
  it costs no samples, no file and nothing of the history's budget until one of the two takes
  a new step, and it reaches the states on disk and the recomputed ones also after the original
  was closed or dropped them, within the history's budgets as any image does (a file the disk
  budget deletes is gone for both). A step running on the original stays with the original: the copy
  is of the history before it. Its first state says whose history it is ("Opened (history of
  <name>)", "Copy of <first> (history of <name>)"), as does the MCP tool `history`; a drag of
  the name tab makes a copy without history.
- **Drops of a name tab** (`image_drops.{h,cpp}`). The floating windows of the workspace take
  drops for the process icons (`ProcessIconWorkspace`), which leaves other data to the window's
  other handlers; `ImageDrops` watches the same windows and takes only the data of name tabs
  (`ImageWindow::dragged`), so that no widget of the image window, the view least of all, accepts
  drops or changes its mouse handling. Where the drop lands is decided by widget geometry alone
  (`ImageDrops::zone_at`): the name tab's rectangle is one zone, the rest of the strip (the view
  buttons and the divider included) and the view the other, and a window that shows no strip
  (minimised) takes nothing. On the name tab, `match_view` gives the other window's view the zoom
  and the centre point of the dragged one (the same pixel if it lies inside the other image,
  otherwise the same place relative to the size; the view clamps as for any pan), without a step;
  View › Match View of does it for the active image, and View › Compare Images
  (`image_comparison.{h,cpp}`, `ImageComparison`) keeps doing it: the windows chosen there follow
  each other's `ImageView::view_changed` through the same `match_view`, a view counting as changed
  only when its zoom or its centre point differs from what the comparison last noted, so that a
  change of the display stretch or of the layers moves nothing; while the active image is compared,
  `MainWindow::step_image` goes through the compared windows only. Elsewhere the drop is New Layer from Another
  Image on that window's image, which becomes the active one; with Shift held when it is let go it
  is Selection from Image instead (`Zone::selection`, `selection_from_image_problem`), the way a
  mask image is attached as a selection. Shift rather than a zone of its own, since the picture is
  the one large place to aim at; the words of a drag that can be a layer add "With Shift held,
  it becomes the selection instead." where the image can be the selection. While a drag is over a
  window,
  every move asks `ImageDrops::answer`: the zone is marked (`ImageWindowStrip::set_drop_mark`;
  over the view a frame widget that lets every mouse event through) and the status line shows
  the words, or the move is refused (the pointer says so) and the status line gives the reason:
  `layer_from_image_problem`, a running step, or the image itself. A refused drag ends in one of
  two ways, depending on the system: some deliver the drop to the window that refused the moves,
  others end the drag without a drop (a DragLeave instead). The drop says the reason itself; for
  the other way `ImageDrops` keeps the last refusal until the event loop has passed the DragLeave
  (a queued clear, which a newer refusal outdates) and `ImageWindow::drag_ended` with no action
  says it. Either way the reason goes to the status line, "Not dropped: ...", and to the console
  as a warning, once. The layers panel's list takes
  the same data besides its own rows (`LayerList::set_data_drops`): a row gets a frame and the
  status line the words of `LayersPanel::mask_drop`, and the drop is Mask from Another Image on
  that row's layer: this is how a mask image is attached to a layer. The panel shows the active
  image, and pressing a name tab makes its window
  active (the floating window takes the focus of a click); so that the panel goes on showing the
  image the user was working on, `ImageDrops` notes an activation made by a press, and when that
  press on a name tab goes on into a drag (`ImageWindow::drag_started`) it makes the image active
  before the press the active one again. A click on a tab still activates its window. The drag
  is Qt's own (`QDrag`), so it reaches every widget of the program that takes its data, a
  floating layers panel included; a dragged image refuses to become a layer or the mask of a
  layer of itself.

<!-- MOVED FROM docs/architecture.md 12427-12434 -->

- **Size changes.** A step, undo, redo, a move in the history or a preview can change the size of
  what is shown (crop). The view does not try to keep the image content in place, which it could
  not do in general: it remembers its zoom, position and fit for each size it showed (the last
  eight), shows a size it showed before as it showed it then, and fits a size it never showed. A
  preview of a crop that ends, or an undo back to the size before a crop, therefore finds the
  view as the user left it. The zoom is kept within the limits of the new size and the window, a
  drag in progress goes on from where the pointer is without a jump, and the pixel under a
  pointer that stands still is read again.
