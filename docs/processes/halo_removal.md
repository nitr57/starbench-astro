<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Halo Removal

`halo_removal` · Menu: Background · Linear data: yes · GPU: CPU only

Halo Removal takes the round glow around bright stars out of an image. It measures the glow in rings
around each star and subtracts a smooth model of it, so that the nebula or galaxy beneath keeps its
light. The core of the star is left out of the model.

## When to use it

- A bright star spreads a wide, soft glow over a nebula, a galaxy or the sky.
- A star throws a round, evenly lit disc with a sharp edge, a reflection in the optics. Switch on
  **Reflection disc** for it.
- Use it on the linear image, after [Gradient Removal](gradient_removal.md) and before stretching.
  In linear data the halo adds to the light beneath it, so subtracting it gives that light back. In
  a stretched image the structure beneath keeps less of its contrast, and the process warns.
- It cannot tell a halo from a structure that is equally round and centred on the star, such as a
  round nebula around it. It does not remove diffraction spikes, rays or a halo that is not round,
  and it does not restore a clipped core.

## In the program

The process needs the position of a star, and there is no default for it. Until **Star x** and
**Star y** are set, there is neither a preview nor a step. The row **Position** below them has three
buttons:

- **Pick on Image**: the next click on the image sets the star. The click need not be exact, because
  the process looks for the star within 16 pixels. Esc or the button ends picking.
- **Add on Image**: every click adds a star, until Esc or the button ends it.
- **Find Stars**: looks for the brightest stars with a halo worth removing, at most eight, and adds
  those that are not in the list yet. A halo is worth removing if it stands at least 10 noise widths
  above the sky at twice the radius where the rings begin, and reaches at least 4 times the radius of the
  core. Stars without a halo reach about 5 on the
  test frames, the brightest stars of real frames 70 to 150.

The row **Stars** lists the stars and stands in place of **More stars**. The star chosen there is
the one the plot and the marks show, and the one **Pick on Image** moves. **Remove** takes it off
the list when there is more than one. A step can hold 16 stars; then **Add on Image** and **Find
Stars** are switched off. The row **Disc position** has a **Pick on Image** of its own, which works
while **Reflection disc** is on.

Below the settings a plot shows the measured profile on logarithmic axes: the rings as dots, the fit
dashed, the cap dotted, the model as a line and the disc dash-dotted. **Profile** chooses a channel
or all of them together. On the image, circles mark the search area before a measurement and
afterwards the centre, the core, the reach, the ring of the background, the sources and spikes that
were left out, and the disc. **Show masked pixels** tints every pixel the measurement left out.

The plot comes from the preview, which is on when the window opens and measures once a star is set, or
from **Apply**. It turns grey once the settings, the layer or its pixels differ from what was
measured; **Result** and **Strength** do not make it grey. On another image it is empty until the next measurement. While the
preview of another window is shown on the image, the marks and picking wait.

The preview computes the whole image at full size. **Halo** in the window chooses what becomes of
the model: not kept, a separate image, or a layer above the image with the blend mode Subtract. It
can be chosen while **Result** is the corrected image and the process acts on the pixels of a layer.
The process cannot be an adjustment layer, because the position of the star has no default. Saved
settings keep the positions in pixels: on another image the process measures there.

## Parameters

