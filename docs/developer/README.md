<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Developer documentation

These pages are for those who change Starbench or its documentation. [Architecture](../architecture.md) gives an
overview of the parts, and [CONTRIBUTING.md](../../CONTRIBUTING.md) says how to contribute.

## First

| Page | What it describes |
|---|---|
| [Building](building.md) | What the build needs, its options and targets, and how programs and tests run from the build folder |
| [Testing](testing.md) | How the test suites are organised, how to run them, and what the tests of each area check |
| [Recorded figures](recorded-figures.md) | Measured figures of the former documentation that no test asserts |
| [Writing the documentation](documentation.md) | The rules for every page under `docs/` |

## The engine

| Page | What it describes |
|---|---|
| [Process declarations](process-declarations.md) | What a process says about itself, what each interface makes of it, and how to add a process |
| [Images](images.md) | The image in memory, and the code that reads and writes image files |
| [Document model](document-model.md) | An open image with its layers, masks, selection, history and variants |
| [Compute layer](compute-layer.md) | How the engine computes on the CPU: threads, memory and shared filters |
| [GPU](gpu.md) | How the engine uses a GPU device, for those who write or change a kernel |
| [Preprocessing](preprocessing.md) | The run from frame files to stacks, and the commands that work on lists of frames |
| [Star catalogue services](star-catalogue-services.md) | The code that asks online services for stars and for cutouts of sky surveys |
| [Annotation data](annotation-data.md) | The code that fetches, reads and joins the catalogues of Annotation |
| [Bridges](bridges.md) | How the engine runs an outside program as a process, and how to add a bridge |
| [Script host](script-host.md) | How a user's Python script becomes a process and runs in a process of its own |

## The program

| Page | What it describes |
|---|---|
| [GUI](gui.md) | The code of the graphical program: its files and classes, and where a new window, panel or tool goes |
| [User interface principles](ui-principles.md) | The rules that apply to every window that is added |
| [Translations](translations.md) | How a text gets translated, and how a language is added |
| [MCP server](mcp-server.md) | How the server for assistants is built, what each tool takes, and how to add a tool |

## Packages

| Page | What it describes |
|---|---|
| [Packaging](packaging.md) | How the packages are made on each system, and what is checked on the way |

## Templates

| Page | What it is for |
|---|---|
| [Process page template](templates/process.md) | The page of a process, and of a preprocessing command |
| [Method page template](templates/method.md) | A page of mathematics that several pages share |
| [Bridge page template](templates/bridge.md) | The page of a process that runs an outside program |
| [User page template](templates/user.md) | A page about using the program |
| [Format page template](templates/format.md) | The specification of a file |
