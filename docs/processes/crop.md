<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Crop

This page is not written yet.

`crop` · Menu: Geometry · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS crop -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Mode | `mode` | | one of `rectangle`, `fractions`, `margins`, `canvas`, `turned` | `rectangle` | | How the part to keep is given.<br>`rectangle` (Rectangle in pixels): Left, Top, Width and Height in pixels; the rectangle must lie inside the image.<br>`fractions` (Rectangle in fractions): The rectangle in fractions of the image's width and height, for any size of image.<br>`margins` (Margins): Pixels to cut away (negative) or add (positive) at each edge.<br>`canvas` (Canvas size): A new width and height, with the image anchored at a corner, an edge or the centre.<br>`turned` (Turned rectangle): A rectangle about its centre, turned, scaled and mirrored as the handles on the image set it. |
| Left | `left` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Number of pixel columns cut away at the left edge: the column where the kept rectangle starts, counted from 0 at the left edge of the image. |
| Top | `top` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Number of pixel rows cut away at the top edge: the row where the kept rectangle starts, counted from 0 at the top edge of the image. |
| Width | `width` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Width of the kept rectangle in pixels. 0 keeps everything from Left to the right edge of the image. |
| Height | `height` | Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `rectangle` | Height of the kept rectangle in pixels. 0 keeps everything from Top to the bottom edge of the image. |
| Left (fraction) | `relative_left` | Rectangle | real number from 0 to 1 | `0` | `mode` is `fractions` | Where the kept rectangle starts, as a fraction of the image's width from its left edge (0.1 cuts away a tenth). Used with Rectangle in fractions. |
| Top (fraction) | `relative_top` | Rectangle | real number from 0 to 1 | `0` | `mode` is `fractions` | Where the kept rectangle starts, as a fraction of the image's height from its top edge. Used with Rectangle in fractions. |
| Width (fraction) | `relative_width` | Rectangle | real number from 0 to 1 | `1` | `mode` is `fractions` | The width of the kept rectangle as a fraction of the image's width; its edges are rounded to the nearest pixel. Used with Rectangle in fractions. |
| Height (fraction) | `relative_height` | Rectangle | real number from 0 to 1 | `1` | `mode` is `fractions` | The height of the kept rectangle as a fraction of the image's height. Used with Rectangle in fractions. |
| Left margin | `margin_left` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the left edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Top margin | `margin_top` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the top edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Right margin | `margin_right` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the right edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Bottom margin | `margin_bottom` | Margins and Canvas | whole number from -1000000 to 1000000 px | `0` px | `mode` is `margins` | Pixels at the bottom edge. Positive adds that many pixels of the fill, negative cuts that many away. Used with Margins. |
| Canvas width | `canvas_width` | Margins and Canvas | whole number from 0 to 1000000 px | `0` px | `mode` is `canvas` | The width of the result in pixels; 0 keeps the image's. Wider adds the fill, narrower cuts away, on the sides Anchor says. Used with Canvas size. |
| Canvas height | `canvas_height` | Margins and Canvas | whole number from 0 to 1000000 px | `0` px | `mode` is `canvas` | The height of the result in pixels; 0 keeps the image's. Used with Canvas size. |
| Anchor | `anchor` | Margins and Canvas | one of `top_left`, `top`, `top_right`, `left`, `centre`, `right`, `bottom_left`, `bottom`, `bottom_right` | `centre` | `mode` is `canvas` | Where the image stays on the new canvas; the canvas grows or shrinks on the other sides. At the centre, an odd difference goes to the right or bottom. Used with Canvas size.<br>`top_left` (top left): The image stays at the top left of the canvas.<br>`top` (top): The image stays at the top of the canvas.<br>`top_right` (top right): The image stays at the top right of the canvas.<br>`left` (left): The image stays at the left of the canvas.<br>`centre` (centre): The image stays at the centre of the canvas.<br>`right` (right): The image stays at the right of the canvas.<br>`bottom_left` (bottom left): The image stays at the bottom left of the canvas.<br>`bottom` (bottom): The image stays at the bottom of the canvas.<br>`bottom_right` (bottom right): The image stays at the bottom right of the canvas. |
| Centre X | `centre_x` | Turned Rectangle | real number from -1000000 to 1000000 px | `0` px | `mode` is `turned` | The centre of the turned rectangle, in pixels from the left edge of the image (the centre of an image 1000 pixels wide is 500). It must lie on the image. Used with Turned rectangle. |
| Centre Y | `centre_y` | Turned Rectangle | real number from -1000000 to 1000000 px | `0` px | `mode` is `turned` | The centre of the turned rectangle, in pixels from the top edge of the image. Used with Turned rectangle. |
| Rectangle width | `turned_width` | Turned Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `turned` | The width of the turned rectangle in pixels of the image; 0 takes the image's width. Used with Turned rectangle. |
| Rectangle height | `turned_height` | Turned Rectangle | whole number from 0 to 1000000 px | `0` px | `mode` is `turned` | The height of the turned rectangle in pixels of the image; 0 takes the image's height. Used with Turned rectangle. |
| Angle | `angle` | Turned Rectangle | real number from -180 to 180 ° | `0` ° | `mode` is `turned` | How far the rectangle is turned anticlockwise on the image, in degrees (clockwise if negative); the result shows it upright, so the picture turns the other way. Used with Turned rectangle. |
| Scale | `scale` | Turned Rectangle | real number from 1 to 10000 % | `100` % | `mode` is `turned` | The size of the result in percent of the rectangle: 50 % makes each side half as long. Used with Turned rectangle. |
| Mirror left to right | `flip_horizontal` | Turned Rectangle | `true` or `false` | `false` | `mode` is `turned` | Mirrors the result left to right. Used with Turned rectangle. |
| Mirror top to bottom | `flip_vertical` | Turned Rectangle | `true` or `false` | `false` | `mode` is `turned` | Mirrors the result top to bottom. Used with Turned rectangle. |
| Interpolation | `interpolation` | Turned Rectangle | one of `auto`, `nearest`, `bilinear`, `bicubic`, `bspline`, `mitchell`, `lanczos3`, `lanczos4` | `auto` | `mode` is `turned` | How the new pixels are computed from the pixels of the image for a turned or scaled rectangle (used with Turned rectangle). When the image is reduced, every method averages over the pixels that one new pixel covers, so that fine detail and noise do not alias. Crops by whole pixels, quarter turns and mirror images copy the pixels exactly whatever is chosen.<br>`auto` (Automatic): Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or reduced a little; Mitchell-Netravali where it is reduced to half its size or less, which keeps the noise from turning into coarse grain.<br>`nearest` (Nearest neighbour): Takes the value of the nearest pixel unchanged: no new values, but jagged edges, and stars that shift by up to half a pixel.<br>`bilinear` (Bilinear): Mixes the four nearest pixels: smooth, a little soft, never overshoots.<br>`bicubic` (Bicubic): Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within the range of its pixels so that no dark rings appear around stars.<br>`bspline` (Cubic B-spline): The cubic B-spline: very smooth and free of rings, but softens stars and noise noticeably; it does not keep the values of existing pixels.<br>`mitchell` (Mitchell-Netravali): The cubic filter of Mitchell and Netravali: a balance of sharpness and smoothness, good for strong reductions.<br>`lanczos3` (Lanczos-3): Three-lobed Lanczos: keeps stars and fine detail sharpest; held within the range of its pixels so that no dark rings appear around stars.<br>`lanczos4` (Lanczos-4): Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, held within the range of its pixels in the same way. |
| Fill with | `fill` | Fill | one of `zero`, `value`, `none` | `zero` | `mode` is `margins`, `canvas` or `turned` | What the pixels hold where the part reaches beyond the image (margins, a larger canvas, a turned rectangle over an edge). In an image with layers, masks and the selection get 0 there, so that layers above the bottom one leave it to the bottom layer and it is not selected.<br>`zero` (Black): 0 in every channel.<br>`value` (Colour): The values of Red, Green and Blue below; an image of one channel takes Red.<br>`none` (No value): Pixels without a value (NaN), which statistics, stretches and integration leave out, as the borders of registered frames. |
| Red | `fill_red` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the first channel (the only one of a grey image) where the image is filled, from 0 to 1. |
| Green | `fill_green` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the second channel where the image is filled. |
| Blue | `fill_blue` | Fill | real number from 0 to 1 | `0` | `fill` is `value`, and `mode` is `margins`, `canvas` or `turned` | The value of the third channel (and of any further one) where the image is filled. |

<!-- END GENERATED PARAMETERS crop -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU crop -->

The process runs on the CPU only.

<!-- END GENERATED GPU crop -->

## From the command line and Python

## Sources

## See also
