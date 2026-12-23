<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star detection

Used by: [Star Selection](../processes/star_selection.md),
[Halo Removal](../processes/halo_removal.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Match Fields](../processes/field_match.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Frame Review](../procedures/frame_review.md),
[Star Alignment](../procedures/star_alignment.md),
[Channel alignment](../procedures/channel_alignment.md),
[Plate Solve](../procedures/plate_solve.md),
[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Star profiles](star-profiles.md), and through that page every part of the program that measures
stars,
[Aperture photometry](aperture-photometry.md)

Star detection finds the pixels that belong to stars and tells stars from nebulae, galaxies and
noise. Selecting stars, measuring their widths and registering frames all start with this search, so
it is described once.

## Symbols

| Symbol | Meaning |
|---|---|
| $c_0(x)$ | brightness of pixel $x$: the sample of a mono image, the luminance of a colour image |
| $c_j$ | $c_0$ after $j$ smoothings of the starlet transform |
| $t$ | parameter `faintest`: least height of a star in noise widths, 2 to 100, default 5 |
| $L$ | parameter `largest`: size of the largest star in pixels, 4 to 128, default 16 |
| $q$ | parameter `compactness` of Star Selection: 0 to 1, default 0.3; 0.3 everywhere else |
| $J$, $K$ | number of smoothings that remove stars, and that leave only the surroundings |
| $D$ | detail plane: structures of the size of stars |
| $E$ | plane of the structures just larger than stars |
| $w$ | finest starlet layer, $c_0 - c_1$ |
| $\mathrm{MAD}$ | [median absolute deviation](robust-statistics.md#median-absolute-deviation) |
| $\sigma_w$, $\sigma_D$ | noise of $w$ and of $D$ over the whole image |
| $n_k$ | noise of $w$ in brightness class $k$ |
| $n(c)$ | noise of $w$ where the surroundings have the brightness $c$ |
| $\sigma(x)$ | noise of $D$ at pixel $x$ |
| $\varepsilon$ | noise factor of the finest starlet layer |
| $\sigma_p$ | noise of one pixel of the image |
| $F$ | footprint level, in noise widths |
| $x_0$, $h$ | a peak, and its height $D(x_0)$ |
| $\sigma_0$ | $\sigma(x_0)$, the noise at the peak |
| $R$, $N$ | region of a peak, and its number of pixels |
| $v_1$, $v_2$ | variances of the pixel positions along the longest and the shortest axis |
| $A_{25}$, $A_{90}$ | numbers of pixels of the hill above 25 % and above 90 % of $h$ |
| $e$ | edge width in pixels |
| $r$ | axis ratio of the hill, 1 where it is round |
| $\hat{e}(h)$, $\hat{r}(h)$, $\hat{A}(h)$ | the values of $e$, $r$ and $A_{25}$ that stars of height $h$ have in this image |
| $s$ | standard deviation of a Gaussian star, in pixels |
| $P$, $S$, $B$ | sample at a peak, mean of its 4 edge neighbours, and sky around it |

## The way through the image

A star is a small bright spot with a steep edge. The search looks for such spots at the scale of
stars, compares them with the noise of their surroundings, and then asks of each spot whether it has
the shape that the clear stars of the same image have. The last step is what keeps the cores of
galaxies and the knots of nebulae out.

1. The image is reduced to brightness, and structures smaller or larger than stars are removed.
2. The noise is measured, separately for dark and bright surroundings.
3. Peaks above the noise are found, each with the region that belongs to it.
4. Regions that are part of something larger, or that have the wrong shape, are left out.
5. The profile of each peak is compared with those of the clear stars.
6. Diffraction spikes are given to their star.

Images of three or more channels are searched in their [luminance](colour-spaces.md#luminance),
images of one or two channels in their first channel.

## The scales of stars

The smoothings are those of the [starlet transform](starlet-transform.md#smoothing-step-by-step).
The difference of two of them keeps the structures between their two sizes:

$$
J = \max(2, \lceil \log_2 L \rceil), \qquad K = J + 2
$$

$$
D = c_1 - c_J, \qquad E = c_J - c_K, \qquad w = c_0 - c_1
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.
Source: [S1] for the smoothings; which of them are taken is Starbench's choice: $D$ is free of the
noise from pixel to pixel, which lies in the finest layer, and of the background and large objects;
$E$ holds the structures of $2^J$ to $2^K$ pixels.

With the default $L = 16$ this gives $J = 4$ and $K = 6$. A plane of differences has the mean 0 on a
smooth background, so the sky and wide gradients need no model of their own.

## Noise by brightness

Bright parts of an image are noisier than dark ones, and stretching an image changes its noise from
brightness to brightness. One number for the whole image would find stars that are not there in one
part and miss stars in another. So the noise is measured in classes of pixels with surroundings of
about the same brightness.

The pixels are sorted by $c_K$ into at most 32 classes of about equal size, each of at least 4096
pixels. The noise of class $k$ is

$$
n_k = \max\left(\frac{\sigma_w}{4}, 1.4826 \thinspace \mathrm{MAD}_{x \in k} \thinspace w(x)\right)
$$

Code: `engine/src/stars/star_detection.cpp`, functions `measure_noise` and `robust_sigma`.
Source: [S2] for the noise from the median of the finest layer; the classes are Starbench's choice:
in a linear image the noise grows with the brightness. For the lower limit of a quarter the code
gives no reason.

With the limit, a class of equal pixels, such as clipped ones, still has a noise above 0.

Between the mean brightnesses of two neighbouring classes $n(c)$ is interpolated linearly; beyond
the first and the last class it stays constant. With fewer than 8192 usable pixels, or with the same
brightness everywhere, there is one class with the noise $\sigma_w$. The noise is measured in $w$,
which holds little but noise in most pixels, and is carried over to $D$:

$$
\sigma(x) = \frac{\sigma_D}{\sigma_w} n(c_K(x)), \qquad
\sigma_D = 1.4826 \thinspace \mathrm{MAD}(D), \qquad \sigma_w = 1.4826 \thinspace \mathrm{MAD}(w)
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`, type `NoiseModel`.
Starbench's choice: the ratio of the two noises over the whole image turns the noise of $w$ into
that of $D$.

The noise of one pixel, which the [profile fit](star-profiles.md) uses for signal to noise ratios,
follows from the same plane:

$$
\sigma_p = \frac{\sigma_w}{\varepsilon}
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`;
`engine/src/multiscale/starlet.cpp`, function `starlet_noise_factor`.
Source: [S1], through [the noise of a layer](starlet-transform.md#the-noise-of-a-layer).

## Peaks and regions

Two levels are used: a high one that a star must reach at its peak, and a lower one down to which
its pixels are followed. The high level keeps noise from being taken for stars, the low one gives
each star its full extent.

$$
F = \max\left(\frac{3}{2}, \frac{t}{2}\right)
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.
Source: [S3] for the two levels; the values are Starbench's choice: the lower level covers a star
down to its fainter edge. For the limit of 1.5 noise widths the code gives no reason.

- The **footprint** holds the pixels with $D(x) > F \sigma(x)$.
- A **peak** is a footprint pixel with $D(x) > t \sigma(x)$ at which $D$ is highest among those of
  its 8 neighbours that are in the footprint. Of equal neighbours the first one counts, row by row
  from the top left.

From the highest peak down, each peak claims its **region**. Starting at the peak, the region grows
from a pixel $y$ to each of its 8 neighbours $z$ that is in the footprint, belongs to no other
region, lies within $2^K$ pixels of the peak, and does not rise by more than the noise:

$$
D(z) \le D(y) + \sigma(z)
$$

Code: `engine/src/stars/star_detection.cpp`, functions `find_peaks` and `claim_regions`.
Source: [S4] for local maxima as candidates and [S5] for flooding from the peaks; the allowed rise
of one noise width is Starbench's choice: the code gives no reason.

A rise within the noise does not end a region. A peak that already lies in the region of a higher
one gets no region of its own. Two stars with a valley between them get two regions.

## Compactness and shape

A knot in a nebula stands on a structure larger than itself. The share of the light at the scale of
stars tells the two apart:

$$
\frac{\sum_{x \in R} \max(D(x), 0)}{\sum_{x \in R} \max(D(x) + E(x), 0)} \ge q
$$

Code: `engine/src/stars/star_detection.cpp`, functions `find_star_candidates` and `claim_regions`.
Starbench's choice: most of the light of a star above its surroundings lies in the small structures,
while an extended object has much of its light in larger ones.

A higher `compactness` therefore leaves out more. At 0 every region passes this test, and the later
ones decide.

A region whose circle of the same area is wider than $L$ must also be round, or as thin as a
diffraction spike:

$$
2 \sqrt{\frac{N}{\pi}} \le L \quad \text{or} \quad
v_1 \le 1.6^2 v_2 \quad \text{or} \quad \sqrt{v_2} \le \frac{L}{8}
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`, type `Moments`,
function `axes`.
Starbench's choice: galaxies seen from the side and the bright inner parts of spirals are wide and
elongated, so they are left out.

The variances $v_1$ and $v_2$ are the eigenvalues of the covariance of the pixel positions in the
region. $\frac{1}{12}$, the variance of a position within one pixel, is added to both, so that a
single row of pixels has a width.

## The profile compared with the clear stars

The optics and the air give all stars of an image nearly the same profile. A galaxy core of the same
height has a wider edge. How wide the edge of a star is depends on the image, so it is learned from
the image itself: from spots that stand far above the noise.

**The hill** of a peak holds the pixels reached from it by the same steps as a region, but only down
to $D \ge h/4$, within $L$ pixels, and regardless of other regions. Its edge width is the difference
of two diameters, those of the circles with the areas $A_{25}$ and $A_{90}$:

$$
e = 2 \left(\sqrt{\frac{A_{25}}{\pi}} - \sqrt{\frac{A_{90}}{\pi}}\right)
$$

Code: `engine/src/stars/star_detection.cpp`, functions `measure_edge` and `edge_width`.
Starbench's choice: leaving out the top 10 % leaves out the flat top of a clipped star, so such
stars stay near the unclipped ones.

The axis ratio $r$ is the square root of the ratio of the longest to the shortest variance of the
hill, where each pixel has the weight $\min(D(x), 0.9 h) - h/4$.

**The clear stars** are the peaks that passed the tests of compactness and shape, stand at least
$8 F$ noise widths high and are not sharper than a star can be (see below). For each of them, the
median of $e$ is taken over up to 51 clear stars: itself, the next 25 lower and the next 25 higher
ones. Where a lower star would get a larger value than a higher one, it gets the smaller value. This
gives $\hat{e}(h)$, and in the same way $\hat{r}(h)$ and $\hat{A}(h)$. For a height between two
clear stars the value of the higher one holds, above the highest one its own.

Code: `engine/src/stars/star_detection.cpp`, functions `stellar_locus`, `locus_of` and `index`.
Source: [S6] for separating stars from galaxies by the place of stars among the measured profiles;
the edge width as the measure and the running median are Starbench's choice: measured in the image
itself, the values fit its seeing, its sampling and its stretch. They never fall with the height,
because the profile of a star does not get narrower as the star gets brighter.

A peak at least $4 F$ noise widths high is a star if its edge is no wider than those of the clear
stars, and if it is about as round as they are:

$$
e \le \left(1.3 + \frac{4 \sigma_0}{h}\right) \hat{e}(h)
\quad \text{and} \quad
\left(A_{90} \ge \frac{A_{25}}{4} \quad \text{or} \quad r \le 1.2 \thinspace \hat{r}(h) + \frac{3 \sigma_0}{h}\right)
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.
Source: [S4] for a test of roundness; the second moments, the comparison with the image's own stars
and the limits are Starbench's choice: 1.3 leaves room for the spread of the stars, and
$4 \sigma_0 / h$ is two noise widths of the measurement, as shown next.

The first alternative of the second condition is for stars with a flat top, clipped or compressed by
a stretch. They are not tested for roundness, because clipping merges close pairs. The axis ratio is
compared with the ratio of the clear stars, not with 1, so a frame whose stars are all drawn out by
the tracking keeps them.

For a Gaussian star of standard deviation $s$ the edge width and the error that noise $\sigma_0$
gives the diameter at a quarter of the height are

$$
e = 2 s \left(\sqrt{2 \ln 4} - \sqrt{2 \ln \tfrac{1}{0.9}}\right) = 2.41 s, \qquad
\Delta e = \frac{8 s}{\sqrt{2 \ln 4}} \frac{\sigma_0}{h} = 4.80 s \frac{\sigma_0}{h}
\approx \frac{2 \sigma_0}{h} e
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.
Starbench's derivation: from the Gaussian profile $h \exp(-\rho^2 / 2 s^2)$ at the distance $\rho$
from the centre, by solving for the diameters at 25 % and 90 % of the height and dividing the noise
by the slope at 25 %.

For a fainter peak a quarter of the height lies below the level of the footprint, in the noise, so
its edge cannot be measured. It is a star if its region is no larger than twice the area of the
clear stars:

$$
N \le 2 \hat{A}(h)
$$

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`.
Starbench's choice: the region of a star of this height lies within its part above a quarter of the
height, whose area is $\hat{A}(h)$; twice that area allows for the noise at its edge.

If an image has no clear stars, there is nothing to compare with. Then every peak that passed the
tests of compactness and shape is a star.

## Spots sharper than a star

A hot pixel or a cosmic ray hit has a sharper edge than any star. Many of them would make the edge
of the clear stars look so narrow that the real stars fail the comparison. So a spot does not count
as a clear star if its neighbours hold almost none of its light:

$$
S - B < 0.05 (P - B)
$$

Code: `engine/src/stars/star_detection.cpp`, function `sharper_than_star`.
Starbench's choice: a Gaussian of $s = 0.4$ pixels in the middle of a pixel, about one pixel wide at
half its height, gives 0.13 instead of 0.05; one of 0.3 pixels gives 0.053. In these values the
light is summed over each pixel.

$P$, $S$ and $B$ are taken from the image, not from $D$; $B$ is the median of the 16 pixels two
steps from the peak. Within 2 pixels of the border, or beside samples without a value, the test is
not made. A spot sharper than a star can still be marked as a star here. The
[profile fit](star-profiles.md#hot-pixels-and-cosmic-ray-hits) leaves it out when stars are
measured.

## Diffraction spikes

The spikes of a bright star break up into thin pieces that fail the tests above. A piece is given to
a star if

- it is thin, $\sqrt{v_2} \le L/8$, and at least twice as long as wide,
- the star is at least 10 times as high,
- their centres are no more than $2 \cdot 2^K$ pixels apart,
- the long axis of the piece passes the centre of the star within the radius of the star's region,
  $\sqrt{N/\pi}$, or within one pixel if that radius is smaller.

Such a piece belongs to the selection of the star. It is never measured as a star of its own.

Code: `engine/src/stars/star_detection.cpp`, function `find_star_candidates`, type `Moments`,
function `distance_to_axis`.
Starbench's choice: a spike points at its star.

## Which settings to take

- **Lower `faintest`** to find fainter stars. The lower it is, the more noise is taken for stars; at
  the default of 5 noise alone gives almost none (see [Accuracy](#accuracy)).
- **Raise `largest`** if the stars of the image are wider than about 16 pixels, for example at a
  long focal length or in poor seeing. A value far above the size of the stars also takes larger
  structures of nebulae into $D$.
- **Raise `compactness`** if parts of nebulae are selected as stars. It then also leaves out more of
  the largest stars.

## Edge cases

- NaN and infinite samples take no part in the smoothing (see
  [samples without a value](convolution-and-boundaries.md#samples-without-a-value)), the noise or
  the regions, and are never part of a star.
- In an image without noise $\sigma(x)$ is 0. Every positive $D(x)$ then counts as infinitely far
  above the noise.
- An image with all samples equal has no stars.
- Beyond the border the image continues as its mirror image, as everywhere in the starlet transform.
- Two stars without a valley between them are one region and count as one star.
- Small faint galaxies, knots of nebulae and the bright centres of galaxies can still count as stars
  if their profile is that of a star.

## Accuracy

The search runs on the CPU. `tests/star_selection_test.cpp` checks on synthetic images with the
default settings:

- 256 Gaussian stars of FWHM 2.5, 3 and 4 pixels: every star whose peak is at least 5 noise widths
  high is found.
- 4 images of 1024 × 1024 pixels with noise only: fewer than one false star per million pixels.
- A field with a galaxy, linear and stretched: at least 95 % of the stars from 8 to 1000 noise
  widths are found, and nothing within 12 pixels of the core of the galaxy.

`tests/star_measurement_test.cpp` checks that a field whose stars are all drawn out by a factor of
1.4, 1.7 or 2 gives at least 80 % as many stars as the same field with round ones, and that the
positions and the light of the measured stars are the same for any number of threads.

## Sources

- [S1] J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution Support Applied to Image Filtering
  and Restoration", Graphical Models and Image Processing 57 (1995), 420-431. Used for: the
  smoothings and the noise of a layer.
- [S2] D. L. Donoho and I. M. Johnstone, "Ideal spatial adaptation by wavelet shrinkage", Biometrika
  81 (1994), 425-455. Used for: the noise from the median of the finest layer.
- [S3] J. Canny, "A Computational Approach to Edge Detection", IEEE Transactions on Pattern Analysis
  and Machine Intelligence 8 (1986), 679-698. Used for: the two levels of the threshold.
- [S4] P. B. Stetson, "DAOPHOT: A Computer Program for Crowded-Field Stellar Photometry",
  Publications of the Astronomical Society of the Pacific 99 (1987), 191-222. Used for: local maxima
  as candidates, and the test of roundness.
- [S5] L. Vincent and P. Soille, "Watersheds in Digital Spaces: An Efficient Algorithm Based on
  Immersion Simulations", IEEE Transactions on Pattern Analysis and Machine Intelligence 13 (1991),
  583-598. Used for: growing the regions from the peaks.
- [S6] S. J. Maddox, G. Efstathiou, W. J. Sutherland and J. Loveday, "The APM Galaxy Survey - I. APM
  Measurements and Star-Galaxy Separation", Monthly Notices of the Royal Astronomical Society 243
  (1990), 692-712. Used for: separating stars from galaxies by the place of the stars among the
  measured profiles.