<!-- BEGIN GENERATED PARAMETERS halo_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Star x | `x` | | real number from -1 to 1000000 px | `-1` px | | The star's position across the image, in pixels from the left edge; -1 (the default) is not set, and the process asks for it. The process finds the centre near it (within 16 pixels). |
| Star y | `y` | | real number from -1 to 1000000 px | `-1` px | | The star's position down the image, in pixels from the top edge; -1 (the default) is not set. |
| More stars | `more_stars` | | text of at most 1000 bytes | empty | | The positions of further stars whose halos are removed in the same step, each as x, y in pixels, separated by semicolons ("812.4, 300; 1520, 988.5"); empty (the default) for the one star of Star x and Star y. Each star is measured with the models of the others taken out, so that halos that overlap are not taken twice. At most 15 positions.<br>Examples: `812.4, 300; 1520, 988.5` |
| Wing shape | `star_shape` | | one of `each`, `shared` | `each` | | Each star (the default): the wing of every star measured on its own. Shared: one wing shape measured from all the stars together, each star with its own brightness from its inner rings, which is steadier where structure beneath confuses the rings of a single star; far from the stars both are alike; a star whose halo differs, or whose rings are too few, keeps its own. Only with More stars.<br>`each` (Each star): The wing of every star measured on its own.<br>`shared` (Shared): One wing shape from all the stars, with a brightness for each star. |
| Reach | `reach` | | real number from 0 to 20000 px | `0` px | | How far from the star the halo is removed, in pixels. 0 (the default) finds it from the profile, where the halo has faded well below the noise. A smaller reach leaves the faint outer halo; a larger one measures the background farther out. |
| Channels | `channels` | | one of `shared`, `independent` | `shared` | | Shared (the default): one halo shape from all channels, scaled for each. Independent: each channel measured on its own, for a halo whose shape changes with the colour.<br>`shared` (Shared): One shape measured from all channels together, with a brightness for each channel.<br>`independent` (Independent): Each channel measured and modelled on its own. |
| Strength | `strength` | | real number from 0 to 1 | `1` | | How much of the measured halo is subtracted, from 0 (nothing) to 1 (all, the default). |
| Result | `result` | | one of `corrected`, `model` | `corrected` | | Corrected image (the default), or the halo model: what is subtracted, in place of the image.<br>`corrected` (Corrected image): The image with the halo subtracted.<br>`model` (Halo model): The modelled halo of every channel, in place of the image: what is subtracted, 0 beyond the reach. |
| Free halo centre | `free_centre` | Fine tuning | `true` or `false` | `false` | | Off (the default): the halo is centred on the star. On: its centre is searched within Centre bound of the star, for a halo that optics tilted or placed off the axis have shifted aside, which leaves a dark crescent on one side otherwise. |
| Centre bound | `centre_bound` | Fine tuning | real number from 1 to 64 px | `12` px | `free_centre` is `true` | How far from the star the halo centre may lie, in pixels. Only with Free halo centre. |
| Cap per ring | `ring_cap` | Fine tuning | `true` or `false` | `true` | | On (the default): in each ring the model never rises above the darkest pixels of the ring, with their noise, so that the halo is never taken deeper than the ring allows. Off only to see what the model alone gives. |
| Pixel clamp | `pixel_clamp` | Fine tuning | `true` or `false` | `false` | | On: also keeps each pixel at or above its surrounding background (a 5 x 5 median), so that nothing ends darker than the sky. Off by default: it leaves an imprint of the noise and of the structure. The process says how many pixels it lowered. |
| Reflection disc | `disc` | Reflection Disc | `true` or `false` | `false` | | On: also finds and subtracts the reflection disc of the star, an evenly lit disc with a sharp edge, often with a dark hole in its middle and often coloured, that a reflection in the optics throws about it, on the star or beside it. Off (the default): the round halo alone. Where no disc stands out, none is subtracted, and the process says so. |
| Disc x | `disc_x` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies across the image, in pixels from the left edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc y | `disc_y` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies down the image, in pixels from the top edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc bound | `disc_bound` | Reflection Disc | real number from 1 to 256 px | `32` px | `disc` is `true` | How far from Disc x and Disc y (or from the star) the disc's centre may lie, in pixels. Only with Reflection disc. |

<!-- END GENERATED PARAMETERS halo_removal -->

**More stars**: a semicolon or a new line separates the positions, a comma or a space the two
numbers of one. A given **Reach** applies to every star, **Disc x** and **Disc y** only to the
first. For the other stars the disc is looked for around the star.

### Which setting when

- **Channels**: Shared is steadier. Take Independent if the shape of the halo changes with the
  colour, as a lens can give. In `tests/halo_removal_test.cpp`, on a made-up halo of this kind and
  with a **Reach** of 200, Independent leaves a root mean square error in red of 0.23 noise widths
  and Shared one of 0.41.
- **Wing shape**: Shared is steadier where structure confuses the rings of a single star. In the
  test, on four stars of one shape over clouds and with a **Reach** of 200, the root mean square
  error from 20 to 60 pixels is 0.53 to 0.68 noise widths, against 0.75 to 0.99 with Each star. Far
  from the stars both are alike.
