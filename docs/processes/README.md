<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Processes

A process changes the image you are working on; a few make a selection, a mask image or a new image from
it instead. This index has the page of every process. A page says what the process does, when to use it,
what its parameters mean, how it computes, and how to use it from the command line and Python.

The groups and their order are those of the Process menu and of the Processes panel. Both also hold
commands that are no processes, such as Calibration or Plate Solve: see [Procedures](../procedures/README.md).
[Process windows](../user/process-windows.md) says how to set and apply a process,
[Concepts](../user/concepts.md) what it acts on. Mathematics that several processes share is under
[Methods](../methods/README.md).

## Preprocessing

| Process | What it does |
|---|---|
| [Line Pattern Removal](line_pattern_removal.md) | Takes horizontal and vertical stripes of the sensor out of an image |

## Geometry

| Process | What it does |
|---|---|
| [Crop](crop.md) | Keeps an upright or turned rectangle of the image and cuts the rest away, or adds a border |
| [Rotate](rotate.md) | Turns the whole image by any angle or by quarter turns, or mirrors it |
| [Resample](resample.md) | Changes the number of pixels; the field of view stays the same |

## Background

Gradient Removal and Gradient Removal by Reference share one window, which the menu lists as
Gradient Removal.

| Process | What it does |
|---|---|
| [Gradient Removal](gradient_removal.md) | Makes an uneven sky even with a smooth surface laid through the sky of the image itself |
| [Gradient Removal by Reference](reference_gradient_removal.md) | Subtracts what is bright over large areas in the image but not in a second image of the same sky |
| [Halo Removal](halo_removal.md) | Takes the round glow around bright stars out and keeps the light beneath it |
| [Neutral Background](neutral_background.md) | Takes a colour cast out of the sky, so that the background becomes grey |

## Channels

| Process | What it does |
|---|---|
| [LRGB Combination](lrgb_combination.md) | Gives a colour image the brightness of a second, deeper image and keeps its colour |
| [Add Narrowband](add_narrowband.md) | Colours a black and white image, such as an H-alpha stack, and puts it into a colour image |
| [Dual-Band Separation](dual_band_separation.md) | Takes H-alpha and O III apart in an image made with a colour camera and a dual-band filter |
| [Continuum Subtraction](continuum_subtraction.md) | Takes the starlight out of a narrowband image and keeps the glowing gas |

## Astrometry

| Process | What it does |
|---|---|
| [Annotation](annotate.md) | Marks and names the galaxies, nebulae, star clusters and bright stars of a picture |

## Mosaic

[Mosaics](../user/mosaics.md) describes the three steps together.

| Process | What it does |
|---|---|
| [Reproject to Sky Grid](sky_grid_reprojection.md) | Puts a plate-solved image onto the map of the sky that all fields of a mosaic share |
| [Match Fields](field_match.md) | Brings the fields of a mosaic to one brightness and one background |
| [Join Fields](field_join.md) | Puts the fields of a mosaic together into one image |

## Colour

| Process | What it does |
|---|---|
| [Convert to sRGB](convert_to_srgb.md) | Converts an image with another colour profile, such as Display P3, so that its colours are shown as they were meant |
| [Linear Fit](linear_fit.md) | Brings an image to the levels of another image of the same field, or its channels to the levels of one of them |
| [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md) | Gives a colour image its true colours, measured on stars whose spectra are known |
| [Duo Narrowband Calibration](duo_narrowband_calibration.md) | Balances an OSC image of H-alpha and O III while keeping all three channels |
| [Broadband Star Colour](broadband_star_colour.md) | Gives the stars of a narrowband colour image the colours they have through broadband filters |
| [Flux Calibration](flux_calibration.md) | Measures on the stars how much light a sample value stands for, and writes it into the header |
| [Colour Balance](colour_balance.md) | Makes an image warmer, cooler or less green with one factor for each channel |
| [SCNR](green_cast_removal.md) | Removes a green, red or blue cast, as far as the other two colours do not support that colour |
| [Saturation](saturation.md) | Makes colours stronger or weaker and leaves brightness and hue as they are |
| [Colour Ranges](colour_ranges.md) | Changes the hue, strength and brightness of colours, separately for each range of hues |

## Stretch

