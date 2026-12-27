// SPDX-License-Identifier: GPL-3.0-or-later

// dynamic_range_compression: brings out the structure inside bright areas of a stretched image,
// such as the core of a galaxy or of a bright nebula, by measuring at every pixel how much closer
// to white it is than its surroundings at a series of scales, and scaling the image by that
// measure.
//
// The method rests on the stationary ("a trous") wavelet transform with the B3-spline kernel, the
// starlet transform: M. Holschneider, R. Kronland-Martinet, J. Morlet and Ph. Tchamitchian, "A
// real-time algorithm for signal analysis with the help of the wavelet transform", in "Wavelets:
// Time-Frequency Methods and Phase Space", Springer (1989), 286-297; J.-L. Starck and F. Murtagh,
// "Astronomical Image and Data Analysis", 2nd ed., Springer (2006), chapter 2. The way its
// layers are combined below follows no publication.
// tests/make_dynamic_range_compression_reference.py holds a plain NumPy implementation of the
// same arithmetic, from which the tests' expected results come.
//
// One pass on a plane y with values from 0 to 1, with L = layers and o = overdrive:
//
//     c_0     = 1 - y                                  the distance from white
//     c_{j+1} = c_j smoothed with h = (1, 4, 6, 4, 1) / 16, its taps 2^j samples apart, along
//               the columns and then along the rows, for j = 0 .. L-1
//     t_j     = 1 - c_j / c_{j+1}, or 1 where c_{j+1} is not above 0 (inside pure white)
//     J       = t_0 + ... + t_{L-1}
//     N       = (J - min J) / (max J - min J), min and max over the whole image and over all
//               planes treated together; 0 everywhere if max J = min J (a flat image)
//     pass(y) = f(y^(1 - o) N), f the midtones balance (below), then the lightness mask
//
// A smoothing whose kernel, 4 * 2^j + 1 samples wide, is wider than the shorter side of the
// plane gives c_{j+1} = 0, and its term is t_j = 1 - c_j / 10^-7 (the following ones are 1).
// That term, of the order of -10^7, outweighs all others: J is then in effect the negative of
// c_j, the distance from white smoothed j times, and N its large-scale brightness scaled to
// 0..1, without the local contrast of the other terms. Layers L therefore needs a shorter side of
// at least 2^(L+1) + 1 samples (129 for 6 layers, 2049 for 10) to act as described here.
//
// With the median smoothing (smoothing "median") c_{j+1} is instead scale j of the multiscale
// median transform of c_j (J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data
// Analysis: The Multiscale Approach", Cambridge University Press (1998), chapter 1), with
// Starbench's own scale of radius 2^j (multiscale/median_transform.h): at each sample the mean of
// the medians of two discs, of radius 2^j and of the offsets closer than 2^j + 1/2, the
// full discs at every scale, the borders reflected as below. Everything else is as above: t_j, J,
// N, the passes, iterations, balance, mask, colour modes and both corrections (whose c_{L-1}, c_L
// and c_{L+1} are then medians as well). A median keeps a bright star out of the surroundings of
// the pixels around it once the star fills less than half of their discs, where the weighted mean
// of the wavelets takes in a share of it; c_{j+1} there stays the sky's, and the dark ring the
// wavelets leave around a star (the treatment darkens what lies closer to white than its
// surroundings) is shallower on the sky (on the slope of a bright core, where a star that fills
// part of a disc moves its median along the slope, not always; the tests measure both); a sharp
// edge stays sharp in c_{j+1}. A median is defined at every radius, also one wider than the plane
// (the reflection repeats it), so the rule above for kernels wider than the plane does not apply:
// every term is a ratio of two medians. The smoothing works on c directly, the samples that are not
// finite left out of every median as out of the weighted means. It costs far more than the
// wavelets (see Memory below).
//
// t_j compares the distance from white at scale j with that of its surroundings at the next
// scale: positive where a pixel is closer to white than its surroundings, by the ratio of the two
// distances. For small differences J is about log(c_L / c_0), how much closer to white a pixel is
// than its large-scale surroundings, measured relative to its own distance from white, so that
// the same difference counts the more the closer to white it lies. In smooth areas J is about 0,
// and those areas are all scaled by the same factor -min J / (max J - min J), except inside pure
// white, where every t_j is 1 (see below) and J is L, the largest value it can have: large-scale
// brightness is not compressed by a tone curve but scaled down as a whole, while structure gains
// contrast, most of all near white. Since N is scaled by the extremes of J over the whole image,
// one pixel can change the result everywhere (the declaration is not pointwise, and previews are
// computed on the whole image).
//
// Borders: the line is reflected with its edge sample repeated (... c b a | a b c ...: position
// -1 is 0, -2 is 1, n is n-1); the kernels that are used fit into the plane, the reflection is
// defined beyond one length (period 2n) all the same. This is not the mirror rule of
// multiscale/starlet.h, which does not repeat the edge sample, and the planes are kept in double
// precision there where starlet.h stores floats; the two would give other results at the borders
// and near white, so the smoothing is done here. The sum of each smoothing is taken as the centre
// tap, then the outer pair, then the inner pair.
//
// Iterations k = 0 .. iterations-1 repeat the pass on its result x: with inverted_iterations
// every second one (k odd) works on y = 1 - x and turns its result z back, x = 1 - z, so that it
// brings out dark structure on its negative; otherwise y = x and x = z. It is on by default:
// N lies from 0 to 1, so at overdrive 0 a pass gives z = y N <= y and darkens, and a pass on the
// negative gives x = 1 - (1 - x) N >= x and brightens. Alternating, the iterations bring out
// bright and dark structure alike instead of darkening the image anew and favouring the brightest
// parts with every pass. With one iteration the setting changes nothing.
//
// Midtones balance, in every pass on its result z = y^(1 - o) N, with the midtone transfer
// function f(v) = (m - 1) v / ((2m - 1) v - m) (processes/midtone_transfer.h): automatic finds m
// with f(median z) = median y (midtone_for), the median of the pass's input, both medians over
// all planes together, so that the background comes back to its brightness after each pass (on
// the negative: to that of the negative); it is left out when either median is 0 or 1 or the
// image has no usable sample. Manual uses the midtone given, in every pass. Then the lightness
// mask mixes the pass's input and its balanced result weighted by the lightness w of the input,
// z = y + w (f(z) - y), so that the dark parts of y keep their values. w is y itself in a mono
// image, in the plane of the Lightness and Intensity modes (L* / 100 or the intensity of the
// pixel) and in images of two or more than three channels; with red, green and blue treated
// together it is L* / 100 of the pixel's y (to_lab, CIE L*a*b* with the D50 white as in the
// Lightness mode below, of the three y of the pass, inverted ones included), the same for its
// three channels, so that a pixel is protected by its lightness and not each channel by its own
// value. A pixel with a NaN or infinite sample has no lightness; its other samples are weighted
// by their own y. After the iterations the ringing
// corrections (below), each only with a value above 0, and the amount mixes: amount x + (1 -
// amount) input.
//
// Ringing corrections, on x after the iterations, with y the input of the planes treated (as the
// first iteration takes it) and all extremes over the whole image and all planes together. They
// follow no publication either. The fine correction, with the value f:
//
//     d = min x + 0.001
//     Q = (x + d) / (y + d)                        the ratio of result to input, kept above 0
//     q = (Q - min Q) / (max Q - min Q)            nothing is done if max Q = min Q
//     x = x - 10 f (q - median q)                  the median of each plane
//
// It evens out how strongly the treatment changed each pixel against its input: pixels darkened
// more than most of their plane are raised, those darkened less are lowered, which fills the
// dark rims that the treatment leaves next to stars and sharp edges. The median is the value at
// rank n / 2 of the n samples of the plane (the upper of the two middle values for an even n).
// Then the broad correction, with the value b:
//
//     A = 3 x + c_{L-1} + c_L + c_{L+1}            c_k of the input y, as in a pass (c_0 = 1 - y)
//     x = x + b (1 - (A - min A) / (max A - min A)), or x + b if max A = min A
//
// Up to a constant, A is 3 x less the sum of the input smoothed L - 1, L and L + 1 times: three
// times how far the result lies above the large-scale brightness of the input. Pixels the treatment
// left furthest below it, such as a dark halo around a bright core, gain b, those furthest above
// nothing. A smoothing whose last kernel, 4 * 2^(k-1) + 1 samples wide, is wider than the shorter
// side of the plane is left out of A (its plane is 0, as in a pass). After each
// correction, if x has a sample below 0 or above 1, x is scaled linearly from its least and
// greatest sample to 0..1 (and clipped to 0..1 against the rounding); within 0..1 it stays as it
// is. A strong correction therefore rescales the whole image, and the fine one with large values
// turns it into a map of q, close to a negative. In the lightness and intensity modes the
// corrections act on the plane treated, before its colour is restored; with preserve_hue before
// the hue is.
//
// Colour images (three channels):
// - Red, green and blue: the three channels are treated together, with one N and one median
//   for all of them, and the lightness mask weights by the pixel's L* / 100. With preserve_hue
//   each pixel then gets back the hue angle h = atan2(b*, a*) of CIE LCh of its input, with the
//   L* and the chroma C* of the result, and is clipped to 0..1. Close to grey the hue is that of
//   the rounding or the noise, so the chroma is multiplied by a weight that rises smoothly with
//   the distance of the input's brightest from its darkest sample (hue_weight): 0 up to
//   hueless_range (grey and white), 1 from full_hue_range on.
// - Lightness: the plane is L* / 100 of CIE L*a*b* (CIE 15:2004, 8.2.1) with the sRGB transfer
//   function and primaries of IEC 61966-2-1 and the D50 white, the white of the ICC profile
//   connection space (ICC.1:2010): the sRGB matrix adapted to D50 with the Bradford transform
//   (K. M. Lam, "Metamerism and colour constancy", PhD thesis, University of Bradford 1985;
//   ICC.1:2010, Annex E), as B. Lindbloom tabulates it to seven decimals ("RGB/XYZ Matrices",
//   brucelindbloom.com). a* and b* stay; the pixel is clipped to 0..1. channels/lightness.h has
//   the transfer function and f of L*a*b*; its matrix is that of the D65 white, which gives
//   other lightnesses.
// - Intensity: the plane is the lightness of HSL (G. H. Joblove and D. Greenberg, "Color spaces for
//   computer graphics", SIGGRAPH 1978), (max + min) / 2 of the pixel; the pixel keeps its HSL hue
//   and saturation with the new lightness and is clipped to 0..1.
// Mono images, and images with two or more than three channels, are treated as red, green and
// blue are: all channels together, without preserve_hue; the lightness mask weights each sample
// by its own y.
//
// Special values. Samples are clipped to 0..1 before anything else. NaN and infinite samples (in
// the lightness and intensity modes: pixels with such a sample in any channel) take no part:
// the smoothings leave them out and renormalise the weights of the others (normalised
// convolution, as in multiscale/plane_filters.h), they count neither for min J and max J nor
// for the medians nor for the extremes of the ringing corrections, and they keep their values.
// The same holds from then on for a sample that an iteration makes NaN: with the midtones balance
// rounding can carry white or black a little outside 0..1, where y < 0 has no power, and a midtone
// that rounds to 1 has no curve.
//
// Precision. The planes of the smoothing and the result of each iteration are kept in double
// precision; J is summed in double precision and kept as float between the measuring of its
// extremes and the pass's result, which changes N by at most 2^-24 max |J| / (max J - min J)
// (with a kernel wider than the plane, where J reaches about -10^7, up to a few 1e-7 on the test
// images). The medians are taken of the samples rounded to float (statistics_range.h). The ringing
// corrections take their extremes, as J, from values rounded to float (x, Q, q and A), and keep
// A as float between measuring and using its extremes; the rest is in double. The tests compare
// the results with those of the NumPy implementation. Single precision would not do: the same
// arithmetic in float throughout differed from the result in double by up to 3e-6 after one
// iteration on test images with large areas close to white, by 5e-5 after three iterations and
// by 6e-4 with preserve_hue, ten layers and two iterations, as each iteration takes the ratios of
// distances from white anew from values rounded to float.
//
// On a GPU device (compute_on_gpu) the whole process runs there in 64-bit floating point if the
// device can hold the whole image (whole_image_on_device): the image goes to the device once and
// the result comes back once. dynamic_range_compression_image.comp prepares x, takes the
// extremes of J over all planes, makes the passes and the final result in every colour mode;
// dynamic_range_compression.comp computes the sums J on whole planes (the reach of ten layers,
// 2046 pixels on each side, is too wide for tiles) with the operations of detail_sums in the
// same order; device_median (gpu/median.h) finds the medians there by radix selection, exactly
// those of range_statistics (with the automatic balance, of each pass's input and result, the
// keys of the result in planes the smoothing leaves free between passes), and only they come
// back in between. The ringing corrections run
// there as well (the operations ratio to stretch of the image kernel, accumulate and contrast
// of the other, device_upper_median for the medians of q); besides their medians, the extremes
// come back where compressed decides on them (the offset d, and whether to go on). Sums,
// differences, products
// and comparisons are the CPU's (rounded to nearest, in the same order), divisions and the
// rounding to float correctly rounded (f64_div and f64_to_float of the prelude, in either of its
// ways, gpu/float64_way.h), so the result is the CPU's bit for bit
// without the power y^(1 - overdrive) for an overdrive other than 0 and 1, the cube root and the
// transfer function of sRGB (Lightness, preserve hue, and the lightness mask of red, green and
// blue, whose weights the operation weights computes there before each pass, in the smoothing's
// input plane, which is free then) and the hue of preserve hue. The power
// comes from a logarithm and an exponential in double-double arithmetic and is correctly rounded
// for all but a vanishing share of arguments, where the CPU's library may be a unit in the last
// place of a double away, which seldom reaches the rounding to float; preserve hue scales a* and
// b* of the input to the new chroma instead of taking cosine and sine of the hue angle. On
// synthetic images of 24 megapixels the results were the CPU's bit for bit with overdrive and at
// most 1.5e-8 apart (in at most five samples of 72 million) with Lightness and preserve hue; the
// tolerance is 2e-7. Where the whole image does not fit but one plane at a time does, only the
// sums J are computed on the device (DeviceSums): x goes there and J comes back for each plane
// and iteration, and so do the smoothings of the broad correction (their sum comes back in
// double precision); everything else is computed by the code above on the CPU, so the result is
// the CPU's bit for bit. A device without 64-bit floating point with rounding to nearest
// (GpuDeviceInfo::float64), or one that cannot hold even one plane at a time (within its largest
// buffer and what a process may take of its memory when it starts, gpu_memory_allowance in
// gpu/gpu_common.h), leaves the process to the CPU, and the process says so in a message. Where an
// iteration makes samples NaN and the image had none, the device has no buffers to leave them out:
// the whole image starts again one plane at a time (dynamic_range_compression_on_device). With
// the median smoothing the device computes the medians of radius 1 to 64 (the scales j = 0 to 6;
// DevicePlaneMedian of multiscale/median_device.h) between the same planes of doubles, along the
// same two paths; a scale of a larger radius comes back for the CPU to compute. The result has the
// CPU's bits with every setting: where the whole image on the device would only come close to them
// (whole_image_is_exact), the path is one plane at a time. Three cases keep the planes on the CPU
// (with_medians_on_device): samples that take no part, which those medians cannot leave out, a
// device without room for one plane at a time, and one that cannot compute the medians. The
// device then computes the medians of radius 8 to 64 alone (DeviceMedian), for which the copies
// there and back pay off, or none, and the process says so if the device is the reason.
//
// Memory, besides the input and the result (which holds J during the passes): the planes treated in
// double precision, and three more planes in double precision for the smoothing of one of them (two
// more with special values); with the automatic balance a plane of floats for each plane treated
// (the keys of the pass's result); with the lightness mask in RGB a plane in double precision for
// its weights (on a GPU device none, they use a free plane of the smoothing). Cost: per iteration
// and plane, 2 L passes of a five-tap filter, so it grows with the number of samples times layers
// times iterations; the broad correction adds up to 2 (L + 1) passes per plane and, while it runs,
// a plane of the input in double precision (one more with DeviceSums). The results do not depend on
// the number of threads. The corrections need no memory on the device beyond that of the whole
// image or of one plane at a time. On a GPU device with the whole image: the image (4 bytes per
// sample), for each plane treated x (8 bytes per pixel) and a plane of floats (4 bytes), and the
// four planes of doubles of the smoothing (32 bytes per pixel, 48 with special values): 48 bytes
// per pixel for a mono image and 80 for a colour image (56 with Lightness or Intensity), 16 more
// with special values; 1.15 GB for 24 megapixels and 2.9 GB for 60 megapixels in mono, 1.9 GB and
// 4.8 GB in colour; with more than four planes treated, 4 bytes per pixel more for each further one
// (the keys of the automatic balance). One plane at a time: the planes of the smoothing alone, 32
// bytes per pixel (48 with special values), 768 MB for 24 megapixels and 1.9 GB for 60 megapixels.
// With the median smoothing: three planes in double precision for the smoothing (c_j, c_{j+1}
// and the sum, no weights), and the working memory of the medians, bounded to 16 bytes per
// pixel (what the weights of the wavelets take with special values; 384 MB for 24 megapixels),
// within which the transform runs as many blocks at once as fit (multiscale/median_transform.h);
// on a small plane at a large radius, where that bound would make the threads share one block,
// at least a block for each thread (median_scratch_bytes there: 0.7 MB per thread at radius 64,
// 8.3 MB at radius 256, 512 MiB at most). Cost: per
// iteration and plane, one median scale of radius 2^j for j = 0 .. L-1 (and up to L + 1 for the
// broad correction); a scale costs about 8 r + 4 count updates per pixel and its share of
// sorting the blocks, growing with the radius r, so the last scales dominate: each layer more
// about doubles the time. On a GPU device, beside the planes above, the memory the kernel for the
// radii from 8 on works in (64 MiB, less for small images; DevicePlaneMedian::bytes).

