<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Processes

This page holds text moved from the former documentation and is not rewritten yet.

## Preprocessing

- [Line Pattern Removal](line_pattern_removal.md)

## Geometry

- [Crop](crop.md)
- [Rotate](rotate.md)
- [Resample](resample.md)

## Background

- [Gradient Removal](gradient_removal.md)
- [Gradient Removal by Reference](reference_gradient_removal.md)
- [Halo Removal](halo_removal.md)
- [Neutral Background](neutral_background.md)

## Channels

- [LRGB Combination](lrgb_combination.md)
- [Add Narrowband](add_narrowband.md)
- [Dual-Band Separation](dual_band_separation.md)
- [Continuum Subtraction](continuum_subtraction.md)

## Astrometry

- [Annotation](annotate.md)

## Mosaic

- [Reproject to Sky Grid](sky_grid_reprojection.md)
- [Match Fields](field_match.md)
- [Join Fields](field_join.md)

## Colour

- [Linear Fit](linear_fit.md)
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md)
- [Broadband Star Colour](broadband_star_colour.md)
- [Flux Calibration](flux_calibration.md)
- [Colour Balance](colour_balance.md)
- [SCNR](green_cast_removal.md)
- [Saturation](saturation.md)
- [Colour Ranges](colour_ranges.md)

## Stretch

- [Auto Stretch](auto_stretch.md)
- [Statistical Stretch](statistical_stretch.md)
- [Balanced Stretch](balanced_stretch.md)
- [Detail-Preserving Stretch](detail_preserving_stretch.md)
- [Masked Stretch](masked_stretch.md)
- [Histogram Stretch](midtone_stretch.md)
- [Arcsinh Stretch](arcsinh_stretch.md)
- [Generalised Hyperbolic Stretch](generalised_hyperbolic_stretch.md)
- [Star Stretch](star_stretch.md)
- [Faint Stars](faint_stars.md)

## Tone

- [Curves](curves.md)
- [Dynamic Range Compression](dynamic_range_compression.md)
- [Invert](invert.md)

## Noise and Detail

- [Wavelet Noise Reduction](wavelet_noise_reduction.md)
- [Wavelet Sharpening](wavelet_sharpening.md)
- [Dark Structure Enhancement](dark_structure_enhancement.md)
- [Multiscale Detail](multiscale_detail.md)
- [Unsharp Mask](unsharp_mask.md)
- [Gaussian Blur](gaussian_blur.md)
- [Convolution](convolution.md)

## Selection

- [Star Selection](star_selection.md)
- [Range Selection](brightness_selection.md)
- [Morphological Filter](morphological_filter.md)

## Mathematics

- [Pixel Math](pixel_math.md)

## Information

- [Image Header](image_header.md)

## External Tools

- [Noise Reduction (DeepSNR)](deepsnr_noise_reduction.md)
- [Background Extraction (GraXpert)](graxpert_background_extraction.md)
- [Denoising (GraXpert)](graxpert_denoising.md)
- [Deconvolution (BlurXTerminator)](rc_astro_deconvolution.md)
- [Noise Reduction (NoiseXTerminator)](rc_astro_noise_reduction.md)
- [Star Removal (StarXTerminator)](rc_astro_star_removal.md)
- [Denoise (Siril)](siril_denoise.md)
- [Green Noise Removal (Siril)](siril_green_noise_removal.md)
- [Unclip Stars (Siril)](siril_unclip_stars.md)
- [Star Removal (StarNet)](starnet_star_removal.md)

## The processes

<!-- MOVED FROM docs/architecture.md 330-331 -->

- **The processes** (`engine/src/processes`, one file each; the published source of every
  algorithm is named at the top of its file):
