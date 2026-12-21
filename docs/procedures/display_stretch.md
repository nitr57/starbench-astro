<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Display Stretch

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 383-461 segment 3 -->

The
display stretch is a switch of each image window that you set (View menu, or a click on its
cell in the bar of the image window; Ctrl+A switches it on and off; in a text field or a list
Ctrl+A selects as usual): on, the image is brightened for the screen; off, it is shown as it is.
A stretch applied to the image switches it off, so that the result is not brightened a second
time; undoing that stretch switches it on again and redoing it off again, until you set the switch
yourself. A preview is brightened like the image before the step, so that it shows what the step
changes; the preview of a stretch is shown as the stretch leaves the image, which is the picture
Apply gives. A new window starts with it off and shows the samples
as they are, except for an XISF file saved with a screen stretch (its display function, which other
programs write): its window starts with the display stretch on and shows the image as the file says
until the image changes. Saving as XISF records the display stretch the window applies, so that the
file opens as it was shown; with the display stretch off the file gets none. View › Stretch
Channels Together, on by default, brightens the colours of a colour image together, which keeps
their balance; unchecked, each colour by itself, which shows the background of an image with a
colour cast grey before colour calibration. The window's bar then reads "display stretch auto, per
channel", and a file saved so opens so again.
The window Display Stretch (View › Adjust Display Stretch, the group Stretch of the Processes
panel, or the right button on the cell) adjusts the display stretch of the active image window. It
shows the histogram of what the window shows with the transfer curve over it, and handles and
fields for black point, midtone and white point, for all channels together or for red, green and
blue each. Automatic, the default, follows the image by its statistics with Background target and
Shadow clipping (0.25 and 2.8, as before); Stronger sets 0.40 and 2.0, which brings out faint
structure and gradients. Moving a point sets the stretch by hand, starting from what automatic
showed; set by hand it stays as it is while the image changes, the bar reads "display stretch set
by hand", and a file saved as XISF opens with it again. Every change shows at once, without
computing the image. Copy To gives the display stretch to every other image window or to one of
them, and Keep as Icon keeps it as a process icon that gives it to the image it is dropped on, with
no step. Apply to the Image makes the step that gives the picture shown (Auto Stretch with the same
settings for an automatic stretch, Histogram Stretch with the points for one set by hand, each
channel by itself where they differ), which, being a stretch, switches the display stretch off; it
is refused while a selection is on, while a mask is chosen and for an image of several layers. An
undo of the step switches the display stretch on again as it was. Histogram Stretch has the option
Each channel
by itself for this, and in Python `starbench.display_stretch_settings(strong=True)` gives the
settings of Auto Stretch for the stronger picture. `starbench-cli info`
shows the display function of an XISF file.

## Method

## The graphical program

<!-- MOVED FROM docs/architecture.md 12435-12528 -->

- **Display conversion.** The engine converts images for the screen (`starbench/display.h`): a
  rectangle of the image at a scale becomes 8-bit pixels in a buffer of the caller, on all
  threads. Mono images become grey, the first three channels of colour images red, green and
  blue. An optional transfer per channel (black point, midtone, white point with the midtones
  transfer function, then a range expansion low, high that only a display function of an XISF
  file sets) applies before clamping; NaN shows in a fixed colour. Zoomed out, each screen
  pixel is the mean of the transferred samples it covers; zoomed in, it is the nearest sample.
  There is no colour management: values go to the screen as they are, without monitor profiles
  or colour space conversion.