#include "processes/dynamic_range_compression_device.h"

#include "channels/lightness.h"
#include "gpu/gpu_common.h"
#include "gpu/median.h"
#include "gpu/tiled_kernel.h"
#include "kernels/dynamic_range_compression.comp.h"
#include "kernels/dynamic_range_compression_image.comp.h"
#include "multiscale/median_device.h"
#include "multiscale/median_transform.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "processes/midtone_transfer.h"
#include "statistics_range.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

namespace options {
constexpr const char* automatic = "automatic";
constexpr const char* manual = "manual";
constexpr const char* none = "none";
constexpr const char* rgb = "rgb";
constexpr const char* lightness = "lightness";
constexpr const char* intensity = "intensity";
constexpr const char* wavelet = "wavelet";
constexpr const char* median = "median";
} // namespace options

/// The largest difference allowed between a sample on a GPU device and on the CPU.
constexpr double gpu_tolerance = 2e-7;

ProcessDeclaration dynamic_range_compression_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "dynamic_range_compression";
    declaration.label = "Dynamic Range Compression";
    declaration.summary = "Brings out the structure inside the bright core of a galaxy or nebula "
                          "by enhancing local contrast at several scales, most of all near white.";
    declaration.description =
        "On a stretched image the core of a galaxy or of a bright nebula is often a white, "
        "featureless blob: the stretch pressed everything near white together. This process "
        "brings the structure inside such areas back. At every pixel and at a series of scales it "
        "measures how much closer to white the pixel is than its surroundings, relative to its "
        "own distance from white, and adds these measures up. That sum, scaled to the range from "
        "black to white over the whole image, multiplies the image: smooth areas are all scaled "
        "down alike, except pure white ones, which stay the brightest, while local structure "
        "stands out, the more the closer to white it lies. A "
        "midtones balance then brings the background back to its brightness.\n"
        "\n"
        "The result depends on the whole image: the strongest local structure of the image, "
        "often a star core, or the inside of a pure white area sets the scale, and the automatic "
        "midtones balance measures the "
        "median of the whole image. A single hot pixel can therefore change the result "
        "everywhere; remove such pixels first. Previews are computed on the whole image.\n"
        "\n"
        "Use it on the stretched image. Start with the defaults. Raise Layers to bring out "
        "larger structures, lower it to act on fine structure only. For a stronger effect use "
        "two iterations or raise Overdrive. Noise on the sky is enlarged as well: reduce the "
        "noise first, or use Lightness mask, which keeps dark parts as they are. Dark rims "
        "around stars and a dark halo around a bright core can be lifted with the fine and the "
        "broad ringing correction.\n"
        "\n"
        "Colour images are treated by default through red, green and blue together, with one "
        "scale for all three; Lightness and Intensity treat one brightness of each pixel and "
        "keep its colour. Samples below 0 count as 0 and samples above 1 as 1. Pixels without "
        "a value (NaN) or with an infinite value keep their value and do not affect the others.";
    declaration.keeps_size = true;
    // A reduced preview: it measures the whole image; its extremes set the scale.
    declaration.reduced_preview = ReducedPreview::full;
    // A brightness-dependent mapping: the result counts as stretched.
    declaration.keeps_linearity = false;
    declaration.assumes_unit_range = true;
    // It reads neighbours and measures the whole image (the extremes of J, the medians).
    declaration.pointwise = false;
    // The whole process on the GPU in 64-bit floating point: bit for bit without the power, the
    // cube root and the hue, within 2e-7 with them (see the paragraph on the GPU above).
    declaration.gpu = GpuImplementation{.tolerance = gpu_tolerance};

    const ParameterCondition when_manual{.parameter = "midtones", .options = {options::manual}};
    const ParameterCondition when_rgb{.parameter = "colour", .options = {options::rgb}};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "layers",
            .label = "Layers",
            .help = "How many scales take part: structures up to about 2 to the power of Layers "
                    "pixels across gain contrast against their surroundings, larger ones are "
                    "scaled down with the rest of the image. 6 (the default) reaches about 64 "
                    "pixels. Raise it for a large core in a large image, lower it to act on fine "
                    "structure only. The shorter side of the image needs at least 33 pixels for "
                    "4 layers, 129 for 6, 513 for 8 and 2049 for 10; with more layers than it has "
                    "room for, the result follows only its large-scale brightness and loses the "
                    "local structure. This holds for Wavelets; Medians have no such limit.",
            .kind = IntegerParameter{.default_value = 6,
                                     .minimum = 2,
                                     .maximum = 10,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "smoothing",
            .label = "Smoothing",
            .help = "How the surroundings of each pixel are found at each scale. Wavelets (the "
                    "default) take a weighted mean, which is fast. Medians take the middle value "
                    "of a disc around each pixel, which a small bright star cannot pull up: on "
                    "the sky they leave shallower dark rings around stars, and they keep sharp "
                    "edges. Medians take longer, the more so the more layers: on the processor "
                    "about 3 times as long as Wavelets with 6 layers, 6 times with 8 and 30 times "
                    "with 10. A GPU device computes the medians of the first seven layers, the "
                    "processor those of the others.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = options::wavelet,
                                                         .label = "Wavelets",
                                                         .help = "The surroundings as a weighted "
                                                                 "mean at each scale: fast."},
                                            ChoiceOption{.identifier = options::median,
                                                         .label = "Medians",
                                                         .help = "The surroundings as the median "
                                                                 "of a disc at each scale: fewer "
                                                                 "rings around stars, far slower."},
                                        },
                                    .default_value = options::wavelet},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "iterations",
            .label = "Iterations",
            .help = "How often the treatment is repeated on its own result. Each repetition "
                    "brings out the structure further; 1 (the default) is usually enough.",
            .kind = IntegerParameter{.default_value = 1,
                                     .minimum = 1,
                                     .maximum = 8,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "inverted_iterations",
            .label = "Invert every second iteration",
            .help = "Used with two or more iterations: every second iteration treats the "
                    "negative of the image and turns the result back, so that it brings out "
                    "dark structure where the others bring out bright structure. On by "
                    "default, since at Overdrive 0 each iteration on the image itself darkens it "
                    "and each one "
                    "on its negative brightens it, so that the two kinds take turns rather than "
                    "darkening it further every time; with one iteration it changes nothing.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "overdrive",
            .label = "Overdrive",
            .help = "Makes the effect stronger by keeping less of the brightness of the input: "
                    "at 0 (the default) the input is scaled by its local contrast, at 1 only the "
                    "local contrast is left and the image looks like a relief of its structure.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "lightness_mask",
            .label = "Lightness mask",
            .help = "Protects the dark parts: the result of each iteration is mixed with what "
                    "the iteration started from, weighted by its brightness, so that the sky "
                    "and other dark areas keep their values and their noise while bright areas "
                    "take the full effect. The brightness is that of the pixel: in RGB the "
                    "lightness L* of its colour, the same for its three channels; in Lightness "
                    "and Intensity the plane treated; in a mono image the sample. Off by default.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "midtones",
            .label = "Midtones balance",
            .help = "How the brightness is set after each iteration of the treatment, which "
                    "darkens the image as a whole, before the lightness mask. Automatic (the "
                    "default) brings the median, usually the sky, back to where it was before "
                    "the iteration; Manual applies the midtone given below; None leaves the "
                    "result as dark as the treatment made it.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = options::automatic,
                                                         .label = "Automatic",
                                                         .help = "A midtone curve that brings "
                                                                 "the median of each iteration's "
                                                                 "result back to the median of "
                                                                 "its input, all channels "
                                                                 "together."},
                                            ChoiceOption{.identifier = options::manual,
                                                         .label = "Manual",
                                                         .help = "A midtone curve with the "
                                                                 "midtone given as Midtone, "
                                                                 "after each iteration."},
                                            ChoiceOption{.identifier = options::none,
                                                         .label = "None",
                                                         .help = "The result as the treatment "
                                                                 "gives it, usually much darker "
                                                                 "than the image."},
                                        },
                                    .default_value = options::automatic},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "midtones_balance",
            .label = "Midtone",
            .help = "Used when Midtones balance is Manual: the brightness of the result that "
                    "becomes middle grey. Values below 0.5 brighten, values above 0.5 darken, "
                    "and 0.5 (the default) changes nothing. Black and white do not move.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.001,
                                  .maximum = 0.999,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .used_when = when_manual,
        },
        ParameterDeclaration{
            .identifier = "fine_ringing",
            .label = "Fine ringing correction",
            .help = "Evens out how strongly the treatment changed each pixel against its "
                    "input: pixels it darkened more than most, such as the dark rims it can leave "
                    "around stars and sharp edges, are brightened, and pixels it darkened less "
                    "are darkened. Applied after the midtones balance with ten times this "
                    "strength; if that takes the image out of the range from black to white, the "
                    "whole image is scaled back into it, which at high values makes it look like "
                    "its negative. 0 (the default) leaves it out; start with about 0.01.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "broad_ringing",
            .label = "Broad ringing correction",
            .help = "Brightens pixels that the treatment left darker than the large-scale "
                    "brightness of the image around them, such as a dark halo around a bright "
                    "core: by this value where the result lies furthest below that brightness, "
                    "not at all where it lies furthest above. Applied after the fine ringing "
                    "correction; if it takes the image above white, the whole image is scaled "
                    "back into the range from black to white. 0 (the default) leaves it out.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much of the result replaces the image: 1 (the default) the whole "
                    "result, 0.5 the mean of the image and the result, 0 nothing.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour",
            .help = "How a colour image is treated. Red, green and blue (the default) treats "
                    "the three channels together, with one scale for all, which also brings "
                    "back the colours of a core that the stretch made white; Lightness treats "
                    "the CIE lightness and keeps a* and b*; Intensity treats the mean of the "
                    "brightest and the darkest channel and keeps hue and saturation. Mono images "
                    "and images with other than three channels are treated as Red, green and blue "
                    "is: all channels together, with one scale for all.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = options::rgb,
                                                         .label = "Red, green and blue",
                                                         .help = "The three channels together, "
                                                                 "with one scale for all."},
                                            ChoiceOption{.identifier = options::lightness,
                                                         .label = "Lightness",
                                                         .help = "The CIE L* of each pixel (sRGB, "
                                                                 "D50 white); a* and b* stay."},
                                            ChoiceOption{.identifier = options::intensity,
                                                         .label = "Intensity",
                                                         .help = "The mean of each pixel's "
                                                                 "brightest and darkest channel; "
                                                                 "hue and saturation stay."},
                                        },
                                    .default_value = options::rgb},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "preserve_hue",
            .label = "Preserve hue",
            .help = "Used with Red, green and blue: every pixel gets back the hue it had (the "
                    "hue angle of CIE LCh) with its new lightness and chroma, so that colours "
                    "do not shift. A grey or white pixel has no hue and stays without colour; a "
                    "nearly grey one gets little. Off by default.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
            .used_when = when_rgb,
        },
    };
    return declaration;
}

/// A plane of double samples whose memory is not set when it is made.
using Plane = std::vector<double, detail::DefaultInitAllocator<double>>;

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The weights of the smoothing kernel h = (1, 4, 6, 4, 1) / 16: the centre, the inner pair and
/// the outer pair.
constexpr double centre_weight = 6.0 / 16.0;
constexpr double inner_weight = 4.0 / 16.0;
constexpr double outer_weight = 1.0 / 16.0;

enum class Midtones { none, automatic, manual };
enum class Colour { channels, lightness, intensity };
enum class Smoothing { wavelet, median };

struct Settings {
    std::size_t layers = 6;
    Smoothing smoothing = Smoothing::wavelet;
    std::size_t iterations = 1;
    bool inverted_iterations = true;
    double overdrive = 0.0;
    bool lightness_mask = false;
    Midtones midtones = Midtones::automatic;
    double midtone = 0.5;
    double fine_ringing = 0.0;
    double broad_ringing = 0.0;
    double amount = 1.0;

