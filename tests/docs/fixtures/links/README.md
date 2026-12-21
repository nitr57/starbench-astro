<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Links

Right: [a page](docs/page.md), [a folder](docs/), [this page](#links), [a site](https://example.org/x),
<docs/page.md>, [a page with a title](docs/page.md "The page"), ![a picture](docs/picture.svg),
[by reference][page], [page] and [a link over
two lines](docs/page.md).

Code is no link: `[a](nowhere.md)`, and

    w[C][s] in an indented block, [a](nowhere.md)

```text
[a](nowhere.md)
```

Dead: [a page](docs/gone.md), ![a picture](docs/gone.svg) and
[another case](docs/Page.md).
<img alt="a picture" src="docs/gone.png">
Without a target: [here]() and [there](https://).
[No definition][nowhere].
Allowed: [a page](docs/later.md).

[page]: docs/page.md
[page]: docs/page.md
[unused]: https://example.org/unused
[dead]: docs/gone-as-well.md

[The dead one][dead].