- **Display stretch.** The display stretch (View › Display Stretch, or a click on its cell in the
  window's bar, whose tip names the key: Ctrl+A switches it on and off; a focused text field,
  list of several rows or the layer of the process icons keeps Ctrl+A for
  selecting, `SelectAllInLists`, and Ctrl+D duplicates process icons) is a switch of each image
  window that the user sets (`app/src/display_stretch.h`): of what happens to the image, only a
  stretch applied to it changes the switch (below); no other step, no preview and no flattening
  does, whatever the process does to the image. Off, the samples are shown as they
  are. On, the state shown is brightened by the transfer that `suggest_display_transfers` computes,
  by the rule of `auto_stretch`, from the statistics of that state.
  That rule gives no transfer for a background already at or above its target: the switch stays
  on and the samples are shown as they are. The program does not guess from the history whether an
  image is linear, so the switch means the same thing in every state: inverting an image twice gives
  back the picture from before. A stretch (`ProcessDeclaration::stretches`) is the one thing the
  program acts on, and it acts on the step, not on a guess about the state: the rule alone would
  brighten the result of a mild stretch a second time, and a display stretch set by hand always
  would. A stretch applied to the pixels of the image (`ImageSession::apply`, whoever asks: a
  process window, an icon, Apply to the Image, a replayed step, the MCP server) therefore switches
  the display stretch off if it is on, through the switch the view hands the session
  (`ImageSession::set_display_stretch_switch`), and adds one sentence to the message of the step.
  The session remembers the state of the history that stretch made (`stretch_position_`); a move
  in the history (`move_done`) then switches the display stretch on for a state before it and off
  for that state and those after it, with a sentence in its message, so that an undo shows the
  linear image as the user saw it and a redo the stretched one as the stretch left it. That ends
  when the user sets the switch (`ImageView::set_display_stretch`, or a choice with another
  switch; `display_stretch_set_by_user`), when a new step replaces the stretch in the history
  (`adopt`, as for the saved state) and when a snapshot is restored; a copy with the history takes
  it along. A stretch applied while the switch is off changes nothing, and neither does a stretch
  of a mask or of the selection's weights, nor an adjustment layer of a stretch, whose effect comes
  and goes with the layer's visibility: there the user switches. It is off in a new window, which
  shows the samples as they are:
  whether a file holds linear data cannot be known for certain, and an image of components such as a
  hue is no brightness at all. The exception is an XISF file saved with a screen stretch (see the
  next entry). A copy of an image takes the switch of its source's window. A preview is shown with
  the display stretch of the document's state, the state it starts from: the same transfers as the
  image before the step, so that the preview differs from the image exactly by what the step does
  and moving a slider shows its effect, instead of a transfer measured on each result that would
  even it out (a gain would look like no change). After Apply the transfer is measured on the new
  state, so the picture can change at Apply; after an undo the earlier state is shown as it was. A
  preview whose result shows another number of channels than the document is measured on its own.
  The preview of a stretch applied to the image is the exception
  (`ImageSession::Shown::stretch_preview`, `DisplayStretch::aside`): its result, and its quick
  pass, are shown without any transfer while the switch stays on, which is the picture the step
  leaves, so that nothing changes at Apply; while its first result is still computing the image
  stays as it was shown, and a preview of an adjustment layer is shown like any other.
  The cell in the window's bar says "display stretch auto", "display stretch set by hand",
  "display stretch from file" (each with ", per channel" while the channels are apart),
  "display stretch off for the preview" (of a stretch, without the accent fill) or
  "display stretch off" and nothing else; its tooltip says what the switch does now (brightened,
  the file's function, set by hand, the settings that are not the defaults, or no brightening
  needed for this image), that a preview is shown with the display stretch of the image before the
  step, that a stretch applied to the image switches it off and its undo on again, and what a
  click does. A message is written only where the switch changes: one sentence in the message of
  the stretch that switched it off, and one in that of the undo, redo or move that switched it
  back; a stretch applied with the switch off says nothing about it.