    /// Whether a ringing correction is applied.
    [[nodiscard]] bool corrects() const noexcept {
        return fine_ringing > 0.0 || broad_ringing > 0.0;
    }
};

/// The distance by which t_j divides c_j where the kernel of the smoothing is wider than the
/// plane (and c_{j+1} is 0).
constexpr double wide_floor = 1e-7;

/// The fine ringing correction: the offset added to the result and to the input before their
/// ratio, beyond the least sample of the result, and the factor of the strength.
constexpr double fine_offset = 0.001;
constexpr double fine_gain = 10.0;

/// The size of the planes.
struct Size {
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t count() const noexcept { return width * height; }
};

/// The context without its progress callback, for loops too short to report on their own.
ExecutionContext quiet(const ExecutionContext& context) {
    ExecutionContext result = context;
    result.progress = {};
    return result;
}

/// Rows per block of a loop over the rows of a plane of the given width.
std::size_t rows_per_block(std::size_t width) {
    return std::max<std::size_t>(1, samples_per_block / std::max<std::size_t>(width, 1));
}

/// The position of sample i (any integer) of a line of n samples, reflected at the borders with
/// the edge sample repeated (... c b a | a b c ...), with the period 2n of that reflection.
std::size_t reflected(std::ptrdiff_t i, std::size_t n) {
    const auto period = static_cast<std::ptrdiff_t>(2 * n);
    std::ptrdiff_t m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<std::ptrdiff_t>(n) ? static_cast<std::size_t>(period - 1 - m)
                                               : static_cast<std::size_t>(m);
}

/// The kernel at one position: the centre, then the outer pair, then the inner pair.
double kernel_sum(double centre, double outer_before, double outer_after, double inner_before,
                  double inner_after) {
    double sum = centre * centre_weight;
    sum += (outer_before + outer_after) * outer_weight;
    sum += (inner_before + inner_after) * inner_weight;
    return sum;
}

/// Smooths source at the scale (taps 2^scale apart) into target: along the columns, then along
/// the rows in place. target must not overlap source.
void smooth(std::span<const double> source, std::span<double> target, Size size, std::size_t scale,
            const ExecutionContext& context) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    const std::size_t spacing = std::size_t{1} << scale;
    const std::size_t block = rows_per_block(width);
    detail::parallel_for(
        height, block, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
            const auto row = [&](std::size_t y, std::ptrdiff_t offset) {
                return source.data() +
                       reflected(static_cast<std::ptrdiff_t>(y) + offset, height) * width;
            };
            const auto step = static_cast<std::ptrdiff_t>(spacing);
            for (std::size_t y = begin; y < end; ++y) {
                const double* centre = source.data() + y * width;
                const double* outer_before = row(y, -2 * step);
                const double* outer_after = row(y, 2 * step);
                const double* inner_before = row(y, -step);
                const double* inner_after = row(y, step);
                double* out = target.data() + y * width;
                for (std::size_t x = 0; x < width; ++x) {
                    out[x] = kernel_sum(centre[x], outer_before[x], outer_after[x], inner_before[x],
                                        inner_after[x]);
                }
            }
        });
    // Each row is read into a line extended by the reflection, so that the pass can work in
    // place.
    const std::size_t reach = 2 * spacing;
    std::vector<std::size_t> positions(width + 2 * reach);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        positions[i] =
            reflected(static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(reach), width);
    }
    detail::parallel_for(height, block, context.part(0.5, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             std::vector<double> line(positions.size());
                             for (std::size_t y = begin; y < end; ++y) {
                                 double* row = target.data() + y * width;
                                 for (std::size_t i = 0; i < positions.size(); ++i) {
                                     line[i] = row[positions[i]];
                                 }
                                 for (std::size_t x = 0; x < width; ++x) {
                                     const double* l = line.data() + x;
                                     row[x] = kernel_sum(l[reach], l[0], l[2 * reach],
                                                         l[reach - spacing], l[reach + spacing]);
                                 }
                             }
                         });
}

/// Memory for the sums of one plane.
struct Scratch {
    Plane distance;    // c_j
    Plane smoothed;    // c_{j+1}
    Plane sum;         // J
    Plane weights;     // with special values: 1 for the samples that take part, 0 for the others
    Plane weight_sums; // the weights smoothed
};

/// Starts the smoothing of the plane y = x, or y = 1 - x when inverted is set: scratch.distance
/// becomes c_0 = 1 - y, 0 where x is NaN (the samples that take no part), and scratch.sum 0; if
/// some sample takes no part, scratch.weights its weights. Returns whether some sample does.
bool start_smoothing(std::span<const double> x, bool inverted, Scratch& scratch,
                     const ExecutionContext& silent) {
    const std::size_t count = x.size();
    scratch.distance.resize(count);
    scratch.smoothed.resize(count);
    scratch.sum.resize(count);
    // c_0 = 1 - y, 0 where y takes no part; whether some sample takes no part.
    std::vector<std::uint8_t> special((count + samples_per_block - 1) / samples_per_block, 0);
    {
        const std::span<double> c = scratch.distance;
        const std::span<double> sum = scratch.sum;
        detail::parallel_for(count, samples_per_block, silent,
                             [&](std::size_t begin, std::size_t end) {
                                 bool any = false;
                                 for (std::size_t i = begin; i < end; ++i) {
                                     const double value = x[i];
                                     if (std::isnan(value)) {
                                         c[i] = 0.0;
                                         any = true;
                                     } else {
                                         const double y = inverted ? 1.0 - value : value;
                                         c[i] = 1.0 - y;
                                     }
                                     sum[i] = 0.0;
                                 }
                                 special[begin / samples_per_block] = any ? 1 : 0;
                             });
    }
    const bool masked =
        std::any_of(special.begin(), special.end(), [](std::uint8_t s) { return s != 0; });
    if (masked) {
        scratch.weights.resize(count);
        scratch.weight_sums.resize(count);
        const std::span<double> weights = scratch.weights;
        detail::parallel_for(count, samples_per_block, silent,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     weights[i] = std::isnan(x[i]) ? 0.0 : 1.0;
                                 }
                             });
    }
    return masked;
}

/// c_{j+1} from c_j: scratch.distance smoothed at the scale j into scratch.smoothed, with the
/// normalised convolution if masked.
void smoothing_step(Scratch& scratch, Size size, std::size_t j, bool masked,
                    const ExecutionContext& context) {
    const std::span<const double> c = scratch.distance;
    const std::span<double> c1 = scratch.smoothed;
    if (!masked) {
        smooth(c, c1, size, j, context);
        return;
    }
    // Normalised convolution: the samples that take no part have the weight 0 (and c is 0
    // there), and the weights of the others are scaled to a sum of 1. The centre tap keeps the
    // sum of a sample that takes part above 0.
    smooth(c, c1, size, j, context.part(0.0, 0.5));
    smooth(scratch.weights, scratch.weight_sums, size, j, context.part(0.5, 1.0));
    const std::span<const double> weights = scratch.weights;
    const std::span<const double> weight_sums = scratch.weight_sums;
    detail::parallel_for(size.count(), samples_per_block, quiet(context),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 c1[i] = weights[i] != 0.0 ? c1[i] / weight_sums[i] : 0.0;
                             }
                         });
}

/// Whether the kernel of the smoothing at the scale (4 * 2^scale + 1 samples wide) fits into the
/// shorter side of the plane.
bool kernel_fits(std::size_t scale, Size size) {
    return 4 * (std::size_t{1} << scale) + 1 <= std::min(size.width, size.height);
}

/// The sum J of one plane, written to target as float. The plane is y = x, or y = 1 - x when
/// inverted is set; NaN in x marks the samples that take no part (target is left alone there).
void detail_sums(std::span<const double> x, bool inverted, Size size, std::size_t layers,
                 Scratch& scratch, std::span<float> target, const ExecutionContext& context) {
    const std::size_t count = size.count();
    const ExecutionContext silent = quiet(context);
    const bool masked = start_smoothing(x, inverted, scratch, silent);
    const auto share = [&](std::size_t j, double from, double to) {
        const double width = 1.0 / static_cast<double>(layers);
        return context.part(width * (static_cast<double>(j) + from),
                            width * (static_cast<double>(j) + to));
    };
    for (std::size_t j = 0; j < layers; ++j) {
        const std::span<const double> c = scratch.distance;
        const std::span<double> c1 = scratch.smoothed;
        const std::span<double> sum = scratch.sum;
        if (!kernel_fits(j, size)) {
            // A kernel wider than the plane: c_{j+1} = 0 and t_j = 1 - c_j / wide_floor.
            detail::parallel_for(count, samples_per_block, share(j, 0.0, 1.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         sum[i] += 1.0 - c[i] / wide_floor;
                                         c1[i] = 0.0;
                                     }
                                 });
            std::swap(scratch.distance, scratch.smoothed);
            continue;
        }
        smoothing_step(scratch, size, j, masked, share(j, 0.0, 0.9));
        // t_j = 1 - c_j / c_{j+1}, 1 inside pure white. c_{j+1} is at least 36/256 of c_j (the
        // weight of the centre tap, all samples being at least 0), so t_j is at least -6.12.
        detail::parallel_for(count, samples_per_block, share(j, 0.9, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     sum[i] += c1[i] > 0.0 ? 1.0 - c[i] / c1[i] : 1.0;
                                 }
                             });
        std::swap(scratch.distance, scratch.smoothed);
    }
    const std::span<const double> sum = scratch.sum;
    detail::parallel_for(count, samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (!std::isnan(x[i])) {
                target[i] = static_cast<float>(sum[i]);
            }
        }
    });
}

/// The smoothings c_k that the broad ringing correction adds up: k from first to last, where
/// first = layers - 1 and last is the largest k up to layers + 1 whose last kernel, 4 * 2^(k-1)
/// + 1 samples wide, fits into the shorter side of the plane; none if last < first.
struct CoarseLevels {
    std::size_t first = 0;
    std::size_t last = 0;

    [[nodiscard]] bool any() const noexcept { return last >= first; }
};

CoarseLevels coarse_levels(Size size, std::size_t layers) {
    CoarseLevels levels{.first = layers - 1, .last = layers - 2};
    for (std::size_t k = layers - 1; k <= layers + 1; ++k) {
        if (kernel_fits(k - 1, size)) {
            levels.last = k;
        }
    }
    return levels;
}

/// The measure A = 3 x + c_first + ... + c_last of the broad ringing correction for one plane,
/// written to target as float where x is not NaN: c_0 = 1 - y, smoothed as detail_sums smooths
/// it, of the input y, whose NaN marks the samples that take no part (those of x).
void coarse_sums(std::span<const double> y, std::span<const double> x, Size size,
                 std::size_t layers, Scratch& scratch, std::span<float> target,
                 const ExecutionContext& context) {
    const std::size_t count = size.count();
    const ExecutionContext silent = quiet(context);
    const bool masked = start_smoothing(y, false, scratch, silent);
    const CoarseLevels levels = coarse_levels(size, layers);
    const std::size_t steps = levels.any() ? levels.last : 0;
    for (std::size_t j = 0; j < steps; ++j) {
        const double width = 1.0 / static_cast<double>(steps);
        const double from = width * static_cast<double>(j);
        smoothing_step(scratch, size, j, masked, context.part(from, from + width * 0.9));
        if (j + 1 >= levels.first) {
            const std::span<const double> c1 = scratch.smoothed;
            const std::span<double> sum = scratch.sum;
            detail::parallel_for(count, samples_per_block, silent,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         sum[i] += c1[i];
                                     }
                                 });
        }
        std::swap(scratch.distance, scratch.smoothed);
    }
    const std::span<const double> sum = scratch.sum;
    detail::parallel_for(count, samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (!std::isnan(x[i])) {
                target[i] = static_cast<float>(3.0 * x[i] + sum[i]);
            }
        }
    });
}

// --- The median smoothing ----------------------------------------------------------------------

/// The working memory that the medians of a scale may take beyond the planes of Scratch, per
/// pixel: two planes of doubles, what the weights take in the wavelet smoothing of a plane with
/// special values; on a small plane at a large radius at least a block for each thread
/// (median_scratch_bytes in multiscale/median_transform.h).
constexpr std::size_t median_bytes_per_pixel = 2 * sizeof(double);

/// Starts the median smoothing of the plane y = x, or y = 1 - x when inverted is set:
/// scratch.distance becomes c_0 = 1 - y, NaN where x is NaN (the medians leave those samples
/// out), and scratch.sum 0.
void start_medians(std::span<const double> x, bool inverted, Scratch& scratch,
                   const ExecutionContext& silent) {
    const std::size_t count = x.size();
    scratch.distance.resize(count);
    scratch.smoothed.resize(count);
    scratch.sum.resize(count);
    const std::span<double> c = scratch.distance;
    const std::span<double> sum = scratch.sum;
    detail::parallel_for(count, samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const double value = x[i];
            c[i] = std::isnan(value) ? value : 1.0 - (inverted ? 1.0 - value : value);
            sum[i] = 0.0;
        }
    });
}

/// c_{j+1} from c_j by the median transform: scratch.distance at the scale j (radius 2^j) into
/// scratch.smoothed. device computes the scales it takes; null leaves them all to the CPU.
void median_step(Scratch& scratch, Size size, std::size_t j, detail::DeviceMedian* device,
                 const ExecutionContext& context) {
    const detail::PlaneSize plane{size.width, size.height};
    const std::size_t radius = detail::median_scale_radius(j);
    detail::median_scale_with(
        device, scratch.distance, plane, radius, scratch.smoothed,
        detail::median_scratch_bytes(plane, radius, median_bytes_per_pixel, context.thread_count()),
        context);
}

/// The number of median scales of a run: L for the sums J, and L + 1 for the broad correction; 0
/// with the wavelet smoothing.
std::size_t median_steps(const Settings& settings) {
    if (settings.smoothing != Smoothing::median) {
        return 0;
    }
    return settings.broad_ringing > 0.0 ? settings.layers + 1 : settings.layers;
}

/// Whether a device computes one of the median scales of a run that keeps its planes on the CPU.
bool device_takes_medians(const Settings& settings) {
    for (std::size_t j = 0; j < median_steps(settings); ++j) {
        if (detail::device_takes_median_radius(detail::median_scale_radius(j))) {
            return true;
        }
    }
    return false;
}

/// The share of the progress of the median scales before scale j of steps: they take time in
/// proportion to their radius.
double median_share(std::size_t j, std::size_t steps) {
    return static_cast<double>((std::size_t{1} << j) - 1) /
           static_cast<double>((std::size_t{1} << steps) - 1);
}

