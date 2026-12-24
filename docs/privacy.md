<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Privacy and support

Starbench does not submit bug reports or upload crash logs automatically. If you ask for help
in a public issue or pull request, anyone can read what you post and download its attachments.

## What to share

1. Give the version, operating system, steps, expected result and actual result. Add the GPU
   and driver if relevant. **Help › About Starbench › Copy** leaves out the local path fields.
2. If the error message matters, copy just the relevant lines from **Help › Show Program Log**.
   Read the text before posting. Replace names, paths, private coordinates and credentials
   with invented values. Leave out complete logs, settings, licence files and crash dumps.
3. Prefer a synthetic example. Inspect screenshots for file tabs, recent folders, coordinates,
   notifications and access keys. Check attachments for observer and site names, observation
   times, GPS and other metadata, including FITS keywords, XISF properties and EXIF tags.
   A project can contain additional layers, catalogue information, earlier pictures in named
   snapshots, comments, process parameters and workflow settings. Review paths, expressions and
   notes in workflow templates before sharing them. Process icons of the preprocessing windows,
   and files that hold them, contain the paths of the frames, masters and output folders they
   were set up with; review them before sharing.
4. If a picture is enough, use **Export** to make a PNG or JPEG. Starbench omits source header
   keywords from these exports. Check the visible image too. Cropped screenshots, annotations
   and captions can still identify people or places. Only share material you may publish.

