<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Bridge page template

For a process that runs an outside program, `docs/processes/<identifier>.md`. The page describes
what Starbench does; how the outside program works is for that program to say. What holds for all
bridges, such as installing a program, its path and accepting its licence, stands once in
[External tools](../../user/external-tools.md). The rules every page follows are in
[Writing the documentation](../documentation.md).

Copy the block and replace what stands in angle brackets. All sections stay, in this order.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Task> (<Program>)

`<identifier>` · Menu: External Tools · Needs: <program>, installed by you

<One sentence: what the image looks like afterwards.>

## In the program

<The window, and where the program is set up: link [External tools](../user/external-tools.md).>

## Parameters

<!-- BEGIN GENERATED PARAMETERS <identifier> -->
<!-- END GENERATED PARAMETERS <identifier> -->

## What Starbench does around the run

- <How the image is handed over, values outside 0 to 1 included.>
- <What is done with the result.>

## GPU

<!-- BEGIN GENERATED GPU <identifier> -->
<!-- END GENERATED GPU <identifier> -->

<Whether the outside program can use the GPU, and how that is chosen.>

## Limits

- <What the bridge does not do.>

## See also

- <Links to related pages.>
````

## The sections

- **Title and header line.** The title is the label of the declaration, letter for letter: the task,
  then the program in brackets. The header line names the program the user has to install.
- **In the program.** What the window offers beyond its parameters.
- **Parameters.** The table between the markers is generated. Below it stands only what the table
  cannot hold.
- **What Starbench does around the run.** The steps before and after the outside program, each
  checked in the code, with the line `` Code: `<file>`, function `<name>`. ``
- **GPU.** The block between the markers is generated and speaks of Starbench's own code. Whether
  the outside program uses the GPU goes below it.
- **Limits.** Kinds of images the bridge refuses, and what is lost on the way.
- **See also.** The processes of Starbench for the same task.

Statements on the licence of the outside program are taken from
[Licensing](../../licensing.md) by a link and are not written anew here. Text from the outside
program's own documentation is not taken over.