/// detail_sums with the median smoothing: the same terms of the same chain c_j, each c_{j+1}
/// the median scale j of c_j. Every scale is computed on its full discs with
/// reflected borders, so none is too wide for the plane.
void median_detail_sums(std::span<const double> x, bool inverted, Size size, std::size_t layers,
                        detail::DeviceMedian* device, Scratch& scratch, std::span<float> target,
                        const ExecutionContext& context) {
    const std::size_t count = size.count();
    const ExecutionContext silent = quiet(context);
    start_medians(x, inverted, scratch, silent);
    for (std::size_t j = 0; j < layers; ++j) {
        median_step(scratch, size, j, device,
                    context.part(median_share(j, layers), median_share(j + 1, layers)));
        const std::span<const double> c = scratch.distance;
        const std::span<const double> c1 = scratch.smoothed;
        const std::span<double> sum = scratch.sum;
        detail::parallel_for(count, samples_per_block, silent,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     sum[i] += c1[i] > 0.0 ? 1.0 - c[i] / c1[i] : 1.0;
                                 }
                             });
        std::swap(scratch.distance, scratch.smoothed);
    }
    const std::span<const double> sum = scratch.sum;
    detail::parallel_for(count, samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (!std::isnan(x[i])) {
                target[i] = static_cast<float>(sum[i]);
            }
        }
    });
}

/// coarse_sums with the median smoothing: A = 3 x + c_{L-1} + c_L + c_{L+1}, every one of them
/// taking part.
void median_coarse_sums(std::span<const double> y, std::span<const double> x, Size size,
                        std::size_t layers, detail::DeviceMedian* device, Scratch& scratch,
                        std::span<float> target, const ExecutionContext& context) {
    const std::size_t count = size.count();
    const ExecutionContext silent = quiet(context);
    start_medians(y, false, scratch, silent);
    const std::size_t first = layers - 1;
    const std::size_t steps = layers + 1;
    for (std::size_t j = 0; j < steps; ++j) {
        median_step(scratch, size, j, device,
                    context.part(median_share(j, steps), median_share(j + 1, steps)));
        if (j + 1 >= first) {
            const std::span<const double> c1 = scratch.smoothed;
            const std::span<double> sum = scratch.sum;
            detail::parallel_for(count, samples_per_block, silent,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         sum[i] += c1[i];
                                     }
                                 });
        }
        std::swap(scratch.distance, scratch.smoothed);
    }
    const std::span<const double> sum = scratch.sum;
    detail::parallel_for(count, samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (!std::isnan(x[i])) {
                target[i] = static_cast<float>(3.0 * x[i] + sum[i]);
            }
        }
    });
}

/// The smallest and the largest sum of the samples that take part.
struct Extremes {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
};

Extremes extremes(std::span<const double> x, std::span<const float> sums,
                  const ExecutionContext& context) {
    const std::size_t blocks = (x.size() + samples_per_block - 1) / samples_per_block;
    std::vector<Extremes> found(blocks);
    detail::parallel_for(x.size(), samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             Extremes local;
                             for (std::size_t i = begin; i < end; ++i) {
                                 if (!std::isnan(x[i])) {
                                     const auto value = static_cast<double>(sums[i]);
                                     local.low = std::min(local.low, value);
                                     local.high = std::max(local.high, value);
                                 }
                             }
                             found[begin / samples_per_block] = local;
                         });
    Extremes result;
    for (const Extremes& block : found) {
        result.low = std::min(result.low, block.low);
        result.high = std::max(result.high, block.high);
    }
    return result;
}

/// The pass's result z = y^exponent N for one sample, before the balance and the mask, with
/// the extremes of the sums.
double pass_value(double y, float sum, const Extremes& range, double exponent) {
    const double normalised =
        range.high > range.low ? (static_cast<double>(sum) - range.low) / (range.high - range.low)
                               : 0.0;
    return std::pow(y, exponent) * normalised;
}

/// The midtone transfer function with the midtone m.
double balanced(double v, double m) { return (m - 1.0) * v / ((2.0 * m - 1.0) * v - m); }

/// keys = y rounded to float, y = x or 1 - x when inverted is set (NaN where x is NaN).
void input_keys(std::span<const double> x, bool inverted, std::span<float> keys,
                const ExecutionContext& context) {
    detail::parallel_for(x.size(), samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 keys[i] = static_cast<float>(inverted ? 1.0 - x[i] : x[i]);
                             }
                         });
}

/// keys = the pass's result z (pass_value) rounded to float, NaN where x is NaN.
void result_keys(std::span<const double> x, std::span<const float> sums, bool inverted,
                 const Extremes& range, double exponent, std::span<float> keys,
                 const ExecutionContext& context) {
    detail::parallel_for(
        x.size(), samples_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const double value = x[i];
                const double y = inverted ? 1.0 - value : value;
                keys[i] = std::isnan(value)
                              ? std::numeric_limits<float>::quiet_NaN()
                              : static_cast<float>(pass_value(y, sums[i], range, exponent));
            }
        });
}

/// One iteration on all planes x (in place), with the sums in sums and their extremes, and the
/// midtone of the balance (none for no balance). The lightness mask weights by weights[i % count]
/// (the lightness of the pixel) where weights is not empty and that weight is not NaN, else by
/// the sample's own y.
void iterate(std::span<double> x, std::span<const float> sums, bool inverted,
             const Settings& settings, const Extremes& range, std::optional<double> midtone,
             std::span<const double> weights, std::size_t count, const ExecutionContext& context) {
    const double exponent = 1.0 - settings.overdrive;
    detail::parallel_for(x.size(), samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 const double value = x[i];
                                 if (std::isnan(value)) {
                                     continue;
                                 }
                                 const double y = inverted ? 1.0 - value : value;
                                 double z = pass_value(y, sums[i], range, exponent);
                                 if (midtone) {
                                     z = balanced(z, *midtone);
                                 }
                                 if (settings.lightness_mask) {
                                     double weight = weights.empty() ? y : weights[i % count];
                                     if (std::isnan(weight)) {
                                         weight = y;
                                     }
                                     z = y + weight * (z - y);
                                 }
                                 x[i] = inverted ? 1.0 - z : z;
                             }
                         });
}

// --- Colour ------------------------------------------------------------------------------------

/// The matrix from linear sRGB to XYZ adapted to the D50 white with the Bradford transform, to
/// seven decimals (see the top of this file). Its row sums are the white.
constexpr std::array<std::array<double, 3>, 3> rgb_to_xyz{{
    {0.4360747, 0.3850649, 0.1430804},
    {0.2225045, 0.7168786, 0.0606169},
    {0.0139322, 0.0971045, 0.7141733},
}};

constexpr std::array<double, 3> white_of(const std::array<std::array<double, 3>, 3>& m) {
    return {m[0][0] + m[0][1] + m[0][2], m[1][0] + m[1][1] + m[1][2], m[2][0] + m[2][1] + m[2][2]};
}
constexpr std::array<double, 3> d50_white = white_of(rgb_to_xyz);

/// The inverse of a 3 x 3 matrix by cofactors.
constexpr std::array<std::array<double, 3>, 3>
inverse_of(const std::array<std::array<double, 3>, 3>& m) {
    const double a = m[0][0], b = m[0][1], c = m[0][2];
    const double d = m[1][0], e = m[1][1], f = m[1][2];
    const double g = m[2][0], h = m[2][1], i = m[2][2];
    const double determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    return {{
        {(e * i - f * h) / determinant, (c * h - b * i) / determinant,
         (b * f - c * e) / determinant},
        {(f * g - d * i) / determinant, (a * i - c * g) / determinant,
         (c * d - a * f) / determinant},
        {(d * h - e * g) / determinant, (b * g - a * h) / determinant,
         (a * e - b * d) / determinant},
    }};
}
constexpr std::array<std::array<double, 3>, 3> xyz_to_rgb = inverse_of(rgb_to_xyz);

using Pixel = std::array<double, 3>;

/// CIE L*a*b* (D50) of a pixel of sRGB-encoded samples from 0 to 1.
Pixel to_lab(const Pixel& rgb) {
    const Pixel linear{detail::srgb_decode(rgb[0]), detail::srgb_decode(rgb[1]),
                       detail::srgb_decode(rgb[2])};
    Pixel f{};
    for (std::size_t row = 0; row < 3; ++row) {
        const auto& m = rgb_to_xyz[row];
        const double xyz = m[0] * linear[0] + m[1] * linear[1] + m[2] * linear[2];
        f[row] = detail::lab_f(xyz / d50_white[row]);
    }
    return {116.0 * f[1] - 16.0, 500.0 * (f[0] - f[1]), 200.0 * (f[1] - f[2])};
}

/// The pixel of sRGB-encoded samples of a CIE L*a*b* (D50) colour, clipped to 0..1.
Pixel from_lab(const Pixel& lab) {
    const double fy = (lab[0] + 16.0) / 116.0;
    const Pixel xyz{detail::lab_f_inverse(fy + lab[1] / 500.0) * d50_white[0],
                    detail::lab_f_inverse(fy) * d50_white[1],
                    detail::lab_f_inverse(fy - lab[2] / 200.0) * d50_white[2]};
    Pixel rgb{};
    for (std::size_t row = 0; row < 3; ++row) {
        const auto& m = xyz_to_rgb[row];
        const double linear = m[0] * xyz[0] + m[1] * xyz[1] + m[2] * xyz[2];
        rgb[row] = std::clamp(detail::srgb_encode(linear), 0.0, 1.0);
    }
    return rgb;
}

/// The HSL lightness of a pixel.
double hsl_lightness(const Pixel& rgb) {
    return (std::max({rgb[0], rgb[1], rgb[2]}) + std::min({rgb[0], rgb[1], rgb[2]})) / 2.0;
}

/// The pixel with the HSL lightness replaced, its HSL hue and saturation kept, clipped to 0..1.
Pixel with_hsl_lightness(const Pixel& rgb, double lightness) {
    const double high = std::max({rgb[0], rgb[1], rgb[2]});
    const double low = std::min({rgb[0], rgb[1], rgb[2]});
    const double old = (high + low) / 2.0;
    const double range = high - low;
    constexpr double tiny = 1e-30;
    double saturation = 0.0;
    if (range > 0.0) {
        saturation = old <= 0.5 ? range / std::max(high + low, tiny)
                                : range / std::max(2.0 - high - low, tiny);
    }
    const double new_high = lightness <= 0.5 ? lightness * (1.0 + saturation)
                                             : lightness + saturation - lightness * saturation;
    const double new_low = 2.0 * lightness - new_high;
    Pixel result{};
    for (std::size_t c = 0; c < 3; ++c) {
        // Each channel keeps its place between the darkest and the brightest: the hue stays.
        const double place = range > 0.0 ? (rgb[c] - low) / range : 0.0;
        result[c] = std::clamp(new_low + place * (new_high - new_low), 0.0, 1.0);
    }
    return result;
}

/// A pixel whose brightest and darkest samples are no further apart than this has no hue: 2^-20,
/// a sixteenth of a step of a 16-bit image and sixteen steps of a 32-bit float just below 1. The
/// samples are compared rather than a* and b*, because their difference is the same bit for bit
/// on a GPU device (dynamic_range_compression_image.comp has the same number).
constexpr double hueless_range = 0x1p-20;

/// From this distance on a pixel keeps the whole chroma: 2^-8, 256 steps of a 16-bit image and a
/// little less than one step of an 8-bit image. There an error of one 16-bit step in a sample turns
/// the hue by less than half a degree, and noise of 16 such steps by 3 degrees in the median.
constexpr double full_hue_range = 0x1p-8;

/// The share of the chroma that a pixel keeps whose brightest and darkest samples are range apart:
/// t^2 (3 - 2 t), t the place of range between hueless_range and full_hue_range.
double hue_weight(double range) {
    const double t =
        std::clamp((range - hueless_range) / (full_hue_range - hueless_range), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The pixel result with the hue angle of CIE LCh of before, its chroma multiplied by the
/// hue_weight of before, clipped to 0..1.
Pixel with_hue_of(const Pixel& before, const Pixel& result) {
    const Pixel to = to_lab(result);
    const auto [low, high] = std::minmax({before[0], before[1], before[2]});
    if (high - low <= hueless_range) {
        return from_lab({to[0], 0.0, 0.0});
    }
    const Pixel from = to_lab(before);
    const double chroma = hue_weight(high - low) * std::hypot(to[1], to[2]);
    const double hue = std::atan2(from[2], from[1]);
    return from_lab({to[0], chroma * std::cos(hue), chroma * std::sin(hue)});
}

/// Whether the lightness mask weights by the lightness of the pixel: in the RGB mode of a colour
/// image (three planes). Otherwise each sample weights by its own y, which for the one plane of
/// the Lightness and Intensity modes is that lightness or intensity.
bool lightness_weighted(Colour colour, std::size_t planes, const Settings& settings) {
    return settings.lightness_mask && colour == Colour::channels && planes == 3;
}

/// The weights of the lightness mask for the three planes x of red, green and blue: for each pixel
/// L* / 100 of the pass's input y = x or 1 - x (inverted), as the Lightness mode takes it; NaN
/// where a sample of the pixel is NaN (those samples then weight by their own y).
void lightness_weights(std::span<const double> x, bool inverted, std::size_t count,
                       std::span<double> weights, const ExecutionContext& context) {
    detail::parallel_for(count, samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 Pixel y{};
                                 bool complete = true;
                                 for (std::size_t c = 0; c < 3; ++c) {
                                     const double value = x[c * count + i];
                                     complete = complete && !std::isnan(value);
                                     y[c] = inverted ? 1.0 - value : value;
                                 }
                                 weights[i] = complete ? to_lab(y)[0] / 100.0
                                                       : std::numeric_limits<double>::quiet_NaN();
                             }
                         });
}

// --- The process -------------------------------------------------------------------------------

/// A sample clipped to 0..1, or NaN if it is not finite.
double clipped(float sample) {
    return std::isfinite(sample) ? std::clamp(static_cast<double>(sample), 0.0, 1.0)
                                 : std::numeric_limits<double>::quiet_NaN();
}

/// The input as the process sees it: clipped to 0..1, and the plane treated.
class Source {
  public:
    Source(const Image& image, Colour colour) : image_(image), colour_(colour) {}

    /// The number of planes treated.
    [[nodiscard]] std::size_t planes() const {
        return colour_ == Colour::channels ? image_.channels() : 1;
    }

    /// The pixel i of a three-channel image, clipped; NaN in all three if a sample is not
    /// finite.
    [[nodiscard]] Pixel pixel(std::size_t i) const {
        const Pixel rgb{clipped(image_.plane(0)[i]), clipped(image_.plane(1)[i]),
                        clipped(image_.plane(2)[i])};
        if (std::isnan(rgb[0]) || std::isnan(rgb[1]) || std::isnan(rgb[2])) {
            constexpr double nan = std::numeric_limits<double>::quiet_NaN();
            return {nan, nan, nan};
        }
        return rgb;
    }

