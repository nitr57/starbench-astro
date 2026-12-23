<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# User page template

For a page on how the program is used, `docs/user/<name>.md`. The reader has the program in front of
them and wants to do something with it. The rules every page follows are in
[Writing the documentation](../documentation.md).

Copy the block and replace what stands in angle brackets. A page has as many sections on tasks as it
needs, and leaves out `Settings` when there are none.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Name of the window, panel or task>

<One or two sentences: what it is for, and where it is in the menus.>

## <Something the reader wants to do>

<What to click, drag or type, in the order in which it is done, and what the program then shows.>

## Settings

<Each setting with its name in the window, what it changes and where it holds.>

## Limits

- <What does not work, and what to do instead.>

## See also

- <Links to related pages.>
````

## What belongs on such a page

- **What the user sees and does**, with the names of menus, windows and buttons as the program shows
  them, and the keys.
- **What the program stores or sends**, where a task does so, by a link to the statement on it.
- **No class names, source files or tests.** They belong on the pages of the [developer
  documentation](../README.md), and mathematics belongs on the page of its process or method.
- **One page per subject.** The parameters of a process are on the page of the process.