- **Channels of the display stretch.** View › Stretch Channels Together (checked by default, no
  key) is a second switch of each image window (`ImageView::link_channels`), beside the display
  stretch and set only by the user: checked, the rule brightens the channels of a colour image by
  one transfer, the lowest black point and the mean of the medians to the target, which keeps the
  colour balance; unchecked, each channel by its own median and noise width to the same target
  (`DisplayStretchSettings::link_channels`), which shows the background of a linear image with a
  colour cast grey before colour calibration. The entry follows the active window and is disabled,
  keeping its check mark, while the display stretch is off (it would change nothing, and a choice
  that cannot act keeps its place and value) and for a grey image (one or two channels, shown from
  one); its status tip then says why. Unchecked, the cell in the window's bar reads "display
  stretch auto, per channel" and its tooltip says that a colour cast is hidden, since the picture no
  longer shows the colour balance of the data. A copy takes the switch with the display stretch;
  Match View takes the zoom and position only. A project restores the switch from the
  `together` attribute of `sb:View`. In a plain XISF picture, the display function records
  the choice. The transfers of channels stretched apart are named
  `Starbench display stretch per channel` (`per_channel_function_name`), and a window of a colour
  image whose file has a function of that name starts with the channels apart. Other pictures
  start linked, older files and functions of other programs included (whose components may
  differ a little for other reasons). While the window's choice differs from the one the stored
  function was made with, the rule decides instead of the stored function, so that the choice
  shows, and Save As records the transfers applied. Everything that takes the window's transfers
  follows (`ImageView::stretch_for`): the view, a preview and its quick pass, the stand-in, the
  picture of a minimised window, the colour of a paint or gradient tool, the move tool's shifted
  layer, the mosaic of Aberration Inspector, and `ImageView::document_display_stretch`, the
  display transformation of the document's state with every switch of the window, which anything
  that writes the image as shown takes. The MCP tool `render_view` takes the window's choice for
  its own display stretch (`linked_channels` in its result), and with `display_stretch` "window"
  the window's display stretch as it is. The Histogram panel counts the
  samples without any stretch; the layer thumbnails of the layers panel, the preview of Combine
  Channels and the File Browser's preview have stretches of their own, linked. The display has no
  GPU path: `render_display` is the one conversion.

<!-- MOVED FROM docs/architecture.md 12576-12609 -->

- **Display function of an XISF file.** A window of an XISF file whose display function is not the
  identity starts with the display stretch on: the file says that it was shown stretched where it
  was saved. While the window shows the state the file holds (the first state of the history,
  every layer shown or hidden as when it was opened, and a preview that starts from it), the
  display stretch is the stored function itself, as display transfers, and the tooltip of the
  cell says so; any other state gets the program's own transfer as above, since the stored
  function describes the file's pixels and not those of a changed image, and undo back
  to the state the file holds brings the stored function back. The stored function is preferred
  over the program's own transfer so that the image looks as it did where it was saved, and so
  that saving it again keeps the function the file had. The range expansion is shown: s, m, h,
  l and r of a component become black point, midtone, white point, low and high of a display
  transfer (`display_transfers_of`), and `render_display` computes the specification's
  clipping, midtones transfer and expansion in that order. The expansion is two fields of
  `DisplayTransfer` rather than a value beside it, so that everything that takes the view's
  transfers (the picture, the thumbnail of a minimised window, the colour of a paint tool)
  shows the same; the program's own transfers keep low 0 and high 1, which `render_display`
  computes as before, value for value. The lightness component applies to a display of the
  lightness of a colour image, which the view does not have, so it is ignored for display and
  kept by a save of the unchanged image. A function no transfer can show (equal clipping points,
  a midtones balance of 0 or 1: pictures of one or two levels that show nothing of the image)
  or that is the identity for the channels shown leaves the program's rule to decide. A copy of
  the state the file holds keeps the function; a copy of another state does not, except a copy
  with the history, whose first state is the state the file holds: it keeps the function for
  that state, which shows it again when undo returns there. Save As (and
  the MCP tool `save_image`) passes the session one value besides the document, for the
  document's state and not a preview (`ImageView::display_function_to_save`): with the display
  stretch on, the stored function exactly as the file had it while that state is the one the
  file holds and the function is not the identity, whether the view shows it or the rule's
  transfers, so that an unchanged image saved again keeps its file's function bit for bit;
  otherwise the transfers applied (s, m, h, l and r from black point, midtone, white point, low
  and high, the lightness the identity). With the display stretch off, or on with no transfer
  for another state, the file gets none, which the specification defines as the identity: a file
  saved so opens with the display stretch off and is written exactly as before. A file saved
  with the display stretch on opens on, with the same transfers bit for bit.