    /// Sample i of plane p as it is treated: NaN where it takes no part.
    [[nodiscard]] double sample(std::size_t p, std::size_t i) const {
        switch (colour_) {
        case Colour::channels:
            return clipped(image_.plane(p)[i]);
        case Colour::lightness: {
            const Pixel rgb = pixel(i);
            return std::isnan(rgb[0]) ? rgb[0] : to_lab(rgb)[0] / 100.0;
        }
        case Colour::intensity: {
            const Pixel rgb = pixel(i);
            return std::isnan(rgb[0]) ? rgb[0] : hsl_lightness(rgb);
        }
        }
        return std::numeric_limits<double>::quiet_NaN();
    }

  private:
    const Image& image_;
    Colour colour_;
};

/// The median of the finite samples, after rounding to float (statistics_range.h).
double median(std::span<float> rounded, const ExecutionContext& context) {
    return detail::range_statistics(rounded, -std::numeric_limits<float>::max(),
                                    std::numeric_limits<float>::max(), context)
        .median;
}

Settings settings_from(const ParameterSet& parameters) {
    Settings settings;
    settings.layers = static_cast<std::size_t>(parameters.integer("layers"));
    settings.smoothing =
        parameters.choice("smoothing") == options::median ? Smoothing::median : Smoothing::wavelet;
    settings.iterations = static_cast<std::size_t>(parameters.integer("iterations"));
    settings.inverted_iterations = parameters.boolean("inverted_iterations");
    settings.overdrive = parameters.real("overdrive");
    settings.lightness_mask = parameters.boolean("lightness_mask");
    const std::string& midtones = parameters.choice("midtones");
    settings.midtones = midtones == options::automatic ? Midtones::automatic
                        : midtones == options::manual  ? Midtones::manual
                                                       : Midtones::none;
    settings.midtone = parameters.real("midtones_balance");
    settings.fine_ringing = parameters.real("fine_ringing");
    settings.broad_ringing = parameters.real("broad_ringing");
    settings.amount = parameters.real("amount");
    return settings;
}

// --- The sums on the CPU or on a GPU device ----------------------------------------------------

/// Computes the sums J of one plane after the other, as detail_sums describes.
class Sums {
  public:
    Sums() = default;
    virtual ~Sums() = default;
    Sums(const Sums&) = delete;
    Sums& operator=(const Sums&) = delete;
    Sums(Sums&&) = delete;
    Sums& operator=(Sums&&) = delete;

    /// detail_sums for the plane x, with the size and the layers the object was made for.
    virtual void compute(std::span<const double> x, bool inverted, std::span<float> target,
                         const ExecutionContext& context) = 0;

    /// coarse_sums for the input plane y and the result plane x.
    virtual void coarse(std::span<const double> y, std::span<const double> x,
                        std::span<float> target, const ExecutionContext& context) = 0;
};

/// The sums on the CPU: the reference, with the wavelet or the median smoothing. With medians, a
/// device's part in the medians that it takes, if it is not null (it must outlive the object).
class ProcessorSums final : public Sums {
  public:
    ProcessorSums(Size size, std::size_t layers, Smoothing smoothing,
                  detail::DeviceMedian* medians = nullptr)
        : size_(size), layers_(layers), smoothing_(smoothing), medians_(medians) {}

    void compute(std::span<const double> x, bool inverted, std::span<float> target,
                 const ExecutionContext& context) override {
        if (smoothing_ == Smoothing::median) {
            median_detail_sums(x, inverted, size_, layers_, medians_, scratch_, target, context);
        } else {
            detail_sums(x, inverted, size_, layers_, scratch_, target, context);
        }
    }

    void coarse(std::span<const double> y, std::span<const double> x, std::span<float> target,
                const ExecutionContext& context) override {
        if (smoothing_ == Smoothing::median) {
            median_coarse_sums(y, x, size_, layers_, medians_, scratch_, target, context);
        } else {
            coarse_sums(y, x, size_, layers_, scratch_, target, context);
        }
    }

  private:
    Size size_;
    std::size_t layers_;
    Smoothing smoothing_;
    detail::DeviceMedian* medians_;
    Scratch scratch_;
};

/// Writes doubles to a buffer of a device as their two 32-bit words, low word first.
void write_doubles(GpuBuffer& buffer, std::span<const double> values) {
    const auto* bytes = reinterpret_cast<const std::byte*>(values.data());
    detail::write_buffer(
        buffer, 0, 2 * values.size(), [bytes](std::size_t first, std::span<float> part) {
            std::memcpy(part.data(), bytes + first * sizeof(float), part.size_bytes());
        });
}

/// Reads them back.
void read_doubles(const GpuBuffer& buffer, std::span<double> values) {
    auto* bytes = reinterpret_cast<std::byte*>(values.data());
    detail::read_buffer(
        buffer, 0, 2 * values.size(), [bytes](std::size_t first, std::span<const float> part) {
            std::memcpy(bytes + first * sizeof(float), part.data(), part.size_bytes());
        });
}

/// The operations of dynamic_range_compression.comp.
enum class Operation : std::uint32_t {
    start,
    columns,
    rows,
    normalise,
    term,
    finish,
    copy,
    accumulate,
    contrast,
    wide
};

/// The kernel's parameters, member for member as in dynamic_range_compression.comp.
struct KernelParameters {
    std::uint32_t operation = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t spacing = 0;
    std::uint32_t inverted = 0;
    std::uint32_t masked = 0;
    std::uint32_t origin_x = 0;
    std::uint32_t origin_y = 0;
};

/// Invocations per work group of the kernels, along the rows.
constexpr std::uint32_t group_width = 64;

/// The smoothing of one plane after the other on a GPU device, with dynamic_range_compression.comp:
/// four planes of doubles of the image's size (the distance c_j, the smoothed c_{j+1}, the result
/// of the column pass, and J), and two more (the weights and their smoothing) for planes in which
/// samples take no part. The sums are those of detail_sums bit for bit (see the kernel). With
/// the median smoothing they are those of median_detail_sums, the medians computed by
/// multiscale/median_device.h between the same planes; every sample must take part then.
class DeviceSmoothing {
  public:
    /// masks: whether some plane may have NaN in x (then the buffers for the weights are made).
    /// medians: the number of median scales of the run (median_steps), 0 for the wavelets.
    DeviceSmoothing(GpuDevice& device, Size size, std::size_t layers, bool masks,
                    std::size_t medians)
        : device_(device), size_(size), layers_(layers),
          kernel_(detail::create_tile_kernel(device, "dynamic_range_compression",
                                             kernels::dynamic_range_compression)),
          distance_(plane()), smoothed_(plane()), between_(plane()), sum_(plane()) {
        if (masks) {
            weights_.emplace(plane());
            weight_sums_.emplace(plane());
        }
        if (medians != 0) {
            medians_.emplace(device, detail::PlaneSize{size.width, size.height},
                             detail::median_scale_radius(medians - 1));
        }
    }

    /// The number of planes that sums leaves free until the next call of copy_from, sums or
    /// coarse.
    static constexpr std::size_t free_planes = 4;

    /// Free plane k (below free_planes), large enough for a float of every sample.
    [[nodiscard]] GpuBuffer& free_plane(std::size_t k) {
        const std::array<GpuBuffer*, free_planes> all{&distance_, &smoothed_, &between_, &sum_};
        return *all.at(k);
    }

    /// The plane of doubles that takes x before sums; it changes with every call of sums.
    [[nodiscard]] GpuBuffer& input() noexcept { return distance_; }
    /// A plane that sums leaves free, large enough for the sums as floats.
    [[nodiscard]] GpuBuffer& spare() noexcept { return between_; }

    /// Copies x, a plane of doubles on the device, into input().
    void copy_from(GpuBuffer& x) { run(Operation::copy, parameters(), distance_, x, x); }

    /// The sums J of the plane x in input(), as detail_sums computes them, rounded to float into
    /// result: a float for every sample, also for those that take no part. masked: whether x has
    /// NaN. Checks for cancellation and reports progress.
    void sums(bool inverted, bool masked, GpuBuffer& result, const ExecutionContext& context) {
        check_masks(masked);
        KernelParameters values = parameters();
        values.inverted = inverted ? 1 : 0;
        values.masked = masked ? 1 : 0;
        run(Operation::start, values, distance_, sum_, masked ? *weights_ : sum_);
        for (std::size_t j = 0; j < layers_; ++j) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (!medians_ && !kernel_fits(j, size_)) {
                run(Operation::wide, values, distance_, smoothed_, sum_);
            } else {
                smooth(j, layers_, values, context);
                run(Operation::term, values, distance_, smoothed_, sum_);
            }
            std::swap(distance_, smoothed_);
            finished(medians_ ? median_share(j + 1, layers_)
                              : static_cast<double>(j + 1) / static_cast<double>(layers_ + 1),
                     context);
        }
        run(Operation::finish, values, sum_, result, result);
        finished(1.0, context);
    }

    /// The sum c_first + ... + c_last of coarse_sums (with medians: of median_coarse_sums) for
    /// the plane y in input(), left in sum():
    /// a double for every sample. masked: whether y has NaN. Checks for cancellation and reports
    /// progress.
    void coarse(bool masked, const ExecutionContext& context) {
        check_masks(masked);
        KernelParameters values = parameters();
        values.masked = masked ? 1 : 0;
        run(Operation::start, values, distance_, sum_, masked ? *weights_ : sum_);
        // Medians have every level, whatever the size of the plane.
        const CoarseLevels levels = medians_
                                        ? CoarseLevels{.first = layers_ - 1, .last = layers_ + 1}
                                        : coarse_levels(size_, layers_);
        const std::size_t steps = levels.any() ? levels.last : 0;
        for (std::size_t j = 0; j < steps; ++j) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            smooth(j, steps, values, context);
            if (j + 1 >= levels.first) {
                run(Operation::accumulate, values, smoothed_, sum_, sum_);
            }
            std::swap(distance_, smoothed_);
            finished(medians_ ? median_share(j + 1, steps)
                              : static_cast<double>(j + 1) / static_cast<double>(steps),
                     context);
        }
        finished(1.0, context);
    }

    /// The doubles that coarse leaves.
    [[nodiscard]] GpuBuffer& sum() noexcept { return sum_; }

    /// target (floats) = 3 x + sum() rounded to float where x (doubles) is not NaN, as
    /// coarse_sums writes it.
    void contrast(GpuBuffer& x, GpuBuffer& target) {
        run(Operation::contrast, parameters(), sum_, x, target);
    }

  private:
    [[nodiscard]] GpuBuffer plane() { return device_.create_buffer(2 * size_.count()); }

    void check_masks(bool masked) const {
        if (masked && (!weights_ || medians_)) {
            throw std::logic_error("dynamic_range_compression: no way to leave samples out");
        }
    }

    /// c_{j+1} from c_j: distance_ smoothed at the scale j, of steps, into smoothed_, as
    /// smoothing_step or median_step computes it.
    void smooth(std::size_t j, std::size_t steps, KernelParameters& values,
                const ExecutionContext& context) {
        if (medians_) {
            find_medians(detail::median_scale_radius(j),
                         context.part(median_share(j, steps), median_share(j + 1, steps)));
            return;
        }
        values.spacing = std::uint32_t{1} << j;
        run(Operation::columns, values, distance_, between_, between_);
        run(Operation::rows, values, between_, smoothed_, smoothed_);
        if (values.masked != 0) {
            run(Operation::columns, values, *weights_, between_, between_);
            run(Operation::rows, values, between_, *weight_sums_, *weight_sums_);
            run(Operation::normalise, values, smoothed_, *weights_, *weight_sums_);
        }
    }

    /// The median scale of distance_ into smoothed_. A radius beyond those of the device is
    /// computed on the CPU; so is a scale the device gives up, which context is told, and the
    /// progress the device reported stands then.
    void find_medians(std::size_t radius, const ExecutionContext& context) {
        if (medians_->scale(distance_, radius, smoothed_, context)) {
            return;
        }
        const bool given_up = detail::DevicePlaneMedian::takes(radius);
        if (given_up) {
            context.report_processor();
        }
        const detail::PlaneSize size{size_.width, size_.height};
        Plane source(size_.count());
        Plane target(size_.count());
        read_doubles(distance_, source);
        detail::median_scale(source, size, radius, target,
                             detail::median_scratch_bytes(size, radius, median_bytes_per_pixel,
                                                          context.thread_count()),
                             given_up ? context.part(1.0, 1.0) : context,
                             detail::MedianDiscs::two_mean);
        write_doubles(smoothed_, target);
    }

    [[nodiscard]] KernelParameters parameters() const {
        KernelParameters values;
        values.width = static_cast<std::uint32_t>(size_.width);
        values.height = static_cast<std::uint32_t>(size_.height);
        return values;
    }

    /// One operation over the whole plane, in as many runs as the device's limits on the
    /// number of work groups require. They are submitted without waiting for them, which would
    /// take longer than the runs themselves on small images; finished waits.
    void run(Operation operation, KernelParameters parameters, GpuBuffer& first, GpuBuffer& second,
             GpuBuffer& third) const {
        parameters.operation = static_cast<std::uint32_t>(operation);
        const std::array<std::uint32_t, 3> limit = device_.info().max_work_groups;
        const std::uint32_t columns = gpu_group_count(size_.width, group_width);
        const auto rows = static_cast<std::uint32_t>(size_.height);
        for (std::uint32_t y = 0; y < rows; y += limit[1]) {
            for (std::uint32_t x = 0; x < columns; x += limit[0]) {
                parameters.origin_x = x * group_width;
                parameters.origin_y = y;
                const std::array<GpuBuffer*, 3> buffers{&first, &second, &third};
                detail::submit_kernel(kernel_, buffers, gpu_parameter_bytes(parameters),
                                      GpuWorkGroups{.x = std::min(limit[0], columns - x),
                                                    .y = std::min(limit[1], rows - y),
                                                    .z = 1});
            }
        }
    }

    /// Waits for the runs submitted and reports the progress they make: so the progress is that
    /// of the device, and a cancelled process waits for few runs.
    void finished(double fraction, const ExecutionContext& context) const {
        detail::finish_device_work(kernel_);
        context.report_progress(fraction);
    }

    GpuDevice& device_;
    Size size_;
    std::size_t layers_;
    GpuKernel kernel_;
    GpuBuffer distance_;
    GpuBuffer smoothed_;
    GpuBuffer between_;
    GpuBuffer sum_;
    std::optional<GpuBuffer> weights_;
    std::optional<GpuBuffer> weight_sums_;
    std::optional<detail::DevicePlaneMedian> medians_;
};

