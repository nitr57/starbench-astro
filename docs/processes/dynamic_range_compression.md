<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Dynamic Range Compression

This page holds text moved from the former documentation and is not rewritten yet.

`dynamic_range_compression` · Menu: Tone · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 648-694 segment 3 -->

When the stretch leaves the core of a galaxy
or a bright nebula as a pale blob, Dynamic Range Compression, next to Curves in the Tone group,
enhances the local contrast at several scales, the more the closer to white, so that the nucleus
and the dust lanes show again, and then brings the background back to its brightness; its fine
and broad ringing corrections lift dark rims around stars and dark halos around a core. Its
Smoothing can take, instead of the fast wavelets, the medians of discs at each scale, which leave
shallower dark rings around stars on the sky and keep sharp edges, at a far higher cost in time
(on the processor only).

## Parameters

<!-- BEGIN GENERATED PARAMETERS dynamic_range_compression -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Layers | `layers` | | whole number from 2 to 10 | `6` | | How many scales take part: structures up to about 2 to the power of Layers pixels across gain contrast against their surroundings, larger ones are scaled down with the rest of the image. 6 (the default) reaches about 64 pixels. Raise it for a large core in a large image, lower it to act on fine structure only. The shorter side of the image needs at least 33 pixels for 4 layers, 129 for 6, 513 for 8 and 2049 for 10; with more layers than it has room for, the result follows only its large-scale brightness and loses the local structure. This holds for Wavelets; Medians have no such limit. |
| Smoothing | `smoothing` | | one of `wavelet`, `median` | `wavelet` | | How the surroundings of each pixel are found at each scale. Wavelets (the default) take a weighted mean, which is fast. Medians take the middle value of a disc around each pixel, which a small bright star cannot pull up: on the sky they leave shallower dark rings around stars, and they keep sharp edges. Medians take longer, the more so the more layers: about 3 times as long as Wavelets with 6 layers, 6 times with 8 and 30 times with 10. They run on the processor, also when a GPU device is chosen.<br>`wavelet` (Wavelets): The surroundings as a weighted mean at each scale: fast.<br>`median` (Medians): The surroundings as the median of a disc at each scale: fewer rings around stars, far slower. |
| Iterations | `iterations` | | whole number from 1 to 8 | `1` | | How often the treatment is repeated on its own result. Each repetition brings out the structure further; 1 (the default) is usually enough. |
| Invert every second iteration | `inverted_iterations` | Fine tuning | `true` or `false` | `true` | | Used with two or more iterations: every second iteration treats the negative of the image and turns the result back, so that it brings out dark structure where the others bring out bright structure. On by default, since at Overdrive 0 each iteration on the image itself darkens it and each one on its negative brightens it, so that the two kinds take turns rather than darkening it further every time; with one iteration it changes nothing. |
| Overdrive | `overdrive` | | real number from 0 to 1 | `0` | | Makes the effect stronger by keeping less of the brightness of the input: at 0 (the default) the input is scaled by its local contrast, at 1 only the local contrast is left and the image looks like a relief of its structure. |
| Lightness mask | `lightness_mask` | Fine tuning | `true` or `false` | `false` | | Protects the dark parts: the result of each iteration is mixed with what the iteration started from, weighted by its brightness, so that the sky and other dark areas keep their values and their noise while bright areas take the full effect. The brightness is that of the pixel: in RGB the lightness L\* of its colour, the same for its three channels; in Lightness and Intensity the plane treated; in a mono image the sample. Off by default. |
| Midtones balance | `midtones` | | one of `automatic`, `manual`, `none` | `automatic` | | How the brightness is set after each iteration of the treatment, which darkens the image as a whole, before the lightness mask. Automatic (the default) brings the median, usually the sky, back to where it was before the iteration; Manual applies the midtone given below; None leaves the result as dark as the treatment made it.<br>`automatic` (Automatic): A midtone curve that brings the median of each iteration's result back to the median of its input, all channels together.<br>`manual` (Manual): A midtone curve with the midtone given as Midtone, after each iteration.<br>`none` (None): The result as the treatment gives it, usually much darker than the image. |
| Midtone | `midtones_balance` | | real number from 0.001 to 0.999 | `0.5` | `midtones` is `manual` | Used when Midtones balance is Manual: the brightness of the result that becomes middle grey. Values below 0.5 brighten, values above 0.5 darken, and 0.5 (the default) changes nothing. Black and white do not move. |
| Fine ringing correction | `fine_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Evens out how strongly the treatment changed each pixel against its input: pixels it darkened more than most, such as the dark rims it can leave around stars and sharp edges, are brightened, and pixels it darkened less are darkened. Applied after the midtones balance with ten times this strength; if that takes the image out of the range from black to white, the whole image is scaled back into it, which at high values makes it look like its negative. 0 (the default) leaves it out; start with about 0.01. |
| Broad ringing correction | `broad_ringing` | Fine tuning | real number from 0 to 1 | `0` | | Brightens pixels that the treatment left darker than the large-scale brightness of the image around them, such as a dark halo around a bright core: by this value where the result lies furthest below that brightness, not at all where it lies furthest above. Applied after the fine ringing correction; if it takes the image above white, the whole image is scaled back into the range from black to white. 0 (the default) leaves it out. |
| Amount | `amount` | Fine tuning | real number from 0 to 1 | `1` | | How much of the result replaces the image: 1 (the default) the whole result, 0.5 the mean of the image and the result, 0 nothing. |
| Colour | `colour` | | one of `rgb`, `lightness`, `intensity` | `rgb` | | How a colour image is treated. Red, green and blue (the default) treats the three channels together, with one scale for all, which also brings back the colours of a core that the stretch made white; Lightness treats the CIE lightness and keeps a\* and b\*; Intensity treats the mean of the brightest and the darkest channel and keeps hue and saturation. Mono images and images with other than three channels are treated channel by channel, with one scale for all.<br>`rgb` (Red, green and blue): The three channels together, with one scale for all.<br>`lightness` (Lightness): The CIE L\* of each pixel (sRGB, D50 white); a\* and b\* stay.<br>`intensity` (Intensity): The mean of each pixel's brightest and darkest channel; hue and saturation stay. |
| Preserve hue | `preserve_hue` | | `true` or `false` | `false` | `colour` is `rgb` | Used with Red, green and blue: every pixel gets back the hue it had (the hue angle of CIE LCh) with its new lightness and chroma, so that colours do not shift. Off by default. |

<!-- END GENERATED PARAMETERS dynamic_range_compression -->

## Method

<!-- MOVED FROM docs/architecture.md 935-1070 -->

  - `dynamic_range_compression`: multiscale compression by relative contrast. It rests on the
    stationary ("à trous") wavelet transform with the B3-spline kernel, the starlet transform
    (Holschneider, Kronland-Martinet, Morlet and Tchamitchian, "A real-time algorithm for signal
    analysis with the help of the wavelet transform", 1989; Starck and Murtagh, "Astronomical
    Image and Data Analysis", 2nd ed., 2006, chapter 2). How its layers are combined follows no
    publication. One pass on a plane y in 0..1
    with L layers: c_0 = 1 - y, the distance from white; c_{j+1} is c_j smoothed with
    (1, 4, 6, 4, 1) / 16 with its taps 2^j apart, columns then rows, the border reflected with
    the edge sample repeated (`... c b a | a b c ...`, period 2n beyond, unlike the mirror rule
    of `multiscale/starlet.h`) and kept in double precision; J = sum over j < L of
    (1 - c_j / c_{j+1}), a term 1 where c_{j+1} is not above 0 (inside pure white); a smoothing
    whose kernel, 4 * 2^j + 1 samples wide, is wider than the shorter side of the plane gives
    c_{j+1} = 0 and the term 1 - c_j / 1e-7, which outweighs the others, so that N follows the
    large-scale brightness alone (L layers need a shorter side of 2^(L+1) + 1 samples). J measures
    how much closer to white a pixel is than its surroundings, relative to its own distance
    from white (for small differences about log(c_L / c_0)). N = (J - min J) / (max J - min J)
    over the whole image and all planes treated together, 0 for a flat image, and the pass
    gives z = y^(1 - overdrive) N: smooth areas are all scaled by one factor and structure gains
    contrast, most of all near white. Each pass then applies the midtones balance, the midtone
    transfer function (`processes/midtone_transfer.h`): automatic (the default) brings the
    median of z, all planes pooled, back to the median of the pass's input y (`midtone_for`;
    left out where either median is 0 or 1), manual uses the given midtone; then the lightness
    mask mixes y and the balanced z as y + w (z - y), with w the lightness of y: L* / 100 of the
    pixel's three y (`to_lab`, as in the Lightness mode below), the same for the three channels,
    when red, green and blue are treated together (a pixel with a NaN or infinite sample weights
    its other samples by their own y); y itself in the plane of the Lightness and Intensity modes
    (L* / 100 or the intensity), in mono images and in images of other than three channels.
    Iterations repeat the pass; with
    `inverted_iterations` (on by default) every second one works on 1 - x and turns its result
    back. Two ringing corrections follow the iterations, each only with a value above 0 (they
    follow no publication either). `fine_ringing` f: with d = min x + 0.001, Q = (x + d) /
    (y + d) the ratio of result to input, q = Q scaled from its extremes to 0..1, x becomes
    x - 10 f (q - median q), the median of each plane being the value at rank n / 2: pixels the
    treatment darkened more than most are raised, which fills dark rims next to stars and
    edges. `broad_ringing` b: with A = 3 x + c_{L-1} + c_L + c_{L+1} of the input (3 (x - the
    mean of the input smoothed L - 1, L and L + 1 times), up to a constant; a smoothing wider
    than the shorter side of the image is left out), x becomes x + b (1 - (A - min A) /
    (max A - min A)), which lifts dark halos around bright cores. After each, an x that left
    0..1 is scaled linearly from its extremes back to 0..1. `amount` mixes the result with the
    input. Colour images are treated as red, green
    and blue together (one N and one median for the three), optionally with the hue angle of
    CIE LCh of the input put back (`preserve_hue`); or through L* / 100 of CIE L*a*b* with the
    sRGB transfer function and the sRGB matrix adapted to the D50 white, the white of the ICC
    profile connection space (ICC.1:2010), by the Bradford transform (to seven decimals, as
    tabulated by Lindbloom; `channels/lightness.h` gives the transfer function and f, its D65
    matrix gives other lightnesses), a* and b* kept; or
    through the HSL lightness (max + min) / 2 (Joblove and Greenberg, 1978) with hue and
    saturation kept. The colour modes clip to 0..1. Mono images and images with other than
    three channels are treated as red, green and blue are. Samples are clipped to 0..1 first;
    NaN and infinite samples (whole pixels in the lightness and intensity modes) take no part
    (normalised convolution, as in `multiscale/plane_filters.h`; left out of the extremes and
    the medians) and keep their values. The result depends on the whole image (one pixel can
    set max J or min J), so the process is not pointwise and previews compute it on the whole
    image. On a GPU device the whole process runs there in 64-bit floating point when the device
    holds the whole image: it goes there once and the result comes back once. The sums J are
    computed on whole planes (`dynamic_range_compression.comp`; the reach of ten layers, 2046
    pixels, is too wide for tiles) with the CPU's operations in the CPU's order: sums,
    differences and products native and rounded to nearest (execution mode `RoundingModeRTE`),
    divisions and the rounding of J to float with the prelude's `f64_div` and `f64_to_float`,
    whose results are correctly rounded on every device in either of its ways.
    `dynamic_range_compression_image.comp` prepares x, reduces the
    extremes of J over all planes, makes the passes and the final result in every colour mode;
    `gpu/median.h` finds the medians on the device by radix selection (four counting passes of 8
    bits over the keys of `statistics.cpp`), exactly those of `range_statistics`, and only the
    medians of each pass's input and result come back. The ringing corrections run there too,
    their extremes taken of values
    rounded to float as on the CPU and their medians of q found by `device_upper_median`; a few
    of their extremes come back where the CPU decides on them. Without the power
    y^(1 - overdrive) for an overdrive other than 0 and 1,
    the cube root and sRGB transfer function (Lightness, `preserve_hue`, the lightness mask of
    red, green and blue) and the hue of
    `preserve_hue`, the result is the CPU's bit for bit; the power comes from a logarithm and an
    exponential in double-double arithmetic, correctly rounded for all but a vanishing share of
    arguments, and `preserve_hue` scales a* and b* of the input to the new chroma instead of
    taking cosine and sine of the angle. On synthetic images of 24 megapixels the results were
    the CPU's bit for bit with overdrive and at most 1.5e-8 apart in a few samples with Lightness
    and `preserve_hue`; the tolerance is 2e-7. Single precision was measured and does not do: the
    same arithmetic in float differed by up to 3e-6 after one iteration on images with large
    areas close to white, 5e-5 after three and 6e-4 with `preserve_hue`, ten layers and two
    iterations. With the whole image the device holds 48 bytes per pixel for a mono image and 80
    for a colour one (56 with Lightness or Intensity), 16 more with NaN or infinite samples: 1.15
    and 1.9 GB for 24, 2.9 and 4.8 GB for 60 megapixels; beyond four planes treated, 4 more for
    each further one. A device whose largest buffer or what a process may take of its memory
    when it starts (see "GPU interface") cannot hold that computes only the sums J and the
    smoothings of the broad correction, one plane at a time (32 bytes per pixel, 48 with special
    values), with them going back to the CPU for the rest; the
    result is then the CPU's bit for bit. A device without 64-bit floats with rounding to nearest
    (`GpuDeviceInfo::float64`), or one that cannot hold even one plane at a time, leaves the
    process to the CPU, which the process reports as a message; the app shows such messages of a
    step in its console. The tests compare the results for the defaults and every setting with
    a plain NumPy implementation
    (`tests/make_dynamic_range_compression_reference.py`, which writes the expected results of
    its own synthetic images into `tests/dynamic_range_compression_reference.h`). `smoothing`
    chooses how c_{j+1} comes from c_j: `wavelet` (the default, as above, bit for bit as before
    the choice existed; settings stored without it get it) or `median`, scale j of the
    multiscale median transform (Starck, Murtagh and Bijaoui, "Image Processing and Data
    Analysis: The Multiscale Approach", 1998, chapter 1) of radius 2^j in
    `multiscale/median_transform.h`: at each sample the mean of the medians of the discs
    dx^2 + dy^2 <= r^2 and <= r^2 + r, true medians at every scale (a median of an even count is
    the mean of the two middle values), the borders reflected with the edge sample repeated
    (period 2n, so every radius is defined on every plane), samples that are not finite left out
    and kept. Everything else is the same; the median variant has no rule for kernels wider than
    the plane (every term is a ratio of two medians) and its broad correction always takes all
    three c_k. A median leaves a bright star out of the surroundings of the pixels near it once
    the star fills less than half of their discs, so the dark rings around stars on the sky are
    shallower (6 to 30 times on the made-up star field of the tests with 4 to 6 layers; on the
    slope of a bright core 3 times with 4 layers, but 1.5 times deeper with 5 and a little
    shallower with 6, as a star that fills part of a disc there moves its median along the
    slope), and sharp edges stay sharp. The transform is exact and fast: the plane is cut into
    square blocks; the values a block's discs reach are sorted once (exact ranks local to the
    block, Suomela, arXiv:1406.1717, 2014); the two discs travel through the block in a
    serpentine updating counts over the ranks, one sample in and out per row they span, and two
    pointers follow the medians (Huang, Yang and Tang, IEEE TASSP 27, 1979), with a second level
    of counts per 64 ranks (Perreault and Hebert, IEEE TIP 16, 2007); a block that reaches more
    than 2^15 values counts runs of 2^k ranks and finds the median inside its run by counting
    the disc's positions of each rank. A scale costs about 8 r + 4 count updates per pixel and
    its share of sorting the blocks; each layer more about doubles the time, which is far above
    that of the wavelets, whose scales all cost the same five-tap passes. Its working memory is
    bounded
    by 16 bytes per pixel (the blocks get smaller and fewer run at once where the threads would
    need more; for large radii all threads share one block at a time, sorting it by buckets and
    traversing it in strips of rows), with a floor of one block of the smallest side for every
    thread (`median_scratch_bytes`, at most 512 MiB: about 0.7 MB per thread at radius 64 and
    8.3 MB at 256), since on a small plane at a large radius the bound alone left the threads one
    shared block (1024 x 1024 at radius 64: 35 times as long); the result does not depend on the
    number of threads or on that bound. With a GPU device chosen the process runs on the CPU and says so: a
    device path would need a sort or a radix selection per block and the running counts as the
    state of one invocation, and none is built. `tests/median_transform_test.cpp` compares the
    transform with sorting every window, bit for bit (NaN, infinities, ties, both zeros, planes
    smaller than the discs, radii up to 300, threads and memory bounds), and checks constant
    planes, single bright pixels and straight edges; the NumPy reference models the median
    variant with
    a plain sort per window. The method
    replaced a base and detail scheme with other parameters (`scales`, `strength`,
    `protection`, `balance`, `passes`); a process icon file that names them is refused with
    the message that names the parameter, as for any parameter a process does not have.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU dynamic_range_compression -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU dynamic_range_compression -->

## From the command line and Python

## Sources

## See also
