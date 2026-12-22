<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Settings

The settings of the graphical program are in **Edit › Settings...**. Some things are chosen
elsewhere: the processor or graphics card in the **Device** menu.

## The Settings window

The window has the tabs **History**, **Files**, **Workspace**, **Appearance**, **Updates**,
**Assistants**, **Star Catalogue** and **External Tools**. **OK** keeps what you chose, **Cancel**
drops it. **Restore Defaults** puts back the history settings, the memory of the layer composites,
the scaling of data numbers and the update choices; it leaves the other settings as they are.

## History

Undo reaches back through earlier states of an image. States that do not fit into memory are
recomputed, or written to the history folder and read back, and come back exactly as they were. See
[History and variants](history-and-variants.md). The settings apply at once on **OK**.

| Setting | What it changes |
|---|---|
| Keep older states in a folder | Whether states that cannot be recomputed quickly are written to disk. Without the folder they are dropped when memory is full |
| Folder | The history folder, by default `history` in your cache folder. **Choose...** picks another |
| Memory | How much memory the histories of all open images may use; by default a quarter of the computer's memory |
| Disk space | The most the folder holds; beyond it, the states used least recently are deleted from it |

The line **In use now** shows what the histories take at the moment.

**Layer Composites.** Starbench keeps the composite up to each layer, so that changing, showing or
hiding a layer computes only the layers above it. **Memory** limits what these composites of all
open images may take. **Automatic** is a quarter of the computer's memory, at least 2 GiB. A value
you set is at least 0.5 GiB. The image in front keeps its composites first. The console says when a
render could not keep the composites of all layers.

## Files

**Scale data numbers in floating-point files to 0 to 1**, on at first. Some files store counts of
0 to 65535 as floating-point numbers. When more than half of the samples of such a file lie above 1,
opening divides them all by 65535 and says so in the console. Switched off, they stay as stored, and
the stretches and Curves refuse the image.

## Workspace

**Keep the process icons between runs**, off at first. Switched on, the icons on the workspace are
written to your data folder as they change and are there again at the next start. Switching it on
keeps the icons the workspace holds then, in place of those kept before; with an empty workspace,
those kept before stay until the first icon is made. Switched off, the program starts with an empty
workspace; **File › Save Process Icons...** and **Load Process Icons...** keep and bring back icons.

## Appearance

A choice of theme, accent colour or workspace background shows in every window at once. **Cancel**
puts the stored one back.

| Setting | Choices and effect |
|---|---|
| Theme | **Dark** or **Light** panels, bars and controls. The workspace stays a neutral grey darker than the panels |
| Accent colour | **Teal** or **Violet**, the colour that marks the active tool, the selection, previews, keyboard focus and the main button of a window |
| Workspace background | **Logo**, with a hint how to open an image while none is open, or **Plain** |
| Show the start picture | A picture with the logo and what is being loaded while the program starts |
| Announce long steps that end in the background | When a step that ran for 10 seconds or more ends while another program is in front, the taskbar entry asks for attention and a system notification says how the step ended |
| Language | **System**, **English** or **Deutsch**. It applies at the next start |
| Choose files with | **The File Browser** or **The system's file dialog**, for every place where the program asks for files or folders. See [File browser](file-browser.md) |

## The other tabs