/// The sums on a GPU device, one plane at a time: the plane x goes to the device in double
/// precision, the sums J come back as floats. The result is that of ProcessorSums, bit for bit.
/// Without masks the device has no way to leave samples out, but a pass can make some NaN where the
/// input had a value: with the midtones balance a white or black sample can end a rounding error
/// outside 0 to 1, so that the next pass has a y below 0, which has no power, and a midtone
/// rounded to 1 has no curve. The CPU computes the sums of such a plane.
class DeviceSums final : public Sums {
  public:
    /// masks and medians as for DeviceSmoothing.
    DeviceSums(GpuDevice& device, Size size, std::size_t layers, bool masks, std::size_t medians)
        : size_(size), smoothing_(device, size, layers, masks, medians) {
        if (!masks) {
            processor_.emplace(size, layers, medians != 0 ? Smoothing::median : Smoothing::wavelet);
        }
    }

    void compute(std::span<const double> x, bool inverted, std::span<float> target,
                 const ExecutionContext& context) override {
        const std::size_t count = size_.count();
        const bool masked = upload(x, context);
        if (masked && processor_) {
            context.report_processor();
            processor_->compute(x, inverted, target, context);
            return;
        }
        smoothing_.sums(inverted, masked, smoothing_.spare(), context);
        detail::read_buffer(
            smoothing_.spare(), 0, count, [target](std::size_t first, std::span<const float> part) {
                std::copy(part.begin(), part.end(), target.subspan(first, part.size()).begin());
            });
    }

    /// The smoothings on the device; their sum comes back in double precision, and A is
    /// computed from it as coarse_sums computes it.
    void coarse(std::span<const double> y, std::span<const double> x, std::span<float> target,
                const ExecutionContext& context) override {
        const std::size_t count = size_.count();
        const bool masked = upload(y, context);
        if (masked && processor_) {
            context.report_processor();
            processor_->coarse(y, x, target, context);
            return;
        }
        smoothing_.coarse(masked, context);
        sum_.resize(count);
        read_doubles(smoothing_.sum(), sum_);
        const std::span<const double> sum = sum_;
        detail::parallel_for(count, samples_per_block, quiet(context),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (!std::isnan(x[i])) {
                                         target[i] = static_cast<float>(3.0 * x[i] + sum[i]);
                                     }
                                 }
                             });
    }

  private:
    /// Puts the plane into the input of the smoothing; returns whether some sample takes no
    /// part, as detail_sums finds it; without buffers for the weights, whether one is not finite.
    bool upload(std::span<const double> plane, const ExecutionContext& context) {
        const std::size_t count = size_.count();
        const std::size_t blocks = (count + samples_per_block - 1) / samples_per_block;
        std::vector<std::uint8_t> special(blocks, 0);
        detail::parallel_for(
            count, samples_per_block, quiet(context), [&](std::size_t begin, std::size_t end) {
                const std::span<const double> part = plane.subspan(begin, end - begin);
                const bool any = std::any_of(part.begin(), part.end(), [this](double v) {
                    return processor_ ? !std::isfinite(v) : std::isnan(v);
                });
                special[begin / samples_per_block] = any ? 1 : 0;
            });
        write_doubles(smoothing_.input(), plane);
        return std::any_of(special.begin(), special.end(), [](std::uint8_t s) { return s != 0; });
    }

    Size size_;
    DeviceSmoothing smoothing_;
    /// For the planes with samples to leave out; none where the device can do it (masks).
    std::optional<ProcessorSums> processor_;
    Plane sum_;
};

// --- The process -------------------------------------------------------------------------------

/// How an image is treated: its colour mode, preserve hue, and the number of planes x.
struct Treatment {
    Colour colour = Colour::channels;
    bool preserve_hue = false;
    std::size_t planes = 1;
};

Treatment treatment_of(const Image& input, const ParameterSet& parameters) {
    Treatment treatment;
    const std::size_t channels = input.channels();
    if (channels == 3) {
        const std::string& choice = parameters.choice("colour");
        treatment.colour = choice == options::lightness   ? Colour::lightness
                           : choice == options::intensity ? Colour::intensity
                                                          : Colour::channels;
    }
    treatment.preserve_hue =
        channels == 3 && treatment.colour == Colour::channels && parameters.boolean("preserve_hue");
    treatment.planes = treatment.colour == Colour::channels ? channels : 1;
    return treatment;
}

/// The midtone of the automatic balance from the medians of the result and of the input, or none
/// unless both lie strictly between 0 and 1 (NaN, for no sample, fails as well).
std::optional<double> automatic_midtone(double after, double before) {
    if (after > 0.0 && after < 1.0 && before > 0.0 && before < 1.0) {
        return detail::midtone_for(after, before);
    }
    return std::nullopt;
}

// --- The ringing corrections -------------------------------------------------------------------

/// The value at rank n / 2 of the n finite samples, the upper of the two middle values for an
/// even n; NaN if none is finite.
double upper_median(std::span<const float> keys, const ExecutionContext& context) {
    const std::size_t n = detail::finite_count(keys, context);
    return n == 0 ? std::numeric_limits<double>::quiet_NaN()
                  : detail::finite_sample_at_rank(keys, n, n / 2, context);
}

/// keys = x rounded to float (NaN where x is NaN), and the extremes of the samples that take part.
Extremes rounded_extremes(std::span<const double> x, std::span<float> keys,
                          const ExecutionContext& context) {
    detail::parallel_for(x.size(), samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 keys[k] = static_cast<float>(x[k]);
                             }
                         });
    return extremes(x, keys, context);
}

/// Brings x back into 0..1 if a correction took it out: if its least sample (rounded to float,
/// as all the extremes here) is below 0 or its greatest above 1, x is scaled linearly from those
/// to 0..1, over all planes together, and clipped to 0..1 against the rounding.
void into_range(std::span<double> x, std::span<float> keys, const ExecutionContext& context) {
    const Extremes range = rounded_extremes(x, keys, quiet(context));
    if (!(range.low < 0.0 || range.high > 1.0)) {
        return;
    }
    const bool spread = range.high > range.low;
    detail::parallel_for(
        x.size(), samples_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t k = begin; k < end; ++k) {
                if (!std::isnan(x[k])) {
                    const double v = spread ? (x[k] - range.low) / (range.high - range.low) : x[k];
                    x[k] = std::clamp(v, 0.0, 1.0);
                }
            }
        });
}

/// The fine ringing correction on x in place, with keys (as many floats as x) to work in.
void correct_fine(std::span<double> x, const Source& source, std::size_t count, double strength,
                  std::span<float> keys, const ExecutionContext& context) {
    const ExecutionContext silent = quiet(context);
    const Extremes result = rounded_extremes(x, keys, silent);
    if (result.low > result.high) {
        return;
    }
    const double offset = result.low + fine_offset;
    const auto ratio = [&](std::size_t k) {
        return (x[k] + offset) / (source.sample(k / count, k % count) + offset);
    };
    detail::parallel_for(x.size(), samples_per_block, silent,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 keys[k] = static_cast<float>(ratio(k));
                             }
                         });
    const Extremes ratios = extremes(x, keys, silent);
    if (!(ratios.high > ratios.low)) {
        return;
    }
    const auto spread = [&](std::size_t k) {
        return (ratio(k) - ratios.low) / (ratios.high - ratios.low);
    };
    detail::parallel_for(x.size(), samples_per_block, silent,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 keys[k] = static_cast<float>(spread(k));
                             }
                         });
    std::vector<double> centre(x.size() / count);
    for (std::size_t p = 0; p < centre.size(); ++p) {
        centre[p] = upper_median(keys.subspan(p * count, count), silent);
    }
    detail::parallel_for(x.size(), samples_per_block, context.part(0.0, 0.9),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 if (!std::isnan(x[k])) {
                                     x[k] = x[k] - strength * (spread(k) - centre[k / count]);
                                 }
                             }
                         });
    into_range(x, keys, context.part(0.9, 1.0));
}

/// The broad ringing correction on x in place, with the smoothings of sums and keys (as many
/// floats as x) to work in.
void correct_broad(std::span<double> x, const Source& source, std::size_t count, double amount,
                   Sums& sums, std::span<float> keys, const ExecutionContext& context) {
    const ExecutionContext silent = quiet(context);
    const std::size_t planes = x.size() / count;
    Plane y(count);
    for (std::size_t p = 0; p < planes; ++p) {
        detail::parallel_for(count, samples_per_block, silent,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     y[i] = source.sample(p, i);
                                 }
                             });
        const double from = 0.9 * static_cast<double>(p) / static_cast<double>(planes);
        sums.coarse(y, x.subspan(p * count, count), keys.subspan(p * count, count),
                    context.part(from, from + 0.9 / static_cast<double>(planes)));
    }
    const Extremes range = extremes(x, keys, silent);
    if (range.low > range.high) {
        return;
    }
    const bool spread = range.high > range.low;
    detail::parallel_for(
        x.size(), samples_per_block, silent, [&](std::size_t begin, std::size_t end) {
            for (std::size_t k = begin; k < end; ++k) {
                if (!std::isnan(x[k])) {
                    const double below = spread ? 1.0 - (static_cast<double>(keys[k]) - range.low) /
                                                            (range.high - range.low)
                                                : 1.0;
                    x[k] = x[k] + amount * below;
                }
            }
        });
    into_range(x, keys, context.part(0.9, 1.0));
}

/// The result, with the sums computed by sums.
Image compressed(const Image& input, const ParameterSet& parameters, Sums& sums,
                 const ExecutionContext& context) {
    const Settings settings = settings_from(parameters);
    const std::size_t channels = input.channels();
    const Treatment treatment = treatment_of(input, parameters);
    const Colour colour = treatment.colour;
    const bool preserve_hue = treatment.preserve_hue;
    const Source source(input, colour);
    const Size size{.width = input.width(), .height = input.height()};
    const std::size_t count = size.count();
    const std::size_t planes = source.planes();

    constexpr double prepared = 0.02;
    const double iterated = settings.corrects() ? 0.78 : 0.96;
    const double corrected = settings.corrects() ? 0.96 : iterated;

    // The planes treated, x, in double precision.
    Plane x(planes * count);
    detail::parallel_for(planes * count, samples_per_block, context.part(0.0, prepared),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 x[k] = source.sample(k / count, k % count);
                             }
                         });

    // The sums J are kept in the planes of the result until it is written.
    Image output = Image::uninitialized(input.width(), input.height(), channels);
    output.metadata() = input.metadata();
    const std::span<float> held = output.samples().first(planes * count);
    {
        // The keys of the pass's results for the automatic balance (J is in held).
        std::vector<float> keys(settings.midtones == Midtones::automatic ? planes * count : 0);
        // The weights of the lightness mask where it weights by the pixel's lightness.
        std::vector<double> weights(lightness_weighted(colour, planes, settings) ? count : 0);
        const double exponent = 1.0 - settings.overdrive;
        const double each = (iterated - prepared) / static_cast<double>(settings.iterations);
        for (std::size_t k = 0; k < settings.iterations; ++k) {
            const bool inverted = settings.inverted_iterations && k % 2 == 1;
            const double begin = prepared + each * static_cast<double>(k);
            const double sums_end = begin + each * 0.92;
            const double per_plane = (sums_end - begin) / static_cast<double>(planes);
            const ExecutionContext silent = quiet(context);
            // The median of the pass's input y, over all planes, before held takes J.
            double before = std::numeric_limits<double>::quiet_NaN();
            if (settings.midtones == Midtones::automatic) {
                input_keys(x, inverted, held, silent);
                before = median(held, silent);
            }
            for (std::size_t p = 0; p < planes; ++p) {
                const double from = begin + per_plane * static_cast<double>(p);
                sums.compute(std::span<const double>(x).subspan(p * count, count), inverted,
                             held.subspan(p * count, count), context.part(from, from + per_plane));
            }
            const Extremes range = extremes(x, held, silent);
            // The midtone of the balance of this pass; none for no balance.
            std::optional<double> midtone;
            if (settings.midtones == Midtones::manual) {
                midtone = settings.midtone;
            } else if (settings.midtones == Midtones::automatic) {
                result_keys(x, held, inverted, range, exponent, keys, silent);
                midtone = automatic_midtone(median(keys, silent), before);
            }
            if (!weights.empty()) {
                lightness_weights(x, inverted, count, weights, silent);
            }
            iterate(x, held, inverted, settings, range, midtone, weights, count,
                    context.part(sums_end, begin + each));
        }
    }

    if (settings.corrects()) {
        const double middle = (iterated + corrected) / 2;
        if (settings.fine_ringing > 0.0) {
            correct_fine(x, source, count, fine_gain * settings.fine_ringing, held,
                         context.part(iterated, middle));
        }
        if (settings.broad_ringing > 0.0) {
            correct_broad(x, source, count, settings.broad_ringing, sums, held,
                          context.part(middle, corrected));
        }
    }
    // The value of a treated sample v whose input was base, after the amount.
    const auto finished = [&](double v, double base) {
        return settings.amount * v + (1.0 - settings.amount) * base;
    };

    detail::parallel_for(count, samples_per_block, context.part(corrected, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 if (colour != Colour::channels) {
                                     const double v = x[i];
                                     if (std::isnan(v)) {
                                         for (std::size_t c = 0; c < 3; ++c) {
                                             output.plane(c)[i] = input.plane(c)[i];
                                         }
                                         continue;
                                     }
                                     const Pixel rgb = source.pixel(i);
                                     const double treated = finished(v, source.sample(0, i));
                                     Pixel result{};
                                     if (colour == Colour::lightness) {
                                         Pixel lab = to_lab(rgb);
                                         lab[0] = 100.0 * treated;
                                         result = from_lab(lab);
                                     } else {
                                         result = with_hsl_lightness(rgb, treated);
                                     }
                                     for (std::size_t c = 0; c < 3; ++c) {
                                         output.plane(c)[i] = static_cast<float>(result[c]);
                                     }
                                     continue;
                                 }
                                 bool complete = true;
                                 Pixel result{};
                                 for (std::size_t c = 0; c < channels; ++c) {
                                     const double v = x[c * count + i];
                                     if (std::isnan(v)) {
                                         output.plane(c)[i] = input.plane(c)[i];
                                         complete = false;
                                         continue;
                                     }
                                     const double treated = finished(v, source.sample(c, i));
                                     if (c < 3) {
                                         result[c] = treated;
                                     }
                                     output.plane(c)[i] = static_cast<float>(treated);
                                 }
                                 if (preserve_hue && complete) {
                                     result = with_hue_of(source.pixel(i), result);
                                     for (std::size_t c = 0; c < 3; ++c) {
                                         output.plane(c)[i] = static_cast<float>(result[c]);
                                     }
                                 }
                             }
                         });
    return output;
}

/// Whether the image has a NaN or infinite sample, which makes samples of x NaN.
bool has_special_values(const Image& image, const ExecutionContext& context) {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        if (!detail::all_finite(image.plane(c), context)) {
            return true;
        }
    }
    return false;
}

// --- The whole process on a GPU device ---------------------------------------------------------