## Display stretch set by hand

<!-- MOVED AND REWORDED FROM docs/architecture.md 12529-12565; 12566-12570 segments 1, 3 reworded -->

- **Display stretch set by hand, and the window Display Stretch.** Besides the switch, each image
  window holds how the display stretch is made (`DisplayStretchChoice`): automatic, by the rule
  with its settings (`DisplayStretchSettings`: background target, shadow clipping and the linking
  of the channels; the defaults give the transfers of before, bit for bit), or set by hand, one
  transfer for all channels or one for each of red, green and blue, which stays as set whatever
  the image becomes. The choice belongs to the window, like the switch: no step, undo or redo
  changes it, a copy takes it, and Save As records a stretch set by hand as the transfers named
  `Starbench display stretch set by hand` (`hand_function_name`), with which the file opens set
  by hand again. Transfers set by hand have no range expansion (low 0, high 1), so the function
  of a file with one becomes plain transfers once a point of it is moved. While the automatic
  settings differ from the defaults, the file's function does not decide, so that the settings
  show. The window Display Stretch (`app/src/display_stretch_window.h`) adjusts the choice of the
  active image window; it floats as the process windows do and opens from View › Adjust Display
  Stretch, from the tool panel (a command of the group Stretch) and with the right button on the
  cell of the display stretch. It shows the histogram of what the window shows (the plot of the
  histogram panel) with the transfer curve of the channel edited, and handles and number fields
  for black point, midtone and white point. While automatic they show what the rule gives now; a
  point moved sets the stretch by hand from those values, so that only that point changes.
  Stronger sets the stronger settings (`strong_display_stretch`: background target 0.40, shadow
  clipping 2.0; its comment says why). Every change is a new set of transfers for
  `render_display`, the conversion the view runs for every paint: nothing of the image is
  computed again, and the hidden test `[display_stretch_benchmark]` measures the time of a move
  on a large image. Copy To gives the choice to the other image windows; Keep as Icon keeps it as
  a process icon of the command, which sets the display stretch of the image it is dropped on
  without a step. Apply to the Image makes the step that gives the picture shown: Auto Stretch
  with the window's settings for an automatic stretch, which a history replayed on another image
  applies as the window would show that image, and Histogram Stretch with the transfers for one
  set by hand or a file's function, with Each channel by itself (`channels_apart`) where the
  channels differ. It runs on the CPU, which gives the shown picture within one display level;
  being a stretch, the step switches the display stretch of the window off so that the picture
  stays, and an undo switches it on again as it was. It is refused where the step would not give
  the picture: a selection that is on or a chosen mask (the step would act on a part), an image
  of several layers (it would act on one, the picture shows them all), a file's function with
  range expansion, and points beyond the ranges of Histogram Stretch. Display Stretch is a
  command, not a process: a declaration that only the window and its icons use describes its
  settings and is never registered, so it is absent from the command line's `apply`, adjustment
  layers, sequences, the MCP tools that apply processes and the processes of Python, and the
  tests over every process do not meet it. Python has `display_stretch_settings`, the settings of
  Auto Stretch that give the automatic pictures, the stronger one included. The stronger
  automatic variant is available with one click. Its settings are derived here.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 12571-12575 -->

  Sources. Read, nothing taken: Free-Astro Team, Siril documentation, "Main Toolbar",
  https://siril.readthedocs.io/en/stable/GUI/toolbar.html, read 2026-12-12; Siril source,
  `src/filters/mtf.c` (GPL-3.0-or-later), https://gitlab.com/free-astro/siril, read 2026-12-12;
  Franklin Marek, Seti Astro Suite Pro, `src/setiastro/saspro/imageops/stretch.py` (GPL-3.0),
  https://github.com/setiastro/setiastrosuitepro, read 2026-12-12.

## See also
