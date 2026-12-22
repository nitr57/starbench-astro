<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Curves

`curves` · Menu: Tone · Linear data: no · GPU: bit-equal, fast variant

Curves changes brightness, contrast and colour with curves you draw through points. Each of twelve
targets has a curve of its own: the channels, the brightness of a pixel, or one property of its
colour. One Apply applies them all, and a range of tones or a painted mask can limit them.

## When to use it

- The stretch is done and the image still looks flat. A slight S-shaped curve of RGB raises the
  contrast.
- The brightness should change but the colours should not. Use the curve of the luminance or of L\*.
- The colours are too pale, or one hue is off. Use a curve from the group Colour.
- The shadows have a colour cast and the highlights do not. Bend the curve of one channel at its
  dark end, or limit a curve of a\* or b\* to the shadows with **Range**.
- Only the bright or the dark parts should change. Set limits in **Range**, or paint a mask with
  **Mask Brush**.
- The image is still linear. Stretch it first, for example with
  [Histogram Stretch](midtone_stretch.md). The targets of CIE L\*a\*b\* and HSV take the samples as
  those of a stretched image.
- The core of a galaxy is a pale blob. A curve treats equal samples alike wherever they lie;
  [Dynamic Range Compression](dynamic_range_compression.md) compares each pixel with its
  surroundings.

## In the program

The curve lies in a plot over the histogram of the image.

- Click to add a point and drag to move it. Double-click, Delete or Backspace removes it. At least 2
  points stay, and at most 16 are possible. Escape during a drag puts the point back.
- With the keyboard, Ctrl+Left and Ctrl+Right, Home and End choose a point, the arrow keys move it
  by 0.01, with Shift by 0.0001, and Insert adds one. The fields **x** and **y** take numbers.
- **Examples** offers curves to start from. **Reset Curve** makes this curve straight again,
  **Reset All Curves** all twelve; the curve shape stays.
- **Pointer** marks the pixel under the pointer in the image window on the curve. **Log** counts the
  histogram on a logarithmic scale.

The buttons below the plot choose the target you edit: under **Channels** RGB, R, G and B, under
**Brightness** Luminance and L\*, under **Colour** a\*, b\*, c\*, c\*%, H and S. A changed curve has
a line under its button and is drawn pale behind the one you edit. The histogram shows the quantity
of the target as the curves before it leave the image. A strip of colours along the axes helps to
read the hue, a\* and b\*.

On an image without the channels a target needs, its button is switched off. Its curve is kept but
not applied, and the window says so.

**Curve shape** joins the points of all twelve curves in the same way.

The section **Range** starts folded. Two small handles below the plot set the lower and the upper
limit, and dragging them with Shift sets the softness. The plot is dimmed where the curves act less.
**Show Range** tints what the curves leave as it is; meanwhile the preview shows the range and not
the result. **Reset Range** opens the limits and clears the inversion, the inward softness and the
blur. It keeps the softness, the choice in **Limit by** and the brush strokes. **Show Range** can be
used while the range limits something, strokes are painted or the brush is on, **Reset Range** while
there is a limit, a blur or an inward softness.

**Mask Brush** paints on the mask in the preview:

- **+ Add** includes parts of the image, **− Remove** protects them, and **Eraser** brings back the
  automatic mask. With the full range every pixel is included at the start.