/// For each plane x, whether it has NaN: where a sample of the input (in a colour mode: of the
/// pixel) is not finite.
std::vector<bool> planes_with_special_values(const Image& input, const Treatment& treatment,
                                             const ExecutionContext& context) {
    std::vector<bool> special(input.channels());
    for (std::size_t c = 0; c < input.channels(); ++c) {
        special[c] = !detail::all_finite(input.plane(c), context);
    }
    if (treatment.colour == Colour::channels) {
        return special;
    }
    return {std::any_of(special.begin(), special.end(), [](bool s) { return s; })};
}

/// The operations of dynamic_range_compression_image.comp.
enum class ImageOperation : std::uint32_t {
    prepare,
    keys,
    clear,
    extremes,
    pass,
    finish,
    results,
    ratio,
    spread,
    fine,
    broad,
    stretch,
    weights
};

/// That kernel's parameters, member for member; a double as its low and its high word.
struct ImageParameters {
    std::uint32_t count = 0;
    std::uint32_t inverted = 0;
    std::uint32_t balanced = 0;
    std::uint32_t exponent_low = 0;
    std::uint32_t exponent_high = 0;
    std::uint32_t midtone_low = 0;
    std::uint32_t midtone_high = 0;
    std::uint32_t amount_low = 0;
    std::uint32_t amount_high = 0;
    std::uint32_t offset_low = 0;
    std::uint32_t offset_high = 0;
    std::uint32_t strength_low = 0;
    std::uint32_t strength_high = 0;
    std::uint32_t centre_low = 0;
    std::uint32_t centre_high = 0;
};

/// The value of a key of the extremes (the order of gpu/median.comp).
double key_value(std::uint32_t key) {
    const std::uint32_t bits = (key & 0x80000000U) != 0 ? (key & 0x7FFFFFFFU) : ~key;
    return static_cast<double>(std::bit_cast<float>(bits));
}

void set_double(std::uint32_t& low, std::uint32_t& high, double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    low = static_cast<std::uint32_t>(bits & 0xFFFFFFFFU);
    high = static_cast<std::uint32_t>(bits >> 32U);
}

/// The constants of the colour spaces in the order of the kernel's constant numbers, computed as
/// the functions of the CPU compute them (channels/lightness.h, with_hsl_lightness).
std::vector<double> colour_constants() {
    std::vector<double> constants;
    for (const auto& row : rgb_to_xyz) {
        constants.insert(constants.end(), row.begin(), row.end());
    }
    for (const auto& row : xyz_to_rgb) {
        constants.insert(constants.end(), row.begin(), row.end());
    }
    constants.insert(constants.end(), d50_white.begin(), d50_white.end());
    using detail::lab_delta;
    constants.push_back(lab_delta);
    constants.push_back(lab_delta * lab_delta * lab_delta);
    constants.push_back(3.0 * lab_delta * lab_delta);
    constants.push_back(4.0 / 29.0);
    constants.push_back(0.04045);
    constants.push_back(12.92);
    constants.push_back(0.055);
    constants.push_back(1.055);
    constants.push_back(2.4);
    constants.push_back(1.0 / 2.4);
    constants.push_back(0.0031308);
    constants.push_back(1e-30);
    return constants;
}

/// Words of the values buffer before the constants: the least and the greatest key of J.
constexpr std::size_t extremes_words = 2;

/// The process with the whole image on a GPU device: it goes there once and its result comes
/// back once. dynamic_range_compression_image.comp does what compressed does on the CPU, with
/// DeviceSmoothing for the sums and device_median for the medians; only the two medians come
/// back in between. Without NaN or infinite samples in the image it gives up, with no result,
/// where a pass has made samples that take no part in the next one (see DeviceSums): then it has no
/// buffers for the weights.
std::optional<Image> whole_image_on_device(GpuDevice& device, const Image& input,
                                           const ParameterSet& parameters,
                                           const ExecutionContext& context) {
    const Settings settings = settings_from(parameters);
    const Treatment treatment = treatment_of(input, parameters);
    const Size size{.width = input.width(), .height = input.height()};
    const std::size_t count = size.count();
    const std::size_t channels = input.channels();
    const std::size_t planes = treatment.planes;
    std::vector<bool> masked = planes_with_special_values(input, treatment, quiet(context));
    const bool masks = std::any_of(masked.begin(), masked.end(), [](bool m) { return m; });

    DeviceSmoothing smoothing(device, size, settings.layers, masks, median_steps(settings));
    std::vector<GpuBuffer> image;
    std::vector<GpuBuffer> x;
    std::vector<GpuBuffer> floats;
    for (std::size_t c = 0; c < channels; ++c) {
        image.push_back(device.create_buffer(count));
    }
    // With the automatic balance, the keys of the pass's results (J is in floats meanwhile): in
    // the planes the smoothing leaves free, and beyond those in planes of their own.
    std::vector<GpuBuffer> more_results;
    for (std::size_t p = 0; p < planes; ++p) {
        x.push_back(device.create_buffer(2 * count));
        floats.push_back(device.create_buffer(count));
        if (settings.midtones == Midtones::automatic && p >= DeviceSmoothing::free_planes) {
            more_results.push_back(device.create_buffer(count));
        }
    }
    const auto results = [&](std::size_t p) -> GpuBuffer& {
        return p < DeviceSmoothing::free_planes ? smoothing.free_plane(p)
                                                : more_results[p - DeviceSmoothing::free_planes];
    };
    const std::vector<double> constants = colour_constants();
    GpuBuffer values = device.create_buffer(extremes_words + 2 * constants.size());

    constexpr double uploaded = 0.03;
    constexpr double prepared = 0.05;
    const double iterated = settings.corrects() ? 0.78 : 0.95;
    const double corrected = settings.corrects() ? 0.95 : iterated;
    constexpr double finished = 0.97;
    const auto reached = [&](double fraction) {
        detail::finish_device_work(device);
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        context.report_progress(fraction);
    };

    for (std::size_t c = 0; c < channels; ++c) {
        const std::span<const float> plane = input.plane(c);
        detail::write_buffer(image[c], 0, count, [plane](std::size_t first, std::span<float> part) {
            std::copy_n(plane.begin() + static_cast<std::ptrdiff_t>(first), part.size(),
                        part.begin());
        });
    }
    detail::write_buffer(values, extremes_words, 2 * constants.size(),
                         [&constants](std::size_t first, std::span<float> part) {
                             std::memcpy(part.data(),
                                         reinterpret_cast<const std::byte*>(constants.data()) +
                                             first * sizeof(float),
                                         part.size_bytes());
                         });
    reached(uploaded);

    ImageParameters common;
    common.count = static_cast<std::uint32_t>(count);
    // The lightness mask weights by y (1), or in RGB by the pixel's lightness (2), which the
    // operation weights leaves in the smoothing's input plane once the medians are taken.
    const bool weighted = lightness_weighted(treatment.colour, planes, settings);
    set_double(common.exponent_low, common.exponent_high, 1.0 - settings.overdrive);
    set_double(common.amount_low, common.amount_high, settings.amount);
    const std::uint32_t groups =
        std::min({gpu_group_count(count, group_width), device.info().max_work_groups[0], 65535U});
    // Rows of groups: each sample has its own invocation. The operation extremes takes the samples
    // beyond the first row in a loop, so that few groups change the two keys that all share.
    const auto group_rows = static_cast<std::uint32_t>(
        (count + std::size_t{groups} * group_width - 1) / (std::size_t{groups} * group_width));
    // The kernel of each operation, compiled for it and these settings when it is first needed,
    // so that no compiler sees the whole of the source, with its 64-bit arithmetic, in one kernel.
    std::map<ImageOperation, GpuKernel> compiled;
    const auto kernel_for = [&](ImageOperation operation) -> const GpuKernel& {
        const auto found = compiled.find(operation);
        if (found != compiled.end()) {
            return found->second;
        }
        std::string defines;
        const auto define = [&defines](const char* name, std::uint32_t value) {
            defines += std::string("#define ") + name + " " + std::to_string(value) + "\n";
        };
        define("DRC_OPERATION", static_cast<std::uint32_t>(operation));
        define("DRC_MODE", treatment.colour == Colour::lightness   ? 1U
                           : treatment.colour == Colour::intensity ? 2U
                                                                   : 0U);
        define("DRC_LIGHTNESS_MASK", weighted ? 2U : settings.lightness_mask ? 1U : 0U);
        define("DRC_PRESERVE_HUE", treatment.preserve_hue ? 1U : 0U);
        define("DRC_POWER", settings.overdrive > 0.0 && settings.overdrive < 1.0 ? 1U : 0U);
        return compiled
            .emplace(operation,
                     detail::create_tile_kernel(device, "dynamic_range_compression_image",
                                                kernels::dynamic_range_compression_image, defines))
            .first->second;
    };
    const auto run = [&](ImageOperation operation, const ImageParameters& kernel_parameters,
                         std::array<GpuBuffer*, 8> buffers, std::uint32_t group_count) {
        // A cancelled run gives its memory back after the kernels submitted by then, which
        // reached and the smoothing wait for, not at the next progress report.
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const bool single_row =
            operation == ImageOperation::clear || operation == ImageOperation::extremes;
        detail::submit_kernel(
            kernel_for(operation), buffers, gpu_parameter_bytes(kernel_parameters),
            GpuWorkGroups{.x = group_count, .y = single_row ? 1U : group_rows, .z = 1});
    };
    // The buffers of plane p: the plane of the image (in a colour mode: the three), x and the
    // floats of p.
    const auto of_plane = [&](std::size_t p) -> std::array<GpuBuffer*, 8> {
        if (treatment.colour != Colour::channels) {
            return {&image[0], &image[1], &image[2], &x[0], &x[0], &x[0], &floats[0], &values};
        }
        return {&image[p], &image[p], &image[p], &x[p], &x[p], &x[p], &floats[p], &values};
    };
    std::vector<GpuBuffer*> float_planes;
    for (GpuBuffer& plane : floats) {
        float_planes.push_back(&plane);
    }
    for (std::size_t p = 0; p < planes; ++p) {
        run(ImageOperation::prepare, common, of_plane(p), groups);
    }
    reached(prepared);

    const double each = (iterated - prepared) / static_cast<double>(settings.iterations);
    for (std::size_t k = 0; k < settings.iterations; ++k) {
        const bool inverted = settings.inverted_iterations && k % 2 == 1;
        const double begin = prepared + each * static_cast<double>(k);
        const double per_plane = each * 0.95 / static_cast<double>(planes);
        ImageParameters iteration = common;
        iteration.inverted = inverted ? 1 : 0;
        // The median of the pass's input y rounded to float over all planes, before the floats
        // take J.
        double before = std::numeric_limits<double>::quiet_NaN();
        if (settings.midtones == Midtones::automatic || k > 0) {
            for (std::size_t p = 0; p < planes; ++p) {
                run(ImageOperation::keys, iteration, of_plane(p), groups);
            }
        }
        // The samples the pass before made NaN are left out from here on.
        for (std::size_t p = 0; p < planes && k > 0; ++p) {
            if (!masked[p] && detail::device_finite_count(device, std::span(&float_planes[p], 1),
                                                          count, context) != count) {
                if (!masks) {
                    return std::nullopt;
                }
                masked[p] = true;
            }
        }
        if (settings.midtones == Midtones::automatic) {
            before = detail::device_median(device, float_planes, count, context);
        }
        for (std::size_t p = 0; p < planes; ++p) {
            const double from = begin + per_plane * static_cast<double>(p);
            smoothing.copy_from(x[p]);
            smoothing.sums(inverted, masked[p], floats[p], context.part(from, from + per_plane));
        }
        run(ImageOperation::clear, iteration, of_plane(0), 1);
        for (std::size_t p = 0; p < planes; ++p) {
            run(ImageOperation::extremes, iteration, of_plane(p), groups);
        }
        // The midtone of this pass's balance, from the median of its results.
        std::optional<double> midtone;
        if (settings.midtones == Midtones::manual) {
            midtone = settings.midtone;
        } else if (settings.midtones == Midtones::automatic) {
            std::vector<GpuBuffer*> result_planes;
            for (std::size_t p = 0; p < planes; ++p) {
                std::array<GpuBuffer*, 8> buffers = of_plane(p);
                buffers[0] = buffers[1] = buffers[2] = &results(p);
                run(ImageOperation::results, iteration, buffers, groups);
                result_planes.push_back(&results(p));
            }
            midtone = automatic_midtone(
                detail::device_median(device, result_planes, count, context), before);
        }
        if (midtone) {
            iteration.balanced = 1;
            set_double(iteration.midtone_low, iteration.midtone_high, *midtone);
        }
        if (weighted) {
            GpuBuffer& into = smoothing.input();
            run(ImageOperation::weights, iteration,
                {&into, &into, &into, &x[0], &x[1], &x[2], &floats[0], &values}, groups);
        }
        for (std::size_t p = 0; p < planes; ++p) {
            std::array<GpuBuffer*, 8> buffers = of_plane(p);
            buffers[1] = &smoothing.input();
            run(ImageOperation::pass, iteration, buffers, groups);
        }
        reached(begin + each);
    }

    // The ringing corrections, as compressed makes them; the extremes come back where the CPU
    // returns early, and the medians of the fine correction.
    if (settings.corrects()) {
        const auto on_all = [&](ImageOperation operation, const ImageParameters& chosen) {
            for (std::size_t p = 0; p < planes; ++p) {
                run(operation, chosen, of_plane(p), groups);
            }
        };
        // The extremes of the floats of all planes, left in values; true if some sample takes
        // part, with low and high set.
        const auto measure = [&](double* low, double* high) {
            run(ImageOperation::clear, common, of_plane(0), 1);
            on_all(ImageOperation::extremes, common);
            std::array<std::uint32_t, 2> keys{};
            detail::read_buffer(
                values, 0, 2, [&keys](std::size_t first, std::span<const float> part) {
                    std::memcpy(keys.data() + first, part.data(), part.size_bytes());
                });
            *low = key_value(keys[0]);
            *high = key_value(keys[1]);
            return keys[0] != 0xFFFFFFFFU;
        };
        const auto into_range = [&] {
            on_all(ImageOperation::keys, common);
            run(ImageOperation::clear, common, of_plane(0), 1);
            on_all(ImageOperation::extremes, common);
            on_all(ImageOperation::stretch, common);
        };
        double low = 0.0;
        double high = 0.0;
        if (settings.fine_ringing > 0.0) {
            on_all(ImageOperation::keys, common);
            if (measure(&low, &high)) {
                ImageParameters fine = common;
                set_double(fine.offset_low, fine.offset_high, low + fine_offset);
                set_double(fine.strength_low, fine.strength_high,
                           fine_gain * settings.fine_ringing);
                on_all(ImageOperation::ratio, fine);
                if (measure(&low, &high) && high > low) {
                    on_all(ImageOperation::spread, fine);
                    for (std::size_t p = 0; p < planes; ++p) {
                        const std::array<GpuBuffer*, 1> plane{&floats[p]};
                        const double centre =
                            detail::device_upper_median(device, plane, count, context);
                        set_double(fine.centre_low, fine.centre_high, centre);
                        run(ImageOperation::fine, fine, of_plane(p), groups);
                    }
                    into_range();
                }
            }
        }
        reached((iterated + corrected) / 2);
        if (settings.broad_ringing > 0.0) {
            const double each_plane =
                (corrected - (iterated + corrected) / 2) * 0.9 / static_cast<double>(planes);
            for (std::size_t p = 0; p < planes; ++p) {
                // The input y goes into the smoothing's input, as prepare makes x.
                std::array<GpuBuffer*, 8> buffers = of_plane(p);
                GpuBuffer& input_plane = smoothing.input();
                buffers[3] = buffers[4] = buffers[5] = &input_plane;
                run(ImageOperation::prepare, common, buffers, groups);
                const double from =
                    (iterated + corrected) / 2 + each_plane * static_cast<double>(p);
                smoothing.coarse(masked[p], context.part(from, from + each_plane));
                smoothing.contrast(x[p], floats[p]);
            }
            if (measure(&low, &high)) {
                ImageParameters broad = common;
                set_double(broad.strength_low, broad.strength_high, settings.broad_ringing);
                on_all(ImageOperation::broad, broad);
                into_range();
            }
        }
        reached(corrected);
    }

    const ImageParameters& result_parameters = common;
    if (treatment.preserve_hue) {
        run(ImageOperation::finish, result_parameters,
            {&image[0], &image[1], &image[2], &x[0], &x[1], &x[2], &floats[0], &values}, groups);
    } else {
        for (std::size_t p = 0; p < planes; ++p) {
            run(ImageOperation::finish, result_parameters, of_plane(p), groups);
        }
    }
    reached(finished);

    Image output = Image::uninitialized(input.width(), input.height(), channels);
    output.metadata() = input.metadata();
    for (std::size_t c = 0; c < channels; ++c) {
        const std::span<float> plane = output.plane(c);
        detail::read_buffer(
            image[c], 0, count, [plane](std::size_t first, std::span<const float> part) {
                std::copy(part.begin(), part.end(), plane.subspan(first, part.size()).begin());
            });
    }
    context.report_progress(1.0);
    return output;
}

