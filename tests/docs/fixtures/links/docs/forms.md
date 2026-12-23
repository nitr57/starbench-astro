<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Forms of links

Right: a note[^1], [an escaped quote](page.md "the \"page\""), <a href='page.md'>a page</a>,
[a [nested [name]]](page.md), [a space in brackets](<two words.md>), f[x](a), and
<img srcset="picture.svg 1x, picture.svg 2x" src="picture.svg">.

Dead: [a space](missing page.md), <a href='gone-1.md'>single quotes</a>, <A HREF="gone-2.md">capitals</A>,
[a [nested [name]]](gone-3.md), [a [nested [name]]][gone], [an escaped quote](gone-4.md "the \"page\""),
<img srcset="picture.svg 1x, gone-5.svg 2x" src="picture.svg">, a note[^2].

[^1]: A note.