- **Reach**: a smaller reach leaves the faint outer halo. Give one if the process warns that the
  reach found crosses the border of the image, since the rings are then measured whole. A smaller
  **Reach** or a lower **Strength** also takes less if it warns that many pixels end below the
  background.
- **Free halo centre**: for a halo that is shifted to one side and leaves a dark crescent.
- **Pixel clamp**: only if single pixels must not fall below the sky. It leaves an imprint of the
  noise and of the structure.

## Method

The steps are done for each star.

1. The star is looked for within 16 pixels of the position: the brightest pixel that has a bright
   neighbour, so that a hot pixel is not taken. Its centre is found to 1/32 of a pixel, also for a
   clipped star. The model of the star leaves out the core around it.

   Code: `engine/src/processes/halo_removal.cpp`, functions `find_star` and `symmetry_centre`.

2. If **Reach** is 0, the distance is found at which the halo has sunk into the noise.

   Code: `engine/src/processes/halo_removal.cpp`, functions `reach_profile` and `automatic_reach`.

3. Everything that would disturb the measurement is masked: other stars and compact sources, spikes
   and bleeding columns, clipped pixels and pixels without a value.

   Code: `engine/src/processes/halo_removal.cpp`, functions `mask_compact_sources`, `mask_clipped`
   and `mask_spokes`.

4. With **Free halo centre**, the centre of the halo is searched within **Centre bound** of the
   star, to 1/8 of a pixel. It is the point about which the rings are most even: the medians of 16
   sectors of each ring differ least from the median of the ring, in noise widths and squared.

   Code: `engine/src/processes/halo_removal.cpp`, function `free_centre`.

5. A tilted plane is fitted to the sky just beyond the reach, for each channel. With **Reflection
   disc**, the disc is looked for and fitted together with the halo.

   Code: `engine/src/processes/halo_removal.cpp`, functions `fit_background` and `seek_disc`.

6. The typical brightness of each ring above that plane is measured. Near the star, where the halo
   is far brighter than anything beneath it, the model follows the rings. Farther out it is a smooth
   curve, so that a nebula that crosses a ring stays.

   Code: `engine/src/processes/halo_removal.cpp`, functions `ring_statistics`, `fit_power_law` and
   `hybrid_model`.

7. With **Cap per ring**, the model is lowered wherever it would take more than the darkest part of
   a ring allows.

   Code: `engine/src/processes/halo_removal.cpp`, functions `build_model` and `measure_disc_cap`.

8. The model is subtracted, from nothing at the core to all of it farther out and back to nothing at
   the reach.

   Code: `engine/src/processes/halo_removal.cpp`, type `StarModel`, function `weight_at`; type
   `HaloRemoval`, function `run`.