| Process | What it does |
|---|---|
| [Auto Stretch](auto_stretch.md) | Makes a linear image visible without asking for any numbers |
| [Statistical Stretch](statistical_stretch.md) | Brings the sky to exactly the brightness you ask for, with black set by the noise of the sky |
| [Balanced Stretch](balanced_stretch.md) | Gives a linear image a gentle first stretch with one curve for all channels |
| [Detail-Preserving Stretch](detail_preserving_stretch.md) | Brightens faint parts and uses a gentler curve in bright surroundings, so that bright cores keep their structure |
| [Masked Stretch](masked_stretch.md) | Brightens in many small steps that hold bright pixels back, so that stars end smaller |
| [Histogram Stretch](midtone_stretch.md) | Brightens or darkens between a black point and a white point that you set on the histogram |
| [Arcsinh Stretch](arcsinh_stretch.md) | Lifts faint parts strongly, compresses bright ones and keeps the colours |
| [Generalised Hyperbolic Stretch](generalised_hyperbolic_stretch.md) | Gives the most contrast to a brightness you choose |
| [Star Stretch](star_stretch.md) | Brightens an image that holds only stars, without burning out their cores |
| [Faint Stars](faint_stars.md) | Makes the small, faint stars of a stretched image brighter and leaves bright stars and sky as they are |

## Tone

| Process | What it does |
|---|---|
| [Curves](curves.md) | Changes brightness, contrast and colour with curves you draw through points |
| [Dynamic Range Compression](dynamic_range_compression.md) | Brings out the structure inside bright areas, such as the core of a galaxy |
| [Adaptive Histogram Equalisation](adaptive_histogram_equalisation.md) | Brings out local contrast, with a tone curve for every place from the histogram around it |
| [Invert](invert.md) | Turns the image into its negative |

## Noise and Detail

| Process | What it does |
|---|---|
| [Wavelet Noise Reduction](wavelet_noise_reduction.md) | Smooths grain and larger blotches in the sky and in faint areas and keeps stars and real structure sharp |
| [Wavelet Sharpening](wavelet_sharpening.md) | Makes fine structure more distinct where it stands out from the noise |
| [Dark Structure Enhancement](dark_structure_enhancement.md) | Makes dust lanes and dark nebulae of a chosen size darker and brightens nothing |
| [Multiscale Detail](multiscale_detail.md) | Strengthens, weakens or removes structures of each size on their own and reduces their noise |
| [Unsharp Mask](unsharp_mask.md) | Sharpens edges and fine detail by adding the difference from a blurred copy |
| [Gaussian Blur](gaussian_blur.md) | Softens the image evenly |
| [Convolution](convolution.md) | Blurs, sharpens or finds edges with weights of your choice |

## Selection

| Process | What it does |
|---|---|
| [Star Selection](star_selection.md) | Finds the stars and selects them, each with its halo and a soft edge |
| [Range Selection](brightness_selection.md) | Selects the pixels whose brightness, colour channel or saturation lies between two limits |
| [Morphological Filter](morphological_filter.md) | Grows or shrinks bright areas, for example those of a mask |

## Mathematics

| Process | What it does |
|---|---|
| [Pixel Math](pixel_math.md) | Computes every sample from a formula you write, also with other open images |

## Information

| Process | What it does |
|---|---|
| [Image Header](image_header.md) | Shows the header of an image and changes its keywords, never a pixel |

## External Tools

These processes need a program that you install yourself; see [External tools](../user/external-tools.md).

| Process | What it does |
|---|---|
| [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md) | Returns the image with its noise reduced |
| [Background Extraction (GraXpert)](graxpert_background_extraction.md) | Returns the image with its background model subtracted or divided out |
| [Denoising (GraXpert)](graxpert_denoising.md) | Returns the image with its noise reduced |
| [Deconvolution (BlurXTerminator)](rc_astro_deconvolution.md) | Returns the image with its stars and details sharpened, or with its star shapes corrected only |
| [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md) | Returns the image with its noise reduced |
| [Star Removal (StarXTerminator)](rc_astro_star_removal.md) | Returns the image without its stars, or the stars alone |
| [Denoise (Siril)](siril_denoise.md) | Returns the image with its noise reduced |
| [Green Noise Removal (Siril)](siril_green_noise_removal.md) | Returns the colour image with green lowered where it is stronger than red and blue allow |
| [Unclip Stars (Siril)](siril_unclip_stars.md) | Returns the image with the clipped cores of stars rounded again and all samples scaled to at most 1 |
| [Star Removal (StarNet)](starnet_star_removal.md) | Returns the image without its stars, or the stars alone |

## Your own processes

A Python script of yours becomes a process too. It stands in the group Scripts of the Processes panel and
in the menu Scripts; see [Your own processes as Python scripts](../scripts.md).

To add a process to Starbench itself, see
[Process declarations](../developer/process-declarations.md#adding-a-process).
