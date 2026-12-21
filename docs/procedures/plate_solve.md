<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Plate Solve

This page is not written yet.

`plate_solve` · Menu: Astrometry · Command: not written yet · GPU: not written yet

## When to use it

## In the program

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS plate_solve -->

`starbench-cli preprocess --set plate_solve.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Scale | `scale` | one of `image`, `pixel_scale`, `optics`, `unknown` | `image` | | How the size of a pixel on the sky is given: as the image gives it, as a pixel scale, as the optics, or unknown.<br>`image` (From the image): from the header keywords or the image's own solution, else unknown.<br>`pixel_scale` (Pixel scale): the pixel scale below.<br>`optics` (Focal length and pixel size): the focal length and the pixel size below.<br>`unknown` (Unknown): scales from 0.3 to 30 arcseconds per pixel are tried. |
| Pixel scale | `pixel_scale` | real number from 0.01 to 3600 ″/pixel | `1` ″/pixel | `scale` is `pixel_scale` | Arcseconds per pixel, about. |
| Focal length | `focal_length` | real number from 1 to 100000 mm | `500` mm | `scale` is `optics` | The focal length of the optics, with a reducer or a Barlow lens. |
| Pixel size | `pixel_size` | real number from 0.1 to 100 µm | `3.76` µm | `scale` is `optics` | The size of a pixel of the image, binning included. |
| Search radius | `search_radius` | real number from 0 to 90 ° | `2` ° | | How far from the centre given the image's centre may lie. |
| Distortion order | `distortion_order` | one of `none`, `order_2`, `order_3`, `order_4`, `order_5` | `order_2` | | The order of the polynomials (SIP) that follow the distortion of the optics. For mosaic panels try 3 and compare the RMS and alignment of stars in the overlaps.<br>`none` (None)<br>`order_2` (2)<br>`order_3` (3)<br>`order_4` (4)<br>`order_5` (5) |
| Blind solve | `blind` | one of `when_needed`, `always`, `off` | `when_needed` | | When Skyshot, a blind plate solver that runs as a separate program, looks for the position from the stars alone. Without Skyshot and its index, a run that needs it fails as without this setting.<br>`when_needed` (When needed): when no centre is given, or when the search around it finds nothing.<br>`always` (Always): first, whatever centre is given; the search around it follows if Skyshot finds nothing.<br>`off` (Off): never; a centre must be given. |

<!-- END GENERATED PARAMETERS plate_solve -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