With several stars, the steps are repeated in rounds; see [Several stars](#several-stars).

## Mathematics

All distances are in pixels, and brightnesses are in the units of the image.

| Symbol | Meaning |
|---|---|
| $v$, $v'$ | a sample before and after the process |
| $c$ | number of a channel |
| $\rho$ | distance of the pixel from the centre of the star |
| $r$ | distance of the pixel from the centre of the halo; the same as $\rho$ without `free_centre` |
| $C$ | radius of the core |
| $H$ | width of the star at half its height |
| $t$ | radius of the flat top of a clipped star |
| $R$ | reach: `reach`, or the distance found if that is 0 |
| $B$ | background plane at the pixel |
| $S(u)$ | smooth step from 0 to 1 |
| $\eta$ | the parameter `strength` |
| $k$ | number of a ring, counted outwards |
| $r_k$, $n_k$ | mean distance and number of the pixels measured in ring $k$ |
| $T(r)$ | trend: the medians of the rings, joined by straight lines |
| $m_k$, $h_k$ | median and mode of ring $k$ |
| $q_k$ | value below which 10 % of ring $k$ lies |
| $s_k$, $\sigma_k$ | scatter and noise of ring $k$ |
| $W(r)$ | power law of the halo, with the brightness $A$, the radius $r_0$ and the slope $\alpha$ |
| $b$ | constant of the fit, which is never subtracted |
| $F_k$ | fitted halo in ring $k$ |
| $g_k$ | share of the measured median in the model |
| $M_k$, $M(r)$ | model of the halo in ring $k$, and between the rings by straight lines |
| $a_c$ | brightness of channel $c$ in units of the shared shape |
| $L_k$ | cap of ring $k$ |
| $E$ | lower edge of the background |
| $d$ | distance of the pixel from the centre of the disc |
| $P(d)$ | shape of the disc, with the outer radius $R_o$, the radius of the hole $R_i$ and the softness $w$ of its edges |
| $D$ | brightness of the disc |

### What is subtracted

$$
v' = v - \eta \thinspace S\left(\frac{\rho - C}{0.5 \thinspace C}\right)
\left(1 - S\left(\frac{r - 0.85 \thinspace R}{0.15 \thinspace R}\right)\right)
\left(M(r) + D \thinspace P(d)\right), \qquad r < R
$$

$$
S(u) = 3 u^2 - 2 u^3, \quad u \text{ limited to } 0 \text{ to } 1
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `run`, `weight_at`, `core_weight`,
`taper_weight` and `smoothstep`.
Source: [S1] and [S6] for a halo model scaled to the star and subtracted; the two smooth steps are
Starbench's choice: the model rises from nothing outside the core and meets the background at the
reach.

The first step is 0 inside the core and 1 from 1.5 times its radius on. The second takes the model
back to nothing over the outer 15 % of the reach. $M(r)$ and $D \thinspace P(d)$ are the values
after the cap below, and neither is ever below 0, so the process adds no light. With several stars
the terms of all of them are summed. Result Halo model gives what is subtracted, $\eta$ included.

### The core

$$
C = \begin{cases}
\max(4, \tfrac{5}{3} \thinspace t) & \text{clipped star} \cr
\max(4, 2 H) & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/halo_removal.cpp`, function `find_star`.
Starbench's choice: the code gives no reason for the factors.

A star counts as found if it rises at least 5 noise widths above the sky around it. It counts as
clipped if at least 5 connected pixels, more for a broad star, lie within 2 % of its height of the
top and it is at least 50 noise widths high. Brightness is the
[luminance](../methods/colour-spaces.md#luminance) of the first three channels, or the first channel
of an image with fewer. $t$ is the distance at which fewer than half of the pixels of a ring lie on
the flat top. $H$ is the diameter of a circle with the area above half the height. The centre is the
point about which opposite pixels differ least.

### The rings

The rings begin at $1.5 \thinspace C$ and end at $R$. Each is as wide as 2 % of its inner radius,
and at least 1 pixel. A ring needs 8 measured pixels. In a ring the halo itself falls from the inner
to the outer edge. The samples $v_j$ at the distances $r_j$ are therefore moved along the trend to
the middle of the ring:

$$
z_j = v_j - B_j - T(r_j) + T(r_k)
$$

Code: `engine/src/processes/halo_removal.cpp`, function `ring_statistics`.
Source: [S1] for a profile in rings with other sources masked; moving the samples along the trend is
Starbench's choice: the code gives no reason.

From the $z_j$ come the
[median](../methods/robust-statistics.md#median-the-mean-of-the-two-middle-values) $m_k$, the
[quantile](../methods/robust-statistics.md#quantiles) $q_k$ and the scatter $s_k$, which is 1.4826
times the [median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation).
The mode $h_k$ is the half-sample mode [S2]: the shortest interval that holds half of the values is
taken, then the shortest that holds half of those, until at most three are left; $h_k$ is the mean
of the closest two. A nebula on part of the ring lifts the median, but hardly the mode. The noise
$\sigma_k$ is measured from pixel to pixel, with $\bar{v}_j$ the mean of the 3 x 3 pixels around
pixel $j$:

$$
\sigma_k = \frac{1.4826}{\sqrt{8/9}} \thinspace \mathrm{median}_j \lvert v_j - \bar{v}_j \rvert
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `ring_statistics` and `fine`.
Starbench's derivation: for independent noise, a sample less the mean of nine that include it has
$\sqrt{8/9}$ of the noise; see [Differences](../methods/robust-statistics.md#differences).

The plane $B$ is described in [Background
surfaces](../methods/background-surfaces.md#a-plane-beyond-a-halo). It is fitted from $R$ to
$1.25 \thinspace R$. Within 512 pixels of the centre every pixel is measured, beyond that only a
part of them, chosen by their position.

### The falling glow

Far from the core, the light of a star falls as a power of the distance. The process fits this curve
to the modes of the rings:

$$
W(r) = A \left(1 + \left(\frac{r}{r_0}\right)^2\right)^{-\alpha/2}
$$

$$
\min_{A, r_0, \alpha, b} \sum_k 2\left(\sqrt{1 + e_k^2} - 1\right), \qquad
e_k = \frac{W(r_k) + b - h_k}{s_k \thinspace \mu}
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `wing`, `fit_power_law` and `hybrid_model`.
Source: [S3] and [S5] for a power law far from the core, [S4] for its form; the weight $1/s_k$ is
Starbench's choice: structure under a ring does not average out over its pixels, so a ring is about
as uncertain as its scatter.

$\mu$ is the typical step from ring to ring: 1.4826 times the median of
$\lvert h_{k+1} - h_k \rvert / \max(s_k, s_{k+1})$, divided by $\sqrt{2}$, and at least $10^{-9}$ of
the largest $\lvert h_k \rvert / s_k$. A scatter below $10^{-30}$ counts as $10^{-30}$ here. If
$\mu$ is 0, there is no fit. Rings far from the curve pull less in this sum than in a sum of
squares. $\alpha$ lies between 0.3 and 8 and $r_0$ between 0.3 pixels and $4 R$.
[Least squares](../methods/least-squares.md#models-that-are-not-a-sum) says how such a fit is
solved. The constant $b$ takes up structure that is equally bright in all rings, so that it stays in
the image. With fewer than 5 rings there is no fit, and the model follows the medians.

### Rings near the star, curve farther out

$$
F_k = W(r_k) - W(R), \qquad
g_k = \min\left(g_{k-1}, S\left(\frac{y_k - 2}{5 - 2}\right)\right), \qquad g_0 = 1
$$

$$
M_k = \max\left(0, g_k m_k + (1 - g_k) F_k\right)
$$

Code: `engine/src/processes/halo_removal.cpp`, function `hybrid_model`.
Starbench's choice: near the star the halo stands far above the structure and the rings are followed
freely, so that a ring of light around the star goes too; farther out the curve leaves the
variations of a nebula in the image.

$y_k$ is the median of $m/s$ over the ring and its two neighbours on either side; with $s = 0$ the
ratio counts as infinite. The smallest $g$ so far holds for all rings farther out.

### One shape for all channels

With `channels` set to `shared`, $M_k$ is measured on the sum of all channels, and each channel gets
it times a brightness of its own:

$$
a_c = \max\left(0, \mathrm{median}_w \left\lbrace \frac{m_{c,k}}{M_k} \right\rbrace\right),
\qquad \text{weights } \frac{n_k M_k^2}{s_{c,k}^2}
$$

Code: `engine/src/processes/halo_removal.cpp`, function `build_model`.
Starbench's choice: a ring over bright structure tells less about the halo than one over plain sky.

Here $m_{c,k}$ and $s_{c,k}$ are the median and the scatter of channel $c$ in ring $k$, and
$\mathrm{median}_w$ is the [weighted median](../methods/robust-statistics.md#weighted-median).
Only rings with $M_k > 0$ count; without one, $a_c = 0$. Where $s_{c,k} = 0$ the weight is
$n_k M_k^2$. With `independent`, every channel has a fit and a model of its own.

### The cap

With `ring_cap`, the model may take no more than the darkest part of the ring stands above the
darkest part of the sky:

$$
L_k = \max\left(0, q_k + 1.2816 \thinspace \sigma_k - E\right), \qquad
E = q_B + 1.2816 \thinspace \sigma_B
$$

$$
M(r) \le \max\left(0, L_k + T(r) - T(r_k)\right)
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `build_model`, `describe_background` and
`wing_level`.
Starbench's derivation: in normally distributed noise the 10 % value lies 1.2816 standard deviations
below the mean, so $q_k + 1.2816 \thinspace \sigma_k$ is the mean of the darkest part.

$q_B$ and $\sigma_B$ are the 10 % value and the noise of the background pixels less the plane. The
second line holds at every pixel of ring $k$. In a study on made-up images, a comment in the source
says, a cap without the noise term took about one noise width too little. A ring with fewer than 20
measured pixels has no cap. In `tests/halo_removal_test.cpp`, a nebula covers three quarters of
every ring. With a **Reach** of 200, the dark quarter within 60 pixels of the star ends 3.2 noise
widths too low without the cap and 1.0 with it.

### The reach

With `reach` at 0, rings are laid out to the farthest corner of the image, and the curve $W$ is
fitted to them. The reach is the smallest distance at which the halo changes by next to nothing over
a doubling of the distance:

$$
W(R) - W(2 R) \le 0.05 \thinspace \sigma(R)
$$

Code: `engine/src/processes/halo_removal.cpp`, function `reach_profile`.
Starbench's choice: the halo has then faded well below the noise.

$\sigma(R)$ is the noise of the rings at that distance. For this fit nothing is masked but clipped
pixels, brightness takes the place of a channel, and the weight of a ring is $\sqrt{n_k}$ in place
of $1/s_k$. $R$ is searched in steps of 1 %, from the larger of 16 pixels and 4.5 core radii up to
the distance of the farthest corner divided by 1.25. If the halo still changes more there, $R$ is
that greatest value. If no curve can be fitted, or the least value is the larger one, it is the
least value.

### What is left out of the measurement

- Compact sources: found as in [Star detection](../methods/star-detection.md), each with a disc
  around it that grows with its area and its peak.
- Clipped pixels: samples in the top 2 % between the median and the highest sample of a channel
  around the star, if at least 5 lie there, and the pixels within 2 pixels of them. For a clipped
  star the highest sample of its own flat top is tried too, and the lower limit counts, so that a
  brighter star nearby does not hide it. The clipped pixels themselves are not changed within the
  reach, in any channel; the pixels around them are corrected.
- Spikes: directions from the star that are clearly brighter than the directions next to them.

### The reflection disc

A reflection between two glass surfaces throws an image of the telescope's opening around the star,
out of focus: a disc of even brightness, often with the hole of a central mirror, and beside the
star if the star is off the optical axis. With `disc` it is modelled with soft edges:

$$
P(d) = \frac{1}{2}\left(1 - \tanh\frac{d - R_o}{w}\right)
- \frac{1}{2}\left(1 - \tanh\frac{d - R_i}{w}\right)
$$

Code: `engine/src/processes/halo_removal.cpp`, type `Disc`, function `shape`.
Source: [S6] for reflections that lie off the star; the form of the edge is Starbench's choice: the
code gives no reason.

The second part is there only with a hole. The centre is searched within `disc_bound` of `disc_x`
and `disc_y`, or of the star, by looking for the radius at which the medians of the rings around it
step down most clearly. From there the halo and the disc are fitted together:

$$
\min \sum_{c,i} 2\left(\sqrt{1 + \epsilon_{c,i}^2} - 1\right), \qquad
\epsilon_{c,i} = \frac{v_{c,i} - B_{c,i} - A_c W_1(r_i) - D_c P(d_i) - b_c}{2 \thinspace \sigma_{c,i}}
$$

Code: `engine/src/processes/halo_removal.cpp`, type `DiscFit`, functions `loss` and `residual`.
Source: [S7] and [S8] for the way it is solved, see [Least
squares](../methods/least-squares.md#unknowns-that-enter-as-factors); the model is Starbench's
choice: the code gives no reason.

$i$ counts the pixels, $\sigma_{c,i}$ is the noise of the rings at the distance of the pixel,
interpolated between them, and $W_1$ is $W$ with $A = 1$. All channels share the shape; $A_c$, $D_c$
and $b_c$ belong to one channel. A hole is kept only if it makes the sum clearly smaller. The halo
$M$ itself is then measured as described above, on the image without the disc.

The disc is subtracted only if its edge stands out nearly all round, and only in the channels in
which it stands out as well and $D_c$ is above 0. For this the edge is cut into 8 sectors, of which
at least 5 must be measured. The lower quartile of their steps, each divided by its error, must
reach 5 for the channels together and 3 in the single channel; it counts for less where the steps
differ much from sector to sector. If the centre found lies at the end of the search area, or the
disc is as large as the reach allows, nothing of it is subtracted. Whenever no disc is subtracted, a
warning says so.

With `ring_cap` the disc has a cap of the same kind, in rings around its own centre.

Code: `engine/src/processes/halo_removal.cpp`, functions `sector_steps`, `seek_disc` and
`measure_disc_cap`.

### Several stars

Each star is measured on the image less the latest models of the others, the brightest first. Two to
four rounds are made, until the models hardly change. If they still change after the fourth, a
warning says that the halos may be separated only roughly. Positions that find the same star are
measured once.

With `star_shape` set to `shared`, one $\alpha$ and one $r_0$ are fitted to the rings of all stars,
or one of each for every channel if `channels` is `independent`:

$$
\min_{\alpha, r_0} \sum_{\text{stars}} \min\left(\frac{\Lambda(\alpha, r_0) - \Lambda_{\text{own}}}{N}, 4\right)
$$

Code: `engine/src/processes/halo_removal.cpp`, functions `fit_shared_shape` and `shape_loss`.
Starbench's choice: every star counts alike, however bright it is and however many rings it has, and
the limit of 4 keeps a star of another shape from pulling the others to its own.

$\Lambda$ is the sum minimised for the falling glow, taken over the $N$ rings of the star, with the
best $A$ and $b$ for the given shape. $\Lambda_{\text{own}}$ is its value for the star's own curve.
The brightness of each star then comes from its inner rings, those with $y_k$ of at least 5, by a
weighted median as above. A star keeps its own shape if the shared one fits it worse by more than 1
per ring, or if it has too few rings. Stars of one shape stay below 0.5 on the test frames and on real
frames (`engine/include/starbench/halo_findings.h`). If fewer than two stars are left, nothing is
shared, and a warning says so.

### The pixel clamp

With `pixel_clamp`, what is subtracted at a pixel is at most

$$
\max\left(0, \min\left(v, v_{5 \times 5}\right) - B\right)
$$

Code: `engine/src/processes/halo_removal.cpp`, function `run`.
Starbench's choice: no pixel is taken below the background plane.

$v_{5 \times 5}$ is the median of the finite samples among the 5 x 5 pixels around the pixel. Where
halos overlap, $B$ is the plane of the star whose model is largest there. The process says for what
share of the pixels it lowered the model.

## Edge cases, NaN and colour

- NaN and infinite samples: a pixel with such a sample in any channel is left out when the star, the
  rings and the sky are measured. The sample keeps its NaN or infinity; the other channels of the
  pixel are still corrected. A star whose centre has no value is measured all the same.
- Values outside 0 to 1: nothing is clipped or scaled. Samples can fall below 0.
- Core and clipped pixels: clipped pixels within the reach keep their bits. So does the core, unless
  the halo of another star of the list reaches into it.
- With **Halo model** as the result, the output is 0 where nothing is subtracted, and it has a value
  also where the image has NaN or infinity.
- Colour: with Shared, the channels have halos of the same shape and different brightness. Each
  channel has its own background plane, cap and clamp.
- Alpha and further channels: every channel is measured and corrected like a colour channel. The
  star is looked for on the first three channels, or on the first if there are fewer.
- Selection and mask: the measurement uses the whole image. A selection mixes the result with the
  old image by its weight.
- No star at the position: the halo is measured around the position itself, with a core of 4 pixels,
  and the process warns. This is meant for a star that was already removed from the image.
- Nothing to measure: if the reach leaves no room outside the core, fewer than 3 pixels of sky lie
  beyond it or fewer than 3 rings can be measured, the star is left as it is, with a warning. Halo
  model is then 0 for it.
- Reach across the border of the image: the rings and the sky are measured on the part inside, with
  a warning.
- Stretched image: a background between 0.2 and 1 gives a warning.
- Too much taken: with the corrected image, the process compares how many pixels lie far below the
  background inside and beyond the reach. It warns if there are more inside by over 8 % of the
  pixels. Far means more than 2 times the scatter of the background, or of the noise of the ring
  where that is larger.
- Free centre: if the halo centre found lies at the end of the search area, a warning says so.
- Refused with a message: a position outside the image, more than 16 stars, or only one of `disc_x`
  and `disc_y`.
- Flux calibration: the process keeps the scale of the samples, so the keywords of [Flux
  Calibration](flux_calibration.md) stay in the header.

### Accuracy

Structure that is even all round the star looks the same as a halo, so its mean around the star is
where the accuracy ends. `tests/halo_removal_test.cpp` measures what is left on made-up images: a
halo of amplitude 0.4 on a sky of 0.05 with noise of 0.001. The numbers are in noise widths.
**Reach** was 200 in the first four rows and 0 in the last; the other settings were the defaults,
with **Reflection disc** on in the fourth row.

| Image | What is left |
|---|---|
| smooth sky | mean error up to 0.13 |
| a slope, a wave and a filament | mean error up to 0.27; the filament keeps its light within 8 % |
| neighbouring stars and spikes | mean error up to 0.10 |
| a disc of 1 to 6 noise widths, on or off the star | root mean square error up to 0.18, at the edge of the disc 0.26; for the disc off the star 0.9 without **Reflection disc** |
| two halos 50 pixels apart | root mean square error of 0.4 to 0.9 within 40 pixels of the stars; 1.2 to 1.7 if the stars are removed one after the other |

On images of 1024 x 1024 pixels with noise of 0.001 and 0.0003, the reach found was 244 and 385
pixels, where the rule above asks for 237 and 376 with the true halo. The result does not depend on
the number of threads. The model and the corrected image add up to the original image, up to the
rounding of the subtraction. With **Reflection disc** on and no disc found, the result equals that
with the option off bit for bit, on the CPU.

## GPU

<!-- BEGIN GENERATED GPU halo_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU halo_removal -->

There is one computation, on the CPU, whichever device is chosen; see [GPU
exactness](../methods/gpu-exactness.md).

## From the command line and Python

- `starbench-cli apply halo_removal input.xisf output.xisf --x 812.4 --y 300`; see [Command
  line](../cli.md). Messages and warnings go to the error stream.
- `starbench.halo_removal(image, x=812.4, y=300)`; see [Python](../python.md). The image is changed
  in place, and each warning comes as a `UserWarning`.

In Python, `starbench.remove_halo(image, x=812.4, y=300)` does the same and returns what was
measured for each star, and `starbench.propose_halo_stars(image)` returns the stars that **Find
Stars** would propose.

## Sources

- [S1] R. Infante-Sainz, I. Trujillo and J. Roman, "The Sloan Digital Sky Survey extended point
  spread functions", Monthly Notices of the Royal Astronomical Society 491 (2020), 5317,
  arXiv:1911.01430. Used for: the profile of a star in rings with other sources masked, scaled to
  the star and subtracted.
- [S2] D. R. Bickel and R. Fruehwirth, "On a fast, robust estimator of the mode", Computational
  Statistics & Data Analysis 50 (2006), 3500, arXiv:math/0505419. Used for: the half-sample mode.
- [S3] R. Racine, "The telescope point spread function", Publications of the Astronomical Society of
  the Pacific 108 (1996), 699, doi:10.1086/133788. Used for: the power law of the glow.
- [S4] A. F. J. Moffat, "A theoretical investigation of focal stellar images in the photographic
  emulsion and application to photographic photometry", Astronomy and Astrophysics 3
  (1969), 455-461. Used for: the form of the power law.
- [S5] I. R. King, "The profile of a star image", Publications of the Astronomical Society of the
  Pacific 83 (1971), 199, doi:10.1086/129100. Used for: the power law far from the core.
- [S6] C. T. Slater, P. Harding and J. C. Mihos, "Removing Internal Reflections from Deep Imaging
  Datasets", Publications of the Astronomical Society of the Pacific 121 (2009), 1267,
  arXiv:0909.3320. Used for: a halo model scaled to each star, and reflections that lie off the
  star.
- [S7] G. H. Golub and V. Pereyra, "The differentiation of pseudo-inverses and nonlinear least
  squares problems whose variables separate", SIAM Journal on Numerical Analysis 10 (1973), 413,
  doi:10.1137/0710036. Used for: the joint fit of halo and disc.
- [S8] L. Kaufman, "A variable projection method for solving separable nonlinear least squares
  problems", BIT 15 (1975), 49, doi:10.1007/BF01932995. Used for: the derivatives of that fit.

The weights of the background plane are Tukey's biweight; their source is on the page [Background
surfaces](../methods/background-surfaces.md#sources).

## See also

- [Gradient Removal](gradient_removal.md), to be done before
- [Background surfaces](../methods/background-surfaces.md), the plane beyond a halo
- [Star detection](../methods/star-detection.md), how the neighbouring stars are found
- [Robust statistics](../methods/robust-statistics.md), medians, quantiles and scatter
- [Least squares](../methods/least-squares.md), how the curve is fitted