/// What the process needs on a GPU device: the largest buffer and all buffers together.
struct DeviceNeeds {
    std::uint64_t buffer_bytes = 0;
    std::uint64_t total_bytes = 0;
};

/// With the whole image on the device: the image (4 bytes per sample), x (8 bytes per sample of
/// each plane treated), a plane of floats for each (4 bytes), and the planes of DeviceSmoothing
/// (32 bytes per pixel, 48 with special values); a plane of floats for each plane treated beyond
/// DeviceSmoothing::free_planes (the results of the automatic balance); and a few hundred bytes
/// for the extremes, the constants and the counts of the median. With the median smoothing, the
/// memory its kernels work in (median_bytes).
DeviceNeeds whole_image_needs(Size size, std::size_t channels, std::size_t planes, bool masks,
                              std::uint64_t median_bytes) {
    const std::uint64_t pixels = size.count();
    const std::size_t free = DeviceSmoothing::free_planes;
    const std::uint64_t per_pixel =
        4 * channels + 12 * planes + (masks ? 48U : 32U) + 4 * (planes > free ? planes - free : 0);
    const std::uint64_t small = 4 * (extremes_words + 2 * colour_constants().size() + 257);
    return {.buffer_bytes = std::max(8 * pixels, median_bytes),
            .total_bytes = pixels * per_pixel + small + median_bytes};
}

/// One plane at a time: the planes of DeviceSmoothing, and median_bytes as above.
DeviceNeeds plane_by_plane_needs(Size size, bool masks, std::uint64_t median_bytes) {
    const std::uint64_t buffer = std::uint64_t{size.count()} * sizeof(double);
    return {.buffer_bytes = std::max(buffer, median_bytes),
            .total_bytes = buffer * (masks ? 6U : 4U) + median_bytes};
}

/// Whether a device can hold buffers of these needs: within its largest buffer, and all of them
/// within what a process may take of its memory (gpu_memory_allowance in gpu/gpu_common.h).
bool fits(const GpuDeviceInfo& info, const detail::GpuMemoryAllowance& allowance,
          const DeviceNeeds& needs) {
    return needs.buffer_bytes <= info.max_buffer_size && needs.total_bytes <= allowance.bytes;
}

/// The memory the kernels of the median smoothing work in beside the planes; 0 with wavelets.
std::uint64_t median_bytes(Size size, const Settings& settings) {
    const std::size_t steps = median_steps(settings);
    return steps == 0 ? 0
                      : detail::DevicePlaneMedian::bytes({size.width, size.height},
                                                         detail::median_scale_radius(steps - 1));
}

/// Whether whole_image_on_device computes everything with the CPU's operations, so that its
/// result has the CPU's bits: no power but y^1 and y^0, no L*, and no hue.
bool whole_image_is_exact(const Settings& settings, const Treatment& treatment) {
    return (settings.overdrive == 0.0 || settings.overdrive == 1.0) &&
           treatment.colour != Colour::lightness && !treatment.preserve_hue &&
           !lightness_weighted(treatment.colour, treatment.planes, settings);
}

/// Whether the smoothing may run on the device from its first scale to its last: always with the
/// wavelets; with medians if the device computes them and every sample takes part.
bool smooths_on_device(GpuDevice& device, const Settings& settings, Size size, bool masks) {
    return settings.smoothing != Smoothing::median ||
           (!masks &&
            detail::DevicePlaneMedian::refusal(device, {size.width, size.height}).empty());
}

/// The path for an image that fits the device whole. The median smoothing promises the CPU's
/// bits with all settings: where whole_image_on_device would only come close to them, the device
/// computes the sums, and the CPU the rest.
detail::DynamicRangeCompressionPath path_for(detail::DynamicRangeCompressionPath path,
                                             const Settings& settings, const Treatment& treatment) {
    return settings.smoothing == Smoothing::median && !whole_image_is_exact(settings, treatment)
               ? detail::DynamicRangeCompressionPath::plane_by_plane
               : path;
}

/// The process with the median smoothing where the planes stay on the CPU, because the device
/// cannot hold them or samples take no part: the medians of radius 8 to 64 on the device
/// (DeviceMedian of multiscale/median_device.h), in strips where its memory is small, and
/// everything else on the CPU, whose result it is bit for bit. Where the run has no such median,
/// all of it runs on the CPU, for the reason given (a message), if any.
Image with_medians_on_device(const Image& input, const ParameterSet& parameters,
                             const ExecutionContext& context, const std::string& reason) {
    const Settings settings = settings_from(parameters);
    const Size size{.width = input.width(), .height = input.height()};
    std::optional<detail::DeviceMedian> medians;
    if (device_takes_medians(settings)) {
        medians.emplace(context, detail::PlaneSize{size.width, size.height});
        if (!medians->refusal().empty()) {
            context.report_caution("Dynamic Range Compression ran on the processor: " +
                                   medians->refusal());
            medians.reset();
        }
    } else if (!reason.empty()) {
        context.report_caution(reason);
    }
    if (medians) {
        for (std::size_t j = 0; j < median_steps(settings); ++j) {
            medians->prepare(detail::median_scale_radius(j), detail::MedianDiscs::two_mean);
        }
    } else {
        context.report_processor();
    }
    ProcessorSums sums(size, settings.layers, settings.smoothing, medians ? &*medians : nullptr);
    return compressed(input, parameters, sums, context);
}

/// Why the median smoothing cannot run on the device from its first scale to its last, as a
/// message; empty where only samples without a value are the reason.
std::string median_refusal(GpuDevice& device, Size size) {
    const std::string refusal =
        detail::DevicePlaneMedian::refusal(device, {size.width, size.height});
    return refusal.empty() ? refusal : "Dynamic Range Compression ran on the processor: " + refusal;
}

class DynamicRangeCompression final : public Process {
  public:
    DynamicRangeCompression() : Process(dynamic_range_compression_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Size size{.width = input.width(), .height = input.height()};
        const Settings settings = settings_from(parameters);
        ProcessorSums sums(size, settings.layers, settings.smoothing);
        return compressed(input, parameters, sums, context);
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        GpuDevice& device = *context.gpu.device;
        const Settings settings = settings_from(parameters);
        const Size size{.width = input.width(), .height = input.height()};
        const bool masks = has_special_values(input, quiet(context));
        if (!smooths_on_device(device, settings, size, masks)) {
            return with_medians_on_device(input, parameters, context, median_refusal(device, size));
        }
        const Treatment treatment = treatment_of(input, parameters);
        const std::uint64_t for_medians = median_bytes(size, settings);
        const auto path_with = [&](const detail::GpuMemoryAllowance& allowance) {
            auto path = detail::dynamic_range_compression_path(
                device.info(), allowance, input.width(), input.height(), input.channels(),
                treatment.planes, masks, for_medians);
            if (auto* chosen = std::get_if<detail::DynamicRangeCompressionPath>(&path)) {
                *chosen = path_for(*chosen, settings, treatment);
            }
            return path;
        };
        // Where neither path fits, the medians of single scales may still.
        const auto elsewhere = [&](const std::string& message) {
            if (settings.smoothing == Smoothing::median) {
                return with_medians_on_device(input, parameters, context, message);
            }
            context.report_caution(message);
            context.report_processor();
            return compute(input, parameters, context);
        };
        // What a run may take with none of this program's other runs on the device decides the
        // path the process aims at, as it decides.
        const auto aim = path_with(detail::gpu_memory_allowance(device));
        if (const auto* message = std::get_if<std::string>(&aim)) {
            return elsewhere(*message);
        }
        // The memory is reserved for it: at least what the plane-by-plane path needs, waiting
        // while other runs of this program hold it.
        const auto bytes_of = [&](detail::DynamicRangeCompressionPath path) {
            return detail::dynamic_range_compression_device_bytes(
                input.width(), input.height(), input.channels(), treatment.planes, masks, path,
                for_medians);
        };
        detail::GpuMemoryReservation reservation = detail::reserve_gpu_memory(
            context, bytes_of(detail::DynamicRangeCompressionPath::plane_by_plane),
            bytes_of(std::get<detail::DynamicRangeCompressionPath>(aim)));
        detail::GpuMemoryAllowance granted = reservation.allowance();
        if (reservation.granted()) {
            granted.bytes = reservation.bytes();
        }
        const auto path = path_with(granted);
        if (const auto* message = std::get_if<std::string>(&path)) {
            reservation.release();
            return elsewhere(*message);
        }
        return detail::dynamic_range_compression_on_device(
            input, parameters, detail::within(context, reservation),
            std::get<detail::DynamicRangeCompressionPath>(path));
    }
};

} // namespace

std::unique_ptr<Process> make_dynamic_range_compression() {
    return std::make_unique<DynamicRangeCompression>();
}

} // namespace starbench::processes

namespace starbench::detail {

std::uint64_t dynamic_range_compression_device_bytes(std::size_t width, std::size_t height,
                                                     std::size_t channels, std::size_t planes,
                                                     bool special_values,
                                                     DynamicRangeCompressionPath path,
                                                     std::uint64_t median_bytes) {
    const processes::Size size{.width = width, .height = height};
    return path == DynamicRangeCompressionPath::whole_image
               ? processes::whole_image_needs(size, channels, planes, special_values, median_bytes)
                     .total_bytes
               : processes::plane_by_plane_needs(size, special_values, median_bytes).total_bytes;
}

std::variant<DynamicRangeCompressionPath, std::string>
dynamic_range_compression_path(const GpuDeviceInfo& info, const GpuMemoryAllowance& allowance,
                               std::size_t width, std::size_t height, std::size_t channels,
                               std::size_t planes, bool special_values,
                               std::uint64_t median_bytes) {
    const std::string start =
        "Dynamic Range Compression ran on the processor: the GPU device " + info.name;
    if (!info.float64) {
        return start + " has no 64-bit floating point with rounding to nearest in its kernels, "
                       "which the process needs.";
    }
    const processes::Size size{.width = width, .height = height};
    // The counts of the medians are 32-bit numbers.
    const bool countable = std::uint64_t{size.count()} * planes < (std::uint64_t{1} << 32U);
    if (countable && processes::fits(info, allowance,
                                     processes::whole_image_needs(size, channels, planes,
                                                                  special_values, median_bytes))) {
        return DynamicRangeCompressionPath::whole_image;
    }
    const processes::DeviceNeeds needs =
        processes::plane_by_plane_needs(size, special_values, median_bytes);
    if (processes::fits(info, allowance, needs)) {
        return DynamicRangeCompressionPath::plane_by_plane;
    }
    const std::string image = std::to_string(width) + " x " + std::to_string(height);
    if (needs.buffer_bytes > info.max_buffer_size) {
        return start + " allows buffers of at most " + byte_size_text(info.max_buffer_size) +
               ", and a plane of " + image + " pixels in 64-bit floating point needs " +
               byte_size_text(needs.buffer_bytes) + ".";
    }
    return start + " " + gpu_memory_allowance_text(allowance) + ", and an image of " + image +
           " pixels needs " + byte_size_text(needs.total_bytes) + ".";
}

Image dynamic_range_compression_on_device(const Image& input, const ParameterSet& parameters,
                                          const ExecutionContext& context,
                                          DynamicRangeCompressionPath path) {
    GpuDevice& device = *context.gpu.device;
    const processes::Settings settings = processes::settings_from(parameters);
    const processes::Size size{.width = input.width(), .height = input.height()};
    const bool masks = processes::has_special_values(input, processes::quiet(context));
    if (!processes::smooths_on_device(device, settings, size, masks)) {
        return processes::with_medians_on_device(input, parameters, context,
                                                 processes::median_refusal(device, size));
    }
    if (processes::path_for(path, settings, processes::treatment_of(input, parameters)) ==
        DynamicRangeCompressionPath::whole_image) {
        double reached = 0.0;
        ExecutionContext watched = context;
        if (context.progress) {
            watched.progress = [&](double fraction) {
                reached = fraction;
                context.report_progress(fraction);
            };
        }
        if (std::optional<Image> result =
                processes::whole_image_on_device(device, input, parameters, watched)) {
            return std::move(*result);
        }
        // It starts again one plane at a time, with the wavelets in the buffers that leave samples
        // out, which take no more than the whole image. The progress goes on from where it was.
        processes::DeviceSums sums(device, size, settings.layers,
                                   settings.smoothing == processes::Smoothing::wavelet,
                                   processes::median_steps(settings));
        return processes::compressed(input, parameters, sums, context.part(reached, 1.0));
    }
    processes::DeviceSums sums(device, size, settings.layers, masks,
                               processes::median_steps(settings));
    return processes::compressed(input, parameters, sums, context);
}

} // namespace starbench::detail