- **Updates**: the channel, **Stable** or **Nightly**, and **Check for updates at startup**. See
  [Getting started](../getting-started.md#downloads) and
  [Update checks](../privacy.md#update-checks).
- **Assistants**: whether AI assistants on this computer may drive Starbench. See
  [Assistants](assistants.md).
- **Star Catalogue**: online queries, the downloaded catalogue and the cache. See
  [Star catalogue](star-catalogue.md). The same tab has **Download Siril SPCC Database…** and, under
  **Stellar Colour Temperature**, **Import Table…** and **Use Formula**, described in
  [Star colour temperature](../methods/star-colour-temperature.md).
- **External Tools**: the programs of other authors that some processes run. See
  [External tools](external-tools.md).

## Numbers

Number fields of the process windows and of the settings show numbers with a point as the decimal
separator, whatever the system's language, and without group separators. A typed comma is read as a
decimal point.

## Device

The **Device** menu chooses what computes: **CPU**, or one of the graphics cards Starbench can use
(a GPU with a Vulkan driver). The card the program would pick is marked **automatic choice**. A
software driver is not listed, because it computes on the processor more slowly than the CPU does;
the command line, Python and the MCP tools can still name it. Where no card can be used, the menu
says why.

- The program starts on a discrete or integrated graphics card if there is one, otherwise on the
  CPU. What you choose in the menu is remembered.
- Steps and previews run on the chosen device where the process has a GPU version, and so do the
  layers of the image when they change.
- While the CPU is chosen, some slow previews still run on a graphics card.
- Results on a graphics card agree with those on the CPU within the bound each process states. See
  [GPU exactness](../methods/gpu-exactness.md). Masked Stretch is the one process whose steps use
  the fast GPU version, within 0.0001 of the exact result; choose the CPU for the exact one.
- If a step fails on the graphics card, the image stays unchanged and Starbench offers
  **Run on the CPU**. If the render of the layers fails there, it is computed on the CPU and the
  console warns.

## Help menu

**Help** opens one window with the tabs **About**, **What's New**, **Licences** and
**Acknowledgements**. About shows the version, the licence and the system information: the versions
of Starbench and Qt, the operating system, the compiler and build type, the graphics cards, the
device in use, the threads, and where the settings, the history, the star catalogue and the process
icons are kept. Copy omits local paths. Before sharing a bug report, check the copied text and any
relevant log excerpts for personal details, file names and keys. Licences lists Starbench and the
software and data of other authors in this build, with version and licence, and shows the full text
of each; Acknowledgements gives the credit that the data of other authors ask for, among them the
Gaia data and the reference spectra, and names the free programs from which Starbench takes methods,
settings or code. On macOS, About Starbench is in the application menu.

The menu also has **Check for Updates...**, **Tutorials** and **Show Program Log**.

- **Help.** The last menu opens one dialog over the main window (`about_dialog.{h,cpp}`), as Edit ›
  Settings does, on the tab of its entry: About, What's New, Licences or Acknowledgements; About
  Starbench has `QAction::AboutRole`, which moves it into the application menu on macOS. About shows
  the logo, the version, the licence and the system information that the main window gathers
  (`MainWindow::run_information`: devices, threads and the paths of the settings, the history, the
  catalogue and the process icons); Copy puts it on the clipboard as plain text with local paths
  omitted, while the window cuts long paths in their middle and shows them whole in their tooltips.
  The logo is `packaging/icons/logo-on-dark.svg`, a resource of the program, whose few path elements
  the dialog reads and draws itself rather than depending on Qt SVG; without it the dialog shows the
  program's icon and the name. Licences shows the notices of the build (see
  [Packages](../developer/packaging.md#packages)) verbatim. Acknowledgements takes single credit and
  licence lines from them and adds text of its own and the credits of the processes. The
  acknowledgements are HTML whose links take the accent colour when the text is set, so the dialog sets it again when the palette
  changes; links open in the system's browser only when clicked. The dialog is at most 780 × 720 and
  smaller on a smaller screen, where the About tab scrolls.

## Program log

**Help › Show Program Log** lists the messages of this run, with details that the console leaves
out, one line each with date, time and severity. **Show** chooses the severities and **Search**
filters the lines. **Copy** and **Save As...** take the lines shown, **Open Log Folder** shows the
log files, and **Clear** empties the list, not the console. The list keeps the last 10000 entries.

`Log::add_entry` masks common credentials before storing a message or sending
it to the console. The program log also filters direct writes such as fatal Qt messages.
It replaces the home folder with `~`, the user name (three or more characters) with `<user>`
and the computer name with `<host>`. File names, other paths and free text may remain.
The window asks users to check excerpts before sharing them. Each run writes its log line by
line, to `logs/starbench.log` in the user's data location (`QStandardPaths::AppDataLocation`):
a file holds at most 1 MiB, a longer run goes on in a new one, and the last four files are kept
(`starbench.1.log` is the one before the newest). Qt's fatal errors are written at once, since
the program ends after them. The file is not written by `--self-test` or the tests, which make
their own main windows; nothing leaves the computer.

## Command line options

The graphical program takes these options for one run; they are not stored.

| Option | Effect |
|---|---|
| `--history-directory <folder>` | Writes older states of the history to this folder |
| `--no-history-directory` | Writes no states to disk |
| `--mcp`, `--mcp-port <port>` | Switches on the server for [assistants](assistants.md) |
| `--self-test` | Checks the installation and exits |

## See also

- [Workspace](workspace.md)
- [Privacy and support](../privacy.md)