- The fields **Size** (in pixels of the image), **Hardness**, **Opacity** and **Flow** set the
  brush. The keys [ and ] (Ö and # on a German keyboard) change the size, with Shift the hardness.
  Alt+drag, with the left or the right button, changes the size sideways and the hardness up and
  down. Ctrl+Alt+drag does the same. Escape during the drag puts both back.
- ↶ (undo), ↷ (redo) and **Clear** act on the strokes only. Escape cancels a stroke; without one it
  switches the brush off.
- Turning the brush on also turns on **Show Range**. Turn that off to see the effect of the curves.
- The strokes belong to this image. A process icon does not store them.

With a blur or with strokes the preview is computed on the image in full resolution, so that both
keep their size in pixels.

## Parameters

<!-- BEGIN GENERATED PARAMETERS curves -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| RGB, every channel alike | `points` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of RGB: every colour channel passes through it alike (the one channel of a grey image); a contrast curve also makes colours stronger. A point above the straight line brightens, one below it darkens. With Acts on naming another target, the curve of that target. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Red channel | `points_red` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the red channel alone; green and blue stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Green channel | `points_green` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the green channel alone; red and blue stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Blue channel | `points_blue` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the blue channel alone; red and green stay as they are. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Luminance, keep colour | `points_luminance` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the luminance of each pixel; its channels are scaled together, so hue and saturation stay where no channel would go above white. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Lightness (CIE L\*), keep colour | `points_lightness` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE lightness L\* of each pixel (L\* / 100 on both axes), brightness on a scale even to the eye; its colour, a\* and b\*, stays where no channel would leave 0 to 1. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| a\* (CIE), green to red | `points_lab_a` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE a\* of each pixel, from green (left) to red (right), as 0.5 + a\* / 256 on both axes with grey at 0.5: lifting the middle warms greys towards red, lowering it turns them green. Lightness and b\* stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| b\* (CIE), blue to yellow | `points_lab_b` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the CIE b\* of each pixel, from blue (left) to yellow (right), as 0.5 + b\* / 256 on both axes with grey at 0.5: lifting the middle turns greys yellow, lowering it blue. Lightness and a\* stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Chroma (CIE C\*), keep lightness | `points_chroma` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of how colourful each pixel looks, its CIE chroma C\* (C\* / 200 on both axes, 0 for grey), applied after a\* and b\*: above the straight line colours become stronger. Lightness and hue stay; a colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Relative chroma (CIE), keep lightness and hue | `points_relative_chroma` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of how much of its possible colour each pixel has: its CIE chroma as a share of the most a colour of its lightness and hue can have within 0 to 1 (0 grey, 1 the purest such colour), applied after Chroma. Unlike Saturation it keeps the CIE hue as well as the lightness and cannot take a colour out of range; unlike Chroma it measures every colour against its own limit, so that a boost brings pale colours of every hue and lightness evenly towards their purest. Take Chroma for an even change of colour strength, this to fill colours up to their limit, Saturation for the HSV saturation of other programs. Near black little colour fits, so dark pixels count as fairly colourful here too, less than for Saturation. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Hue (HSV), keep lightness | `points_hue` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the hue of HSV (H / 360 on both axes: 0 and 1 red, 1/3 green, 2/3 blue): a point above the straight line turns that hue towards the next round the circle. Saturation stays and the pixel keeps its CIE lightness; greys stay. Keep both ends of the curve at the same height, or hues next to red jump. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Saturation (HSV), keep lightness | `points_saturation` | | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from 0 to 1 | `0,0; 1,1` | The curve of the saturation of HSV, how far a pixel is from grey relative to its brightest channel (0 grey, 1 a colour with a channel at 0), applied after Hue; hue stays and the pixel keeps its CIE lightness. Dark pixels count as saturated with little colour, so that it also strengthens colour noise in dark parts. A colour image only. From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from point to point; the straight line from 0,0 to 1,1 changes nothing. |
| Curve shape | `interpolation` | | one of `monotone`, `akima`, `spline`, `linear` | `akima` | How the curves run between their points, one shape for all: Akima (the default), bending smoothly through every point and going slightly beyond the points next to a peak or a valley; monotone, never beyond them; a cubic spline, the smoothest, which swings furthest beyond them; or straight lines from point to point. Settings stored without a curve shape keep Monotone.<br>`monotone` (Monotone): Never goes beyond the points: between two points the curve only rises, only falls or stays level. At a point higher or lower than both its neighbours it turns sharply.<br>`akima` (Akima): The default: bends smoothly through every point (Akima's interpolation) and may go a little above a peak or below a valley next to it; it never goes below 0 or above 1.<br>`spline` (Cubic spline): The smoothest curve through the points (the natural cubic spline): it bends without any kink and swings furthest beyond the points, most where they lie close together; it never goes below 0 or above 1.<br>`linear` (Linear): Straight lines from point to point, with a corner at each point. |
| Acts on | `acts_on` | | one of `each_channel`, `red`, `green`, `blue`, `luminance`, `lightness`, `lab_a`, `lab_b`, `chroma`, `hue`, `saturation`, `relative_chroma` | `each_channel` | The target whose curve points gives: RGB unless given. Every target has a list of its own (points for RGB, points_red to points_saturation for the others), and one step applies all that are not the straight line. Settings written before the targets had lists of their own name one curve this way, such as Acts on Chroma with points; with another target than RGB named here, RGB keeps the straight line and that target's own list must stay the straight line.<br>`each_channel` (RGB): points is the curve of RGB: every channel passes through it alike.<br>`red` (Red): points is the curve of the red channel; points_red stays straight.<br>`green` (Green): points is the curve of the green channel; points_green stays straight.<br>`blue` (Blue): points is the curve of the blue channel; points_blue stays straight.<br>`luminance` (Luminance, keep colour): points is the curve of the luminance; points_luminance stays straight.<br>`lightness` (Lightness, keep colour): points is the curve of the CIE lightness L\*; points_lightness stays straight.<br>`lab_a` (a\*, green to red): points is the curve of the CIE a\*; points_lab_a stays straight.<br>`lab_b` (b\*, blue to yellow): points is the curve of the CIE b\*; points_lab_b stays straight.<br>`chroma` (Chroma, keep lightness): points is the curve of the CIE chroma; points_chroma stays straight.<br>`hue` (Hue, keep lightness): points is the curve of the hue of HSV; points_hue stays straight.<br>`saturation` (Saturation, keep lightness): points is the curve of the saturation of HSV; points_saturation stays straight.<br>`relative_chroma` (Relative chroma, keep lightness and hue): points is the curve of the relative chroma; points_relative_chroma stays straight. |
| Lower limit | `range_lower` | Range | real number from 0 to 1 | `0` | Lower end of the tonal range on the horizontal axis. Raise it to protect the shadows. |
| Upper limit | `range_upper` | Range | real number from 0 to 1 | `1` | Upper end of the tonal range. Lower it to protect bright areas such as star cores. |
| Softness | `range_softness` | Range | real number from 0 to 0.5 | `0.1` | Width of the tonal transition at each limit. 0 gives a hard edge. |
| Inward softness | `range_inward` | Range | `true` or `false` | `false` | Fade inside the limits instead of extending the range. Each transition covers at most half the range. |
| Gaussian blur | `range_blur` | Range | real number from 0 to 50 px | `0` px | Smooth the range mask in the image before brush edits. Gaussian radius in pixels, 0 to switch off or at least 0.3. |
| Limit by | `range_source` | Range | one of `luminance`, `lightness`, `red`, `green`, `blue`, `maximum`, `minimum`, `saturation` | `luminance` | The value of each pixel that the limits apply to, measured before the curves, one value for the whole pixel: the luminance by default, which for a grey pixel is its value on the curve's horizontal axis. It need not be what a curve acts on: a curve of Hue or Saturation limited by the lightness changes the colours of the bright or the dark parts alone. The same choices as Range Selection's Select by, measured on the samples as they are. A grey image has one value per pixel, which every choice takes, except Saturation (0 for grey).<br>`luminance` (Luminance): The brightness of the pixel: red, green and blue weighted as the eye sees them.<br>`lightness` (Lightness): The CIE lightness L\* of the pixel, from 0 for black to 1 for white: brightness on a scale even to the eye.<br>`red` (Red): The red channel.<br>`green` (Green): The green channel.<br>`blue` (Blue): The blue channel.<br>`maximum` (Brightest channel): The largest of red, green and blue: a saturated colour counts as bright as its strongest channel.<br>`minimum` (Darkest channel): The smallest of red, green and blue.<br>`saturation` (Saturation): How coloured the pixel is: 0 for grey, 1 for a pure colour ((largest - smallest) / largest of red, green and blue). |
| Invert Range | `range_invert` | Range | `true` or `false` | `false` | Reverses the range mask after blurring and before brush edits. |
| Mask brush | `mask_strokes` | Range | text of at most 4194304 bytes that the program fills in; the window has no field for it | empty | Local corrections painted on the automatic mask in image coordinates. |

<!-- END GENERATED PARAMETERS curves -->

Three things the table does not say:

- **`acts_on`** has no control in the window, which always holds it at `each_channel`. In commands
  and scripts, use the list of the target instead. If `acts_on` names another target than RGB, that
  target's own list must be the straight line; otherwise the process refuses to run.
- **`range_lower`** must not be above `range_upper`, or the process refuses to run.
- **`interpolation`**: settings stored without it get `monotone`; commands and scripts that leave it
  out get `akima`. Take `monotone` when a part of the curve must stay level or must not turn back.

### Which target to take

| You want to change | Take | Because |
|---|---|---|
| contrast, and colours may grow stronger with it | RGB | each channel goes through the curve by itself, so the ratios between them change |
| brightness, with the ratios of the channels kept | Luminance | it multiplies the channels by one factor |
| brightness as the eye sees it, with a\* and b\* kept | L\* | its axis is even to the eye |
| the cast of the shadows or highlights | R, G or B | one channel changes, the others keep their bits |
| the balance of green and red, or of blue and yellow | a\* or b\* | lightness and the other axis stay |
| the strength of all colours on one scale | c\* | equal chroma is treated equally, whatever the hue |
| pale colours of every hue, each up to its limit | c\*% | each colour is measured against the most its lightness and hue allow |
| one hue into another | H | lightness and saturation stay |
| saturation as HSV measures it | S | lightness and the hue of HSV stay |

S and c\*% rate dark pixels with a little colour noise as fairly colourful, S more than c\*%, so a
boost strengthens that noise too; a lower limit in **Range** protects the dark parts.

## Method

1. Every curve that is not the straight line from 0,0 to 1,1 is applied, in this order: red, green
   and blue, RGB, luminance, L\*, a\*, b\*, chroma, relative chroma, hue, saturation. Each one works
   on what the one before has left, rounded to a 32-bit float. On the CPU, one step with several
   curves therefore gives bit for bit what the single curves give one after another in this order.

   Code: `engine/src/processes/curves.cpp`, functions `stages_of` and `stage_pixel`.

2. A curve takes one number per sample or per pixel, such as the luminance or the hue, and gives the
   new one. The pixel is then built anew with it, and what the target promises to keep is kept.

   Code: `engine/src/processes/curves.cpp`, function `pixel_function`.

3. Where a new colour of a pixel does not fit the range from 0 to 1, it is made paler, or its change
   is made smaller, just as far as needed. The brightness the curve asks for stays.

   Code: `engine/src/processes/curves.cpp`, functions `colour_pixel` and `encoded_within`.

4. If a range is set or a mask painted, each pixel of the result is mixed with the same pixel before
   the step. The range is measured on the image before the first curve, so a curve of the saturation
   can be limited by the lightness.

   Code: `engine/src/process/tone_range.cpp`, function `apply_tone_range`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $f$ | the curve of a target |
| $v$ | the number that enters the curve, on the horizontal axis |
| $x_i$, $y_i$ | point $i$ of the curve, from the list of the target (`points`, `points_red` and so on) |
| $n$ | number of points; $i$ counts from 1 to $n$ |
| $h_i$ | width of piece $i$, which lies between the points $i$ and $i + 1$ |
| $s_i$ | slope of the straight line between the points $i$ and $i + 1$ |
| $t_i$ | slope of the curve at point $i$; `interpolation` decides how it is found |
| $a_i$, $b_i$, $c_i$ | coefficients of piece $i$ |
| $d$ | distance of $v$ from the point at its left |
| $p_i$, $w_i$ | helper values for the slopes: slope of a parabola, share of a neighbour |
| $R$, $G$, $B$ | samples of a pixel before this curve |
| $R'$, $G'$, $B'$ | the same after decoding from sRGB |
| $R_1$, $G_1$, $B_1$ | samples with the new hue or saturation, before the lightness is put back |
| $X$, $Y$, $Z$ | CIE XYZ of the pixel, with white at 1 |
| $g$ | the function of CIE L\*a\*b\* with the cube root, called $f$ on the page [Colour spaces](../methods/colour-spaces.md) |
| $L^*$, $a^*$, $b^*$, $C^*$ | lightness, colour axes and chroma of CIE |
| $C^*_{\max}$ | largest chroma that a colour of this lightness and hue can have |
| $k$, $\kappa$ | factor of the colour that the curve asks for, and the one that is applied |
| $l$, $u$ | ends of the range for the decoded samples |
| $H$, $S_V$, $V$ | hue, saturation and value of HSV |
| $m$ | factor that gives a pixel its lightness back |
| $W$, $o$, $e$, $q$ | weight of a pixel in the mask, **Opacity** of the brush, coverage of the stroke, the value it paints |

The index "new" marks a value after the curve.

### The curve between its points

Between two neighbouring points the curve is a polynomial of third degree. It is fixed by the two
points and by the slope the curve has at each of them:

$$
h_i = x_{i+1} - x_i, \qquad s_i = \frac{y_{i+1} - y_i}{h_i}, \qquad d = v - x_i, \qquad
f(v) = ((a_i d + b_i) d + c_i) d + y_i
$$

$$
a_i = \frac{t_i + t_{i+1} - 2 s_i}{h_i^2}, \qquad
b_i = \frac{3 s_i - 2 t_i - t_{i+1}}{h_i}, \qquad c_i = t_i
$$

Code: `engine/src/processes/curves.cpp`, type `ToneCurve`, function `within`.
Source: [S1].

At $d = 0$ this gives $y_i$ with the slope $t_i$, and at $d = h_i$ it gives $y_{i+1}$ with the slope
$t_{i+1}$, so neighbouring pieces meet without a corner. With **Linear** the pieces have
$a_i = b_i = 0$ and $c_i = s_i$ instead. Two points give the straight line with every curve shape.

The values are limited: **Monotone** and **Linear** stay between the two points of a piece,
**Akima** and **Cubic spline** between 0 and 1, where a swing beyond is cut off.

### The curve outside its points

$$
f(v) = \begin{cases}
v + f(0) & v < 0 \cr
y_1 & 0 \le v \le x_1 \cr
y_n & x_n \le v \le 1 \cr
v + f(1) - 1 & v > 1
\end{cases}
$$

Code: `engine/src/processes/curves.cpp`, type `ToneCurve`, function `within`.
Starbench's choice: samples outside 0 to 1 keep their distance from the range, and the straight line
from 0,0 to 1,1 leaves every finite sample as it is.

So the curve is level before the first and after the last point. If the first point lies at 0.1, all
values from 0 to 0.1 become the same.

### The slopes at the points

The four curve shapes differ in the slopes $t_i$.

**Monotone** keeps each slope so small that the curve cannot overshoot. Where the points turn round,
at a peak or a valley, the slope is 0. For the inner points:

$$
p_i = \frac{s_{i-1} h_i + s_i h_{i-1}}{h_{i-1} + h_i}, \qquad
t_i = (\operatorname{sign} s_{i-1} + \operatorname{sign} s_i)
\min\left(\lvert s_{i-1} \rvert, \lvert s_i \rvert, \frac{\lvert p_i \rvert}{2}\right)
$$

Code: `engine/src/processes/curves.cpp`, type `ToneCurve`.
Source: [S1].

$p_i$ is the slope at point $i$ of the parabola through it and its two neighbours. For the first
point the parabola goes through the first three points; the last point is treated as its mirror
image:

$$
p_1 = s_1\left(1 + \frac{h_1}{h_1 + h_2}\right) - s_2 \frac{h_1}{h_1 + h_2}, \qquad
t_1 = \begin{cases}
0 & p_1 s_1 \le 0 \cr
2 s_1 & \lvert p_1 \rvert > 2 \lvert s_1 \rvert \cr
p_1 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/processes/curves.cpp`, function `end_slope`.
Source: [S1].

Every slope has the sign of the lines beside it and at most twice their size. That is enough for a
piece to rise or fall throughout [S2].

**Akima** takes a mean of the two lines beside the point. The side on which the slopes change less
counts more:

$$
w_i = \frac{\lvert s_{i-1} - s_{i-2} \rvert}
{\lvert s_{i+1} - s_i \rvert + \lvert s_{i-1} - s_{i-2} \rvert}, \qquad
t_i = s_{i-1} + w_i (s_i - s_{i-1})
$$

$$
s_0 = 2 s_1 - s_2, \qquad s_{-1} = 2 s_0 - s_1, \qquad
s_n = 2 s_{n-1} - s_{n-2}, \qquad s_{n+1} = 2 s_n - s_{n-1}
$$

Code: `engine/src/processes/curves.cpp`, function `akima_slopes`.
Source: [S3].

The second line supplies the slopes that are missing beyond the two ends: they continue the
difference of the last two. If both differences in $w_i$ are 0, $w_i$ is $1/2$.

**Cubic spline** asks for more: the second derivative, too, has to be the same on both sides of
every inner point, and it is 0 at the two ends. This links all slopes with one another:

$$
2 t_1 + t_2 = 3 s_1, \qquad t_{n-1} + 2 t_n = 3 s_{n-1}
$$

$$
h_i t_{i-1} + 2 (h_{i-1} + h_i) t_i + h_{i-1} t_{i+1} = 3 (h_i s_{i-1} + h_{i-1} s_i)
$$

Code: `engine/src/processes/curves.cpp`, function `natural_slopes`.
Source: [S4] and [S5].

The last line follows when the second derivative at the end of piece $i - 1$, which is
$6 a_{i-1} h_{i-1} + 2 b_{i-1}$, is set equal to the one at the start of piece $i$, which is
$2 b_i$. As all slopes are linked, moving one point changes the whole curve. With the other shapes
only the pieces near the point change.

### What enters the curve

| Target | List | Number $v$ | What stays |
|---|---|---|---|
| RGB | `points` | each sample | |
| R, G, B | `points_red`, `points_green`, `points_blue` | the sample of this channel | the other channels |
| Luminance | `points_luminance` | $0.2126 R + 0.7152 G + 0.0722 B$ | the ratios of the channels |
| L\* | `points_lightness` | $L^*/100$ | $a^*$ and $b^*$ |
| a\* | `points_lab_a` | $0.5 + a^*/256$ | $L^*$ and $b^*$ |
| b\* | `points_lab_b` | $0.5 + b^*/256$ | $L^*$ and $a^*$ |
| c\* | `points_chroma` | $C^*/200$ | $L^*$ and the hue angle of CIE |
| c\*% | `points_relative_chroma` | $C^*/C^*_{\max}$ | $L^*$ and the hue angle of CIE |
| H | `points_hue` | $H$: red 0, green 1/3, blue 2/3, red again 1 | $L^*$ and $S_V$ |
| S | `points_saturation` | $S_V$ | $L^*$ and $H$ |

Code: `engine/src/processes/curves.cpp`, function `pixel_function`.
Source: [S11] for the weights of the luminance, [S6] and [S12] for the quantities of CIE, [S7] for
$H$ and $S_V$; the scales of the axes are Starbench's choice: the sections below say what the code
gives as the reason.

Where a colour does not fit, less of it stays; see [Colours that do not
fit](#colours-that-do-not-fit). The page [Colour spaces](../methods/colour-spaces.md) defines these
quantities. $L^*$, $a^*$, $b^*$, $C^*$, $H$ and $S_V$ stand on the axes as
[Channels](../procedures/channels.md) writes them into images. For RGB and the single channels the
new sample is $f(v)$. The curve of the luminance multiplies the three channels by one factor and
moves a pixel towards grey where a channel would pass white; both steps are on the page
[Colour-preserving stretch](../methods/colour-preserving-stretch.md). The other targets follow here.

### Lightness

$$
L^*_{\text{new}} = 100 \thinspace f\left(\frac{L^*}{100}\right), \qquad
g(Y_{\text{new}}) = \frac{L^*_{\text{new}} + 16}{116}
$$

$$
g(X_{\text{new}}) = g(Y_{\text{new}}) + \kappa \thinspace (g(X) - g(Y)), \qquad
g(Z_{\text{new}}) = g(Y_{\text{new}}) + \kappa \thinspace (g(Z) - g(Y))
$$

Code: `engine/src/processes/curves.cpp`, function `lightness_pixel`, type `ScaledColour`.
Source: [S6] for $L^*$, $a^*$ and $b^*$; the scale $L^*/100$ of the axis is Starbench's choice: the
code gives no reason.

The differences $g(X) - g(Y)$ and $g(Z) - g(Y)$ carry $a^*/500$ and $-b^*/200$. With $\kappa = 1$
both axes therefore stay as they are. $\kappa$ is smaller only where the colour does not fit.

### Chroma and relative chroma

The curve gives the new chroma. For c\* the axis is the same for every colour, for c\*% it ends at
the strongest colour that is possible:

$$
C^*_{\text{new}} = 200 \thinspace f\left(\frac{C^*}{200}\right) \qquad \text{or} \qquad
C^*_{\text{new}} = C^*_{\max} \thinspace f\left(\frac{C^*}{C^*_{\max}}\right), \qquad
k = \frac{C^*_{\text{new}}}{C^*}
$$

Code: `engine/src/processes/curves.cpp`, functions `chroma_pixel` and `relative_chroma_pixel`.
Source: [S6] for the chroma; the two scales are Starbench's choice: 200 is the scale of the chroma
in [Channels](../procedures/channels.md), and every colour of sRGB lies on the axis, since they
reach about 134; the share measures every colour against its own limit.

$a^*$ and $b^*$ are both multiplied by $k$. That is the second line of formulas under Lightness with
$Y_{\text{new}} = Y$ and $\kappa = k$. The angle between the two axes stays, and so does the
lightness.

$C^*_{\max}$ is where a walk away from grey, with $L^*$ and the hue angle fixed, first takes a
decoded channel out of 0 to 1 (`largest_chroma` in the same file). For bright yellows, with $L^*$
above about 90, the line can leave the range by up to 3 % and come back; a pixel within the range
beyond that first exit counts as $v = 1$. A pixel outside the range has a share above 1, where the
curve continues with slope 1.

### The axes a\* and b\*

$$
a^*_{\text{new}} = 256 \left(f\left(0.5 + \frac{a^*}{256}\right) - 0.5\right)
$$

Code: `engine/src/processes/curves.cpp`, function `opponent_pixel`.
Source: [S6] for $a^*$ and $b^*$; the scale is Starbench's choice: it is that of the components in
[Channels](../procedures/channels.md) and puts grey at exactly 0.5.

The same holds for $b^*$. A curve through the point 0.5, 0.5 keeps greys grey, and one that moves
the middle tints them. The colours of sRGB lie between about 0.08 and 0.89 on these axes.

### Colours that do not fit

A new colour can need a decoded channel below 0 or above 1. The curves of L\*, chroma and relative
chroma then lower the chroma, and nothing else, until the colour fits. The range is

$$
l = \min(0, R', G', B'), \qquad u = \max(1, R', G', B')
$$

Code: `engine/src/processes/curves.cpp`, functions `chroma_pixel`, `relative_chroma_pixel` and
`opponent_pixel`.
Starbench's choice: the range takes in the samples of the pixel itself, so that the pixel as it was
always fits.

For the curve of L\* the range also includes $Y_{\text{new}}$, so that the grey of the new lightness
always fits. The factor $\kappa$ is the wanted one ($k$, or 1 for L\*) if the decoded samples then
lie from $l$ to $u$. If not, it is moved from the wanted factor just so far that they do:

- towards 1, which is the pixel as it was, if $k$ is above 1;
- towards 0, which is grey, otherwise.

The page Colour spaces says why Curves does not move the colour straight towards grey in linear
light: [The same task with the hue angle
kept](../methods/colour-spaces.md#the-same-task-with-the-hue-angle-kept).

A curve of a\* or b\* lowers only the change on its own axis, towards the pixel as it was. The other
axis and the lightness stay.

### Hue and saturation

$$
H_{\text{new}} = f(H) \bmod 1 \qquad \text{or} \qquad S_{V,\text{new}} = f(S_V)
$$

Code: `engine/src/processes/curves.cpp`, function `hsv_pixel`.
Source: [S7] for HSV; [S8] and [S9] for curves of hue and saturation with the lightness kept, see
also [S10].

A colour with another hue or saturation but the same $V$ has another lightness. So the pixel with
the new hue or saturation, here $R_1$, $G_1$, $B_1$, gets its old lightness back. One factor $m$ for
all three channels does this:

$$
Y(m R_1, m G_1, m B_1) = Y(R, G, B)
$$

Code: `engine/src/processes/curves.cpp`, functions `with_lightness_of` and `with_luminance`.
Starbench's choice: one factor keeps the hue and saturation the curve has given, so the histogram
afterwards shows them.

$Y$ is the luminance of the decoded samples. It grows with $m$, so there is exactly one solution. If
the brightest channel would then exceed the largest of 1, $R$, $G$ and $B$, the pixel takes $a^*$
and $b^*$ of the new colour with its own $L^*$, and its chroma is lowered as in the section before.

The axis of the hue is a circle, but the curve is not closed. If its two ends lie at different
heights, other than 0 and 1, hues on either side of red move apart, which shows as a jump. Keep both
ends on the straight line or at the same height.

### Range and mask

The page [Mixing and tone range](../methods/mixing-and-tone-range.md) has the formulas: the [value
of a pixel](../methods/mixing-and-tone-range.md#the-value-of-a-pixel) (`range_source`), its
[weight](../methods/mixing-and-tone-range.md#the-weight-of-a-value) (`range_lower`, `range_upper`,
`range_softness`), the [transitions inside the
limits](../methods/mixing-and-tone-range.md#transitions-inside-the-limits) (`range_inward`), [blur
and inversion](../methods/mixing-and-tone-range.md#blur-invert-and-brush) (`range_blur`,
`range_invert`) and the [mix](../methods/mixing-and-tone-range.md#mixing-by-a-weight) with the image
before the step.

Brush strokes (`mask_strokes`) change the weight $W$ last, one stroke after the other:

$$
W_{\text{new}} = W + (q - W) \thinspace o \thinspace e, \qquad
q = \begin{cases}
1 & \text{Add} \cr
0 & \text{Remove} \cr
\text{the weight before all strokes} & \text{Eraser}
\end{cases}
$$

Code: `engine/src/document/brush.cpp`, function `paint_mask_strokes`;
`engine/src/document/mixing.h`, function `mix`.
Starbench's choice: the eraser moves back towards the current automatic weight, also after the
settings of the range have changed.

The coverage $e$ is that of the brush among the [painting tools](../user/selections-and-tools.md):
with full flow it is 1 in the middle and falls to 0 at the edge as the hardness says; a lower flow
makes it smaller.

A selection or the mask of a layer mixes the result once more, so the weights multiply.

## Edge cases, NaN and colour

- **NaN** stays NaN. In the curves of RGB, of the channels, of the luminance and of L\* an infinite
  sample stays infinite too, and the finite samples of such a pixel go through the curve alone, for
  L\* each as a grey. The curves of a\*, b\*, chroma, relative chroma, hue and saturation leave the
  whole pixel as it is.
- **Values outside 0 to 1** go through the curve as shown above. The curves of hue and saturation
  leave a pixel with a sample below 0 as it is. An image kept in data numbers (more than half of the
  samples of a channel above 1) is refused with a message. As an adjustment layer the process takes
  what lies below it as it is.
- **Black and grey**: a pixel whose luminance is not above 0 has no ratios to keep; the curve of the
  luminance adds the same amount to all its channels. Greys stay as they are in the curves of
  chroma, relative chroma, hue and saturation. The curve of the relative chroma also leaves pixels
  alone whose luminance $Y$ is not between 0 and 1.
- **Images of one, two or more than three channels**: RGB, luminance and L\* act on every channel by
  itself. R, G and B act on their channel if there are three or more. With fewer, they act on every
  channel in commands and scripts, while the window keeps their curves without applying them. The
  six targets under Colour refuse an image of other than three channels; the window keeps their
  curves without applying them.
- **Range**: from 0 to 1, without inversion, without an inward softness above 0 and without strokes,
  nothing is mixed, also not for pixels without a value.
- **Selection and mask**: a selection mixes the new sample with the old one by its weight, and a
  pixel outside it keeps its bits.

## GPU

<!-- BEGIN GENERATED GPU curves -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 0.0001 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU curves -->
The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes the CPU and when
the GPU device. Curves uses its fast variant for exact previews while a GPU device is chosen, and
on the command line and in Python when it is asked for. Apply, adjustment layers and the MCP server
use the reference path.

The curves of RGB, of the channels and of the luminance run on the device. A step with any curve of
L\*, a\*, b\*, chroma, relative chroma, hue or saturation runs on the CPU as a whole. The fast
variant takes only a step with one curve that acts on every channel alike and is not too steep, and
leaves the rest to the reference path. `tests/exact_gpu_processes_test.cpp` and
`tests/fast_gpu_processes_test.cpp` check the two bounds.

## From the command line and Python

- `starbench-cli apply curves input.xisf output.xisf --points "0,0; 0.25,0.2; 0.75,0.8; 1,1"`; see
  [Command line](../cli.md). The curve of another target has an option of its own, such as
  `--points-lightness`.
- `starbench.curves(image, points=[(0, 0), (0.25, 0.2), (0.75, 0.8), (1, 1)])`; see
  [Python](../python.md). The image is changed in place.

## Sources

- [S1] M. Steffen, "A simple method for monotonic interpolation in one dimension", Astronomy and
  Astrophysics 239 (1990), 443-450, equations 2 to 5, 11, 26 and 27. Used for: the pieces of the
  curve and the slopes of Monotone.
- [S2] F. N. Fritsch and R. E. Carlson, "Monotone piecewise cubic interpolation", SIAM Journal on
  Numerical Analysis 17 (1980), 238-246. Used for: the condition under which a piece does not
  overshoot.
- [S3] H. Akima, "A new method of interpolation and smooth curve fitting based on local procedures",
  Journal of the ACM 17 (1970), 589-602. Used for: the slopes of Akima.
- [S4] C. de Boor, "A Practical Guide to Splines", revised edition, Springer 2001, chapter IV. Used
  for: the cubic spline.
- [S5] J. Stoer and R. Bulirsch, "Introduction to Numerical Analysis", 3rd edition, Springer 2002,
  section 2.4. Used for: the cubic spline.
- [S6] CIE 15:2004, "Colorimetry", 3rd ed., 8.2.1. Used for: CIE L\*a\*b\* and the chroma.
- [S7] A. R. Smith, "Color gamut transform pairs", Computer Graphics (SIGGRAPH '78 Proceedings)
  12(3), 1978, pp. 12-19. Used for: HSV.
- [S8] Pleiades Astrophoto, "Curves Transforms in PixInsight", legacy documentation of PixInsight
  LE, <https://pixinsight.com/doc/legacy/LE/17_curves/curves_transforms/curves_transforms.html>.
  Used for: the description of hue and saturation curves in HSV with the CIE lightness kept.
- [S9] Pleiades Astrophoto, class description of RGBColorSystem, PixInsight Class Library,
  descriptive text only,
  <https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1RGBColorSystem.html>. Used for: the
  same description.
- [S10] Pleiades Astrophoto, CurvesTransformation, "Saturation Component", read 2026-12-17,
  <https://pixinsight.com/doc/tools/CurvesTransformation/CurvesTransformation.html>. Named in the
  code as further reading on the curve of the saturation.
- [S11] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.
- [S12] IEC 61966-2-1. Used for: the transfer function and the matrix of sRGB behind the CIE
  quantities.
- Source of the idea: the VeraLux scripts for Siril (R. Paterniti, GPL-3.0-or-later, whose idea of
  curves on L* and chroma this follows, no code taken).
- L\*u\*v\* would give C\*max in closed form (the method of HSLuv) but a chroma and hue of another
  model.

From [S8], [S9] and [S10] no code was read or taken. How the lightness is put back and what happens
to colours that do not fit are Starbench's own choices. The sources of the range of tones are on the
page [Mixing and tone range](../methods/mixing-and-tone-range.md#sources).

## See also

- [Colour spaces](../methods/colour-spaces.md), the quantities behind the targets
- [Colour-preserving stretch](../methods/colour-preserving-stretch.md), the curve of the luminance
- [Mixing and tone range](../methods/mixing-and-tone-range.md), the range and the mask
- [Histogram Stretch](midtone_stretch.md) and [Generalised Hyperbolic
  Stretch](generalised_hyperbolic_stretch.md), to stretch a linear image first
- [Saturation](saturation.md) and [Colour Ranges](colour_ranges.md), other ways to change colours
- [Dynamic Range Compression](dynamic_range_compression.md), for structure in bright cores