If you post sensitive data by mistake, remove it from the post and its attachments where you
can. Replace exposed keys immediately. For MCP, choose **New Key** in Settings, confirm with
**OK** and update your clients. Copies may already exist in notifications or downloads.
[Ask for removal](#moderation-and-removal) without repeating the sensitive information.

## Moderation and removal

Starbench has one maintainer. The repository owner, [nitr57](https://github.com/nitr57),
handles removal requests. In the existing issue or pull request, mention `@nitr57`.
Identify the affected comment or attachment by its link and ask for removal. Do not copy
its contents into another post. If the link itself contains a secret, refer to the comment
by date instead. Never post credentials or proof of identity. For material that cannot safely
be discussed in public, or if you cannot reply, use [GitHub Support](https://support.github.com/).
A report to GitHub goes to the platform operator. It does not open a private conversation with
the maintainer. Do not start a new public issue to send private information.

The maintainer should handle the request as follows.

1. Limit further exposure. Ask the author to edit the post, remove attachments and rotate
   any exposed credentials. Use the moderation controls available to remove sensitive content
   and check whether it remains in edits, quotations or linked reports.
2. Avoid downloading attachments. If a local copy is needed to reproduce a fault, use a
   restricted folder, separate it from the repository and delete the copy and derived files
   as soon as the investigation no longer needs them. Use a synthetic case in tests.
3. Check project-controlled copies, including logs and release attachments. Escalate items
   outside the maintainer's control to the platform operator. Confirm the actions taken and
   any outstanding limitations without repeating the data. A public edit cannot recall copies
   already delivered to other people.

## What stays on your computer

- The desktop application records completed tutorials in its local settings.
- The desktop application keeps settings, recent paths, caches and, when enabled, undo data
  on disk. A catalogue cache can reveal which parts of the sky you worked on. Preprocessing
  output folders can include file lists, reports and logs. Review them before sharing a folder.
- A workspace file (`.sbworkspace`) holds paths, settings and preview pictures of the open
  images. Review it before sharing.
- The program log keeps up to four files of up to 1 MiB each. Use **Open Log Folder** to find
  them. Clearing the log window leaves the files and the console intact. The log omits local
  paths from the system information at startup. It abbreviates the home folder and masks some
  names and common credential formats. Other paths, filenames, free text and coordinates can
  remain. Console and terminal output can contain additional details.
- Processing can write temporary copies of image data. An interrupted run may leave files
  behind. Use folders accessible only to you for temporary data, history, projects and logs.
  A shared or synchronised folder may make local files available elsewhere.
- Preprocessing creates a separate `.starbench-temporary-…` directory in the output folder.
  On POSIX it requests owner-only access when creating it. Windows inherits permissions from
  the parent. After a crash, close all running instances before inspecting leftovers. Check
  that the folder belongs to the interrupted job and keep any needed files before removing
  it. Never delete a folder based on its name alone. The result files, reports and logs
  outside this temporary folder are separate.

## What can leave your computer

The desktop application asks before the first online star catalogue or survey query by default.
Choose **Never** under **Edit › Settings › Star Catalogue** to limit these queries to local
data. Use `--offline` or `online=False` for the corresponding CLI or Python operations.
Under **Never** the catalogue download window downloads nothing either. The desktop setting
does not control the annotation catalogue downloads, the Siril SPCC database download, other
programs or custom transports. A connected assistant can start processing that uses your catalogue settings.

### Update checks

On the first normal desktop start without a saved choice, Starbench asks once before
contacting GitHub for updates. Choose **Stable** (preselected) or **Nightly**.
**Check on Startup** checks that channel immediately and at each subsequent normal
desktop start. **Only Manually** or closing the prompt saves the channel without enabling
automatic checks. Starting with `--mcp` skips both the prompt and the automatic check.
Choose **Help › Check for Updates** to check once.
In **Edit › Settings › Updates** you can select a channel and enable or disable startup checks
at any time. Starbench stores these choices and the last update pages shown locally.
Changing channels does not install software.

Checks contact `api.github.com` over HTTPS. Stable requests the latest release. Nightly
requests the 100 most recent repository artifacts and checks up to five matching runs
for a push to `develop` in CI or, on macOS, in the macOS workflow. GitHub receives the IP
address, time, requested path and the name Starbench.
The app compares versions locally and sends no images, installed version, device identifier,
cookies or account credentials. Opening the download page starts a separate browser session
with GitHub, where downloading CI artifacts requires signing in. See the
[GitHub privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement)
for how GitHub handles requests and international transfers.

### Built-in online services

These requests use HTTPS. Providers can see the network address, request time and requested
data. The built-in catalogue and survey requests do not send image pixels.
Star catalogue and survey requests also name the Starbench version.

- [Gaia searches and spectra](../README.md#star-catalogue) send sky regions, magnitude
  limits or star identifiers to `gea.esac.esa.int`. File and range requests to
  `cdn.gea.esac.esa.int` may also identify a sky region.
- VizieR queries can send the same search details to `vizier.cds.unistra.fr` and mirrors at
  `vizier.cfa.harvard.edu`, `vizier.idia.ac.za` and `vizier.iucaa.in`.
- H-alpha cutouts identify the survey, sky position, orientation, scale and dimensions to
  `alasky.cds.unistra.fr` or `alaskybis.cds.unistra.fr`.
- Annotation requests the selected catalogue files from `raw.githubusercontent.com`,
  `www.pas.rochester.edu` and `vizier.cfa.harvard.edu`.
- The optional Siril SPCC database download requests a versioned archive from `gitlab.com`
  after explicit approval.

A failed query can cause a second service to receive a request. Annotation and SPCC downloads
request files independently of your picture. The Bright Star Catalogue comes from VizieR V/50
via HTTPS and retains its previous checksum. Importing local files, including a stellar
temperature table, requires no network request.

### Assistants, scripts and external tools

The MCP server is off by default. When enabled it listens on loopback. A client with the key
can read images, paths and headers, and may pass results to a remote service. Check the client
before granting access. Both Copy buttons put the full secret on the clipboard, even when
hidden. Clipboard managers may retain or synchronise it. Treat settings and client backups
as sensitive. Rejected host, origin and key checks log only the reason. Successful sessions
can record the assistant name and actions. Review log excerpts before sharing them.

Only run software you trust. Scripts and external tools can read local data, produce their
own logs and make network requests, for example to fetch a model. GraXpert contacts a server
of its project whenever it starts, also when Starbench only asks for its version, and downloads
a model that is missing without asking. The same applies to a
program you choose to open a file externally. Network shares and synchronised folders can
also transfer data independently of Starbench.
