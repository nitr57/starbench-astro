# Provenance

Starbench is written from scratch, apart from code ported from projects with a compatible licence,
which this document and [Licensing](licensing.md#code-in-this-repository) name. Everything in the
repository must be free of other people's rights that would conflict with `GPL-3.0-or-later`. These
rules apply to maintainers, contributors and to any tools used to write code.

## Code

- Do not copy, port, translate or adapt source code from software whose licence does not allow that
  use. This includes software whose source is published for reading or for building extensions only.
- Do not decompile or disassemble other programs.
- If you have studied the source of such software for a particular function, do not write the
  corresponding function here.
- Code taken from projects with a GPL-compatible licence is welcome. Keep its copyright notices and
  say where it comes from.
- The generator of fixed sequences of numbers (`engine/src/gpu/float64_way.cpp`,
  `engine/src/processes/reference_gradient_removal.cpp`,
  `engine/src/processes/halo_removal.cpp`, `app/src/start_picture.cpp`) is splitmix64 as
  S. Vigna published it (public domain, https://prng.di.unimi.it/splitmix64.c); its finaliser
  is that of Steele, Lea and Flood 2014.

## Algorithms

- Implement algorithms from published descriptions in papers, books, standards or public
  documentation. Cite technical references beside the implementation or under Sources on the page
  of the process or method in the [documentation](README.md). State which parts of the method
  each reference supports.
- Starbench's processes are compared with other programs of the craft, and where the public
  descriptions of a method leave a detail open, such comparisons settle it. Of a closed program
  only its behaviour and its documentation are used: its code and scripts are not read.
- Public manuals and forum posts may describe a method. Explain it in your own words.
  For independent implementations, you may keep a private record of background reading,
  comparisons of settings and their influence on the design. Record the publisher or author,
  title, edition or date, address and the details used. Distinguish sources used during
  development from later checks.
- Keep all required public attributions, licence notices and sources for quotations.
  The rules for third-party code and data still apply.
- The noise estimate from the multiresolution support (`engine/src/multiscale/noise_estimate.h`)
  is written from J.-L. Starck and F. Murtagh, "Automatic noise estimation from the
  multiresolution support", Publications of the Astronomical Society of the Pacific 110 (1998),
  193-199, and J.-L. Starck, F. Murtagh and A. Bijaoui, Graphical Models and Image Processing 57
  (1995), 420-431; its narrowing constants were computed for Starbench. For comparison the
  noise estimates of Siril (`GPL-3.0-or-later`, Team free-astro,
  https://gitlab.com/free-astro/siril) and of Seti Astro Suite Pro (GPL-3.0, Franklin Marek,
  https://github.com/setiastro/setiastrosuitepro) were read, which use other estimators. The order
  of 4, 3 and 2 layers is described in the reference documentation of ImageIntegration
  (PixInsight, Pleiades Astrophoto, generated 2014-02-18, "Noise Evaluation Weighting",
  https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, read in the
  copy of 2024-04-19 at https://web.archive.org).
  No code was taken from any of them.
- Dynamic Range Compression (`engine/src/processes/dynamic_range_compression.cpp`) uses
  the stationary wavelet decomposition described by Holschneider et al. (1989) and Starck
  and Murtagh (2006, ch. 2), cited on the page of [Dynamic Range
  Compression](processes/dynamic_range_compression.md). That explains the
  B3-spline smoothing and tap spacing. The following median method is an alternative smoother.
  How to combine the scales was adjusted empirically on synthetic images. In particular,
  the contrast ratios in distance from white, the treatment of oversized kernels, global
  normalisation and midtone correction are implementation decisions. The cited transform
  does not specify those choices. The script
  `tests/make_dynamic_range_compression_reference.py` builds synthetic inputs from a fixed seed
  and evaluates the documented equations in NumPy.
  `tests/dynamic_range_compression_test.cpp` checks against those results. This checks our
  implementation against the equations, without asserting equivalence to another program.
- The multiscale median transform (`engine/src/multiscale/median_transform.h`), the median
  smoothing of Dynamic Range Compression, follows J.-L. Starck, F. Murtagh and A. Bijaoui, "Image
  Processing and Data Analysis: The Multiscale Approach", Cambridge University Press (1998),
  chapter 1, for the chain of medians whose window doubles from scale to scale; the rule of one
  scale (the mean of the medians of two discs, the borders, the samples left out) is Starbench's
  own. The algorithm that finds the exact medians is written from T. S. Huang, G. J. Yang and
  G. Y. Tang, IEEE Transactions on Acoustics, Speech, and Signal Processing 27 (1979), 13-18 (the
  running median over counts), J. Suomela, arXiv:1406.1717 (2014) (ranks local to a block) and
  S. Perreault and P. Hebert, IEEE Transactions on Image Processing 16 (2007), 2389-2394 (counts
  in two levels); the blocks, the two discs sharing one traversal and the counts over runs of
  ranks for large radii are Starbench's own. No code was taken from any of them.
- The same medians on a GPU device (`engine/src/multiscale/disc_median.comp`,
  `median_device.cpp`) are found by a method of Starbench's own: a threshold from a sample of the
  tile's surroundings, ranks counted against it with a bit mask, and the samples next to it
  gathered, sorted and counted in rounds. Its parts are common knowledge: selection from a
  random sample (R. W. Floyd and R. L. Rivest, Communications of the ACM 18 (1975), 165-172), the
  bitonic sorting network (K. E. Batcher, AFIPS Spring Joint Computer Conference (1968), 307-314)
  and counters in bit planes with carry-save adders. No implementation was read for it, and no
  code was taken.
- The medians of radius 1, 2 and 4 on a GPU device (`engine/src/multiscale/small_disc_median.comp`,
  `selection_network` in `median_device.cpp`) are selected in registers by the forgetful selection
  of G. Perrot, S. Domas and R. Couturier, "Fine-tuned high-speed implementation of a GPU-based
  median filter", Journal of Signal Processing Systems 75 (2014), 185-190: hold a little more than
  half of the samples, drop the least and the greatest, take in the next one. The order of the
  comparisons within a round and the selection of a 64-bit number in two passes of 32 bits are
  Starbench's own. It is written from the description of the method; no implementation was read,
  and no code was taken.
- Dark Structure Enhancement (`engine/src/processes/dark_structure_enhancement.cpp`) is written
  from the idea of deepening the negative coefficients of middle scales and from the literature:
  the starlet and the multiscale median transform after J.-L. Starck, F. Murtagh and A. Bijaoui
  (1998, above), chapter 1, and J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and
  Signal Processing", Cambridge University Press (2010), chapter 6, which also describes merging
  the two; the noise of a layer after J.-L. Starck and F. Murtagh, "Astronomical Image and Data
  Analysis", Springer (2006), chapter 2; the non-negative garrote after L. Breiman (1995) and
  H.-Y. Gao (1998). The form of the merged layers (the median reach, the gate for bright
  samples), the band weights, the shadow protection and the colour ratio are Starbench's own. No
  script or program of this name was read, and no code was taken from any source.
- Multiscale Detail (`engine/src/processes/multiscale_detail.cpp`) and its building blocks
  (`engine/src/multiscale/neighbour_noise.cpp`, `noise_level.cpp`, `support_estimate.cpp`,
  `compact_sources.cpp`) are written from the literature named at their tops: the starlet, the
  multiscale median transform and the median-wavelet transform after J.-L. Starck, F. Murtagh
  and A. Bijaoui (1998, above) and J.-L. Starck, F. Murtagh and J. M. Fadili (2010, above); the
  iterative filtering with the multiresolution support after J.-L. Starck, F. Murtagh and A.
  Bijaoui, Graphical Models and Image Processing 57 (1995), 420-431, and J.-L. Starck and F.
  Murtagh (2006, above), chapter 6; the noise from differences of neighbours after J. Rice
  (1984) and P. Hall, J. W. Kay and D. M. Titterington (1990); the noise-level function after A.
  Foi, M. Trimeche, V. Katkovnik and K. Egiazarian (2008); the separation of point-like from
  extended content after the idea of J.-L. Starck, M. Elad and D. L. Donoho (2005). The two-lag
  model of blurred noise with its exact layer factors, the model of compact sources (the medians
  above the estimate, the window from the ring profile, the blend and the core weight), the
  change of a scale with its noise reduction, Protect stars and their constants are Starbench's
  own construction, chosen in a study on made-up scenes with known truth. No code was taken from
  any source.
- Faint Stars (`engine/src/processes/faint_stars.cpp`) uses the noise measurements and compact
  sources of Multiscale Detail above. The checks on the contrast and shape, the curve of the
  peak heights and the sharing of light between channels and overlapping sources are Starbench's
  own construction, tested on made-up star fields. No outside code was used.
- Adaptive Histogram Equalisation (`engine/src/processes/adaptive_histogram_equalisation.cpp`,
  `adaptive_histogram_equalisation_device.cpp` and the kernels
  `adaptive_histogram_equalisation.comp`, `equalisation_places.comp`, `equalisation_blocks.comp`,
  `equalisation_nodes.comp`, `equalisation_sums.comp`, `equalisation_tables.comp`) is written from
  the published description in S. M. Pizer, E. P. Amburn, J. D. Austin, R. Cromartie, A. Geselowitz,
  T. Greer, B. ter Haar Romeny, J. B. Zimmerman and K. Zuiderveld, "Adaptive histogram equalization
  and its variations", Computer Vision, Graphics, and Image Processing 39 (1987), 355-368, DOI
  10.1016/S0734-189X(87)80186-X: the equalisation by the histogram of the region around each place
  and, in section 4.2, the limit on the slope of the curve with the excess of the cut bins spread
  over all bins. The name CLAHE comes from K. Zuiderveld, "Contrast Limited Adaptive Histogram
  Equalization", Graphics Gems IV, Academic Press (1994), 474-485, and is cited for the name only:
  that chapter and its code were not used. No code was taken from any source. The grid of
  overlapping regions with uniform cubic B-spline weights between 4 x 4 nodes, the distribution
  function linear within a bin, on the CPU the closed solution of the cut level over groups of equal
  counts in descending order, in place of Pizer's search, and the colour rule that keeps every
  channel from rising above 1 are Starbench's own, as are the kernels of the GPU device. On the
  device the cut level is found by the search that Pizer describes, a bisection, but over whole
  heights with exact integer comparisons, and the last subtraction and division take the same
  operands as on the CPU, so that the same double results; that arrangement, and the tables and
  thresholds that equal the CPU's bit for bit, are Starbench's own. The expected results of the
  reference cases of `tests/adaptive_histogram_equalisation_test.cpp` and of
  `tests/adaptive_histogram_equalisation_gpu_test.cpp` come from
  `tests/make_adaptive_histogram_equalisation_reference.py`, an independent NumPy implementation of
  the rule written for Starbench, which writes them into
  `tests/adaptive_histogram_equalisation_reference.h`.
- Debayer (`engine/src/frames/debayer.cpp`) has two methods ported from librtprocess
  (https://github.com/CarVac/librtprocess, GPL-3.0-or-later). RCD is "Ratio Corrected Demosaicing"
  by Luis Sanz Rodríguez, release 2.3 (2017, https://github.com/LuisSR/RCD-Demosaicing, GPL-3.0),
  ported from `rcd.cc` of librtprocess (copyright 2017-2018 Luis Sanz Rodríguez and Ingo Weyrich).
  For VNG the tables of the gradients, the way green is found with the two greens of a cell kept
  apart, and red and blue by colour differences are ported from `vng4.cc` of librtprocess, by Ingo
  Weyrich, itself after the `vng_interpolate` of dcraw by Dave Coffin; the red and blue rows follow
  `interpolate_row_redblue` of `bayerhelper.h` (copyright 2018 Carlo Vaccari, 2019 Ingo Weyrich).
  `vng4.cc` does not name dcraw: that its gradient terms are those of dcraw's `vng_interpolate`
  shows in LibRaw's copy of that function (`src/demosaic/misc_demosaic.cpp` of
  https://github.com/LibRaw/LibRaw). For RCD the samples are taken to 0 to 1 by the smallest and
  largest finite sample of the frame first, as Siril (https://siril.org, GPL-3.0-or-later) does
  before it calls librtprocess. The parts ported from librtprocess were changed for Starbench in
  December 2026. The changes and the notices of the files they come from stand next to the code, the
  authors also in the notices of every package ([Licensing](licensing.md)).
- For the options in Calibration (`engine/src/frames/calibration.cpp`) and Integration
  (`engine/src/frames/integration.cpp`, `integration_pixel.cpp`), see also the reference
  documentation of ImageCalibration (Pleiades Astrophoto, E. L. Radice, generated 2023-02-21,
  https://pixinsight.com/doc/tools/ImageCalibration/ImageCalibration.html, read 2026-12-11 in the
  copy of 2024-07-25 at https://web.archive.org) and ImageIntegration of PixInsight (address and
  copy above).
  The idea of fitting the scale of the dark to each light frame is from the Siril documentation,
  "Calibration", https://siril.readthedocs.io/en/latest/preprocessing/calibration.html; the
  differences from the neighbours and the start of the fit are Starbench's choice.
  The overscan correction, an image rectangle and one to four regions whose source median is taken
  off their target, is as the reference documentation of ImageCalibration describes it.
  The normalisation of the samples that the rejection judges is kept apart from that of the samples
  combined, as the reference documentation of ImageIntegration describes it (section "Image
  Normalization"). The effective noise reduction is the ratio of the reference frame's noise to the
  result's, with the result's scaled to the reference's level (the same documentation, section
  "Quality Assessment"). The automatic choice of percentile clipping for 3 to 5 frames follows the
  automatic rejection of a published preprocessing script, which takes it below 6 frames (robyx,
  "WBPP 2.4.0 released", PixInsight Forum, Pleiades Astrophoto, 2022-03-15,
  https://pixinsight.com/forum/index.php?threads/wbpp-2-4-0-released.18182/, read 2026-12-13).
  Sigma clipping, winsorised sigma clipping, percentile clipping and range rejection are as the
  reference documentation of ImageIntegration documents them in pseudo-code (section "Pixel
  Rejection"), and linear fit clipping as the same documentation describes it.
  Linear fit clipping fits a least-absolute-deviation line (G. Bassett and R. Koenker,
  Journal of the American Statistical
  Association 73 (1978)) by the pivot descent of G. O. Wesolowsky, Communications in Statistics -
  Simulation and Computation 10 (1981), 479-491; the generalised extreme Studentised deviate test
  is that of B. Rosner, Technometrics 25 (1983), 165-172, with Student's t quantiles computed by
  Starbench. The least-squares fit of the dark current and the propagated noise of the result are
  Starbench's own. No code was taken from any of them.
- The normalisation multiplicative with scaling of Integration follows equation 39 of the
  reference documentation of ImageIntegration (address above; section "Image Normalization",
  read 2026-12-11 in the copy of 2024-02-28 at https://web.archive.org). The large-scale
  rejection is named, with layers and growth for low and high values, in J. Conejero,
  "PixInsight 1.8.5 Released", PixInsight Forum, 2017-08-03,
  https://pixinsight.com/forum/index.php?threads/pixinsight-1-8-5-released.10883/; no public
  description of its method was found, and the smoothing by starlet layers, the threshold at one
  half and the growth in steps of 2^(layers - 1) pixels are Starbench's own. The adaptive
  normalisation of the same tool is not offered for the same reason. No code was taken.
- Averaged sigma clipping of Integration (`engine/src/frames/integration_pixel.cpp`,
  `integration.cpp`, `integration.comp`) follows avsigclip of the image-combination task
  "imcombine" of IRAF (Association of Universities for Research in Astronomy, National Optical
  Astronomy Observatory; licence in the file `COPYRIGHT` of the source, which allows use with its
  notice kept): its help text (`pkg/images/immatch/doc/imcombine.hlp`) and its source
  (`pkg/images/immatch/src/imcombine/src/icaclip.gx`, procedures `ic_aavsigclip` and
  `ic_mavsigclip`), read 2026-12-13 at https://github.com/iraf-community/iraf, to learn how the
  factor of the noise model is measured on a line of the image and kept through the iterations.
  No code was taken; the summation in runs of columns, the least number of samples of a row and
  the treatment of medians of 0 or less are Starbench's own ([Pixel
  rejection](methods/pixel-rejection.md)).
  The sensor noise model comes from the help text of "imcombine" (ccdclip) and from J. C. Shaw and
  K. Horne, "Noise model-based cosmic ray rejection for WF/PC images", in Astronomical Data Analysis
  Software and Systems I, ASP Conference Series 25 (1992), 311. The help text evaluates its model at
  the level of each scaled image too; read 2026-12-12 at
  https://iraf.readthedocs.io/en/latest/tasks/images/immatch/imcombine.html. The sources of the
  normalisation by location and scale against a reference frame include the scale and zero options
  of the help text.
- The PSF signal weights (`engine/src/frames/psf_signal.cpp`) follow J. Conejero, E. L. Radice and
  R. Sartori, "New Image Weighting Algorithms in PixInsight", PixInsight Reference
  Documentation, Pleiades Astrophoto 2022,
  https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html, read 2026-12-11: the
  estimators PSF signal weight and PSF SNR with their constants, the measurement region, the
  background statistics and the keyword names; the profile fitted, an elliptical Moffat profile
  of fixed exponent 4, is the default PSF type of J. Conejero, "ImageAnalysis", PixInsight
  Reference Documentation, Pleiades Astrophoto 2026,
  https://pixinsight.com/doc/tools/ImageAnalysis/ImageAnalysis.html, read 2026-12-13 in the copy
  installed with the program. The star detection and fit, the background model and the noise
  estimate are Starbench's existing ones; where the method differs from the description,
  `psf_signal.cpp` and [Frame weights](methods/frame-weights.md) say how and why. No code was taken.
  The four scale factors in the 2022 estimators map to `weight_numerator` (8.0832e-6),
  `weight_denominator` (9.0e6), `snr_numerator` (1.350e-7) and `snr_denominator` (4.987e6).
  The separate 2.48308 multiplier converts the median absolute deviation below the background
  into N*. The weight denominator uses M* and the frame noise. Starbench takes the
  noise from the noise keywords or its multiresolution estimate. It models the background
  on a grid of cell medians, retries an excessively wide fit and rejects one still wider
  than the fitting window. It retains bright stars without a Chauvenet cut on flux.
  `tests/psf_signal_test.cpp` checks the effect of nearby stars, gradients and changing noise
  on synthetic fields. The equations and keyword mapping are in [Frame
  weights](methods/frame-weights.md).
- Local Normalisation (`engine/src/frames/local_normalisation.cpp`,
  `engine/src/frames/normalisation_model.cpp`) follows the published description of the kind of
  local normalisation that image integration uses in amateur astronomy: a per-pixel linear map
  with a constant scale from star photometry and an offset surface from multiscale median
  backgrounds, interpolated by a cubic B-spline, with robust Chauvenet rejection of the star
  ratios. The form of the map is that of the class reference of LocalNormalizationData in the
  PCL documentation of PixInsight (Pleiades Astrophoto,
  https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1LocalNormalizationData.html;
  descriptive text only). The controls, the defaults and the steps the description leaves
  open are Starbench's own. No code was taken.
- The method of Superbias (`engine/src/frames/superbias.cpp`) follows two forum posts
  by J. Conejero (Pleiades Astrophoto): "New Tool: Superbias", PixInsight Forum,
  5 July 2014, https://pixinsight.com/forum/index.php?threads/new-tool-superbias.7022/, and
  "Superbias: Some Clarification", 10 July 2014,
  https://pixinsight.com/forum/index.php?threads/superbias-some-clarification.7042/.
  The median transform is that of J.-L. Starck, F. Murtagh and A. Bijaoui, "Image
  Processing and Data Analysis: The Multiscale Approach", Cambridge University Press 1998. The
  place of the cosmetic correction within Calibration (`engine/src/frames/calibration.cpp`)
  follows the calibration of Siril (`GPL-3.0-or-later`, Team free-astro, `src/core/preprocess.c`
  and https://siril.readthedocs.io/en/latest/preprocessing/calibration.html) and of Seti Astro
  Suite Pro (GPL-3.0, Franklin Marek, `stacking_suite.py`), read 2026-12-11. No code was taken
  from any of them.
  The fraction trimmed at each end is rounded down to a whole sample, as in SciPy's trimmed mean,
  https://docs.scipy.org/doc/scipy/reference/generated/scipy.stats.trim_mean.html.
- Cosmetic Correction (`engine/src/frames/cosmetic_correction.cpp`,
  `engine/src/frames/defects.cpp`). The sources a user may combine, a master dark judged by limits
  in noise units, by an absolute level and by the worst share of its pixels, lists of pixels,
  columns and rows, and detection in each frame, follow the publicly documented features of
  astronomical processing programs, among them Siril (https://siril.org, GPL-3.0-or-later; its
  documentation of cosmetic correction). The list format is Starbench's own. The idea of keeping a
  candidate hot pixel in raw colour frames when the adjacent pixels of the other colours carry
  light in proportion to it, judged on each axis apart so that a column does not protect itself, is
  that of the cosmetic correction of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro, `src/setiastro/saspro/torch_rejection.py`,
  compared on 2026-12-22). The rule for each axis, the limits, the margins and the share computed
  from a star's profile are Starbench's own; no code of it is used.
- The lightness and chroma modes of Curves (`engine/src/processes/curves.cpp`) follow the idea of
  curves on CIE L* and on the chroma in the VeraLux scripts for Siril (`GPL-3.0-or-later`,
  Riccardo Paterniti, https://gitlab.com/free-astro/siril-scripts, folder VeraLux); their
  arithmetic is that of `engine/src/channels/lightness.h`. For the scale of the chroma axis the
  curves of Siril and of Seti Astro Suite Pro (addresses above) were read as well. No code was
  taken from any of them.
- For the hue and saturation modes of Curves (HSV with the CIE lightness restored), see
  "Curves Transforms in PixInsight" in the PixInsight LE legacy manual (Pleiades Astrophoto,
  https://pixinsight.com/doc/legacy/LE/17_curves/curves_transforms/curves_transforms.html), the
  class description of RGBColorSystem of the PixInsight Class Library (Pleiades Astrophoto,
  https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1RGBColorSystem.html, descriptive
  text only), and, for the saturation curve, Pleiades Astrophoto, "CurvesTransformation",
  section "Saturation Component", read 2026-12-17,
  https://pixinsight.com/doc/tools/CurvesTransformation/CurvesTransformation.html.
  The scale of a\* and b\* is that of Channels. The a\* and b\* curves of Seti Astro Suite Pro
  (`(a* + 128) / 255`) were read for comparison. The natural cubic spline is the textbook
  method (C. de Boor, "A Practical Guide to Splines", Springer 2001; J. Stoer and R. Bulirsch,
  "Introduction to Numerical Analysis", Springer 2002); Siril's curves offer one as well and were
  read for the comparison. No code was taken from any of them.
- The range of tones of Curves uses the value, weight and Invert of Range Selection
  (`engine/src/process/tone_range.h`). The idea of limiting a curve to a range of tones inside the
  tool is that of the range masking of Siril's curves (`GPL-3.0-or-later`,
  https://gitlab.com/free-astro/siril, `src/filters/curve_transform.c`) and of the parametric masks
  of darktable (`GPL-3.0-or-later`, darktable user manual, "parametric masks",
  https://docs.darktable.org/usermanual/stable/en/darkroom/masking-and-blending/masks/parametric/);
  the value, the transitions at the limits and the defaults are Starbench's own. Read for comparison
  as well: the mask creation of Seti Astro Suite Pro (`GPL-3.0`, F. Marek,
  https://github.com/setiastro/setiastrosuitepro, `mask_creation.py`). No code was taken from any of
  them.
- SCNR (`engine/src/processes/green_cast_removal.cpp`). The four protection methods (average
  neutral, maximum neutral, additive mask, maximum mask), their formulas and the defaults (average
  neutral, amount 1, lightness preserved as CIE L\*) are those of the Siril documentation:
  Free-Astro Team, Siril 1.4.4 documentation, "Other Color Tools", section "Remove Green Noise" and
  its command rmgreen (2025), https://siril.readthedocs.io/en/stable/processing/colors.html. There
  the amount applies to the mask methods only; here it blends the neutral methods as well.
- Linear Fit (`engine/src/processes/linear_fit.cpp`). The limits follow two descriptions: the
  announcement of the tool LinearFit of PixInsight by Juan Conejero (Pleiades Astrophoto), thread
  "New Tool: LinearFit" of the PixInsight Forum, 10 September 2010,
  https://pixinsight.com/forum/index.php?threads/new-tool-linearfit.2236/, which also describes the
  line of least mean absolute deviation, defines the sampling interval as open at both ends and
  shows it from 0 to 0.92 in its example; and Siril's documentation of Linear Match (Team
  free-astro, "Linear Match", Siril 1.4 documentation,
  https://siril.readthedocs.io/en/stable/processing/lmatch.html), which fits by least squares and
  gives 0.92 as the default upper limit. The default High limit, 0.92, is the value both give.
- Balanced Stretch (`engine/src/processes/balanced_stretch.cpp`) takes the idea of fitting the
  black point on a cumulative histogram and choosing a target median from S. Dimant (darkarchon),
  Cloudy Nights, 24 July 2020, first post in topic 719344, section “EZ Soft Stretch”
  (<https://www.cloudynights.com/forums/topic/719344/>).
  [Deep Skies](https://deepskies.space/) credits S. Dimant and lists its edition under MIT.
  The regression interval, clipping limit, channel linking and adjustment rules are Starbench's
  own. The script was consulted only for a subsequent comparison. No code or interface text
  was taken.
- Arcsinh Stretch (`engine/src/processes/arcsinh_stretch.cpp`). The strength found for a background
  target (bisection), the black point from the sky, the highlights that turn white and the mix of
  the colour-keeping result with the stretch of each channel follow the method of VeraLux
  HyperMetric Stretch 1.5.2 by Riccardo Paterniti (GPL-3.0-or-later),
  https://gitlab.com/free-astro/siril-scripts. It is written from the description of that method,
  not translated from the script, and it differs from it: the black point is the median of the sky
  less a number of noise widths measured on the darker half of the sky's samples (measuring the
  noise on the darker half is after Statistical Stretch of Seti Astro Suite Pro, see
  [Sky background](methods/sky-background.md)), it is the lowest of the channels' own black points,
  the strength is the s of Lupton's curve without the script's offset, and the overflow rule of
  Lupton et al. stays in force after the highlights turn white. The default of the number of noise
  widths, 2.8, is the default Auto Stretch has for the same setting.
- Masked Stretch (`engine/src/processes/masked_stretch.cpp`). Masked stretching is an established
  technique among astrophotographers; the process is built from public descriptions of it, and no
  code was read. Juan Conejero (Pleiades Astrophoto) announced the tool MaskedStretch of PixInsight
  1.8.1 in the thread "New MaskedStretch Tool" of the PixInsight Forum, 23 January 2014,
  https://pixinsight.com/forum/index.php?threads/new-maskedstretch-tool.6420/, crediting the
  technique to Carlos Sonnenstein. V. Peris, "Dynamic Range and Local Contrast", tutorial, Pleiades
  Astrophoto, https://pixinsight.com/tutorials/NGC7023-HDR/, describes the earlier script of the
  technique the same way. C. van den Berge, CEDIC 2017, slide 30, shows the settings used here:
  https://www.cedic.at/arc/c17/dwn/pub/CEDIC17_L04_Christian_vd_Berge.pdf#page=30. Used from them:
  repeated weaker curves, each masked by the image the one before left; a background target; a black
  point by a share of the samples; limits for the background and a region to measure it in; the
  default values. The descriptions leave open how a step mixes, whether the limits act before or
  after the black point, and how the midtone is found. These parts are Starbench's own.
- Generalised Hyperbolic Stretch (`engine/src/processes/generalised_hyperbolic_stretch.cpp`,
  `hyperbolic_curve.h`, `hyperbolic_mapping.h`). The curves are those of D. Payne and M. Cranfield,
  taken from the documentation of their process module, version 3.0.4 (2023), sections 5.1 and 5.2,
  https://www.ghsastro.co.uk/doc/tools/GeneralizedHyperbolicStretch/GeneralizedHyperbolicStretch.html,
  and computed in other but equal forms. The names and defaults of the parameters and the ranges of
  the stretch factor and the local intensity follow the GHS program
  (https://github.com/mikec1485/GHS-Module, script https://github.com/mikec1485/GHS, GNU GPL
  version 3).
- Statistical Stretch and Star Stretch (`engine/src/processes/statistical_stretch.cpp`,
  `star_stretch.cpp`) follow the tools of the same names in Seti Astro Suite Pro (GPL-3.0,
  Franklin Marek, address above; `stat_stretch.py`, `star_stretch.py`, `imageops/stretch.py` and
  the pixel functions of `legacy/numba_utils.py` they call, read in version 2.2.3): the method,
  the curve of Star Stretch with its amount, the defaults, and the count of what the black point
  clips that the window of Statistical Stretch shows (`_clip_stats_numbers` and its use in
  `stat_stretch.py`). Both are written in Starbench's
  own terms on the midtone transfer function of `processes/midtone_transfer.h`; where they differ
  from the originals, the files say how. No code was taken.
  Colour keeping and Shadow falloff of Star Stretch follow the mix of VeraLux StarComposer
  (`GPL-3.0-or-later`, Riccardo Paterniti, https://gitlab.com/free-astro/siril-scripts,
  `VeraLux/VeraLux_StarComposer.py`, read in version 2.1.2 on 2026-12-20); its Profile hardness
  has the name of that script's setting but is Starbench's own curve. No code was taken.
- Detail-Preserving Stretch (`engine/src/processes/detail_preserving_stretch.cpp`) is Starbench's
  own method, built from published papers (the scale selection of E. Reinhard, M. Stark, P. Shirley
  and J. Ferwerda, ACM Transactions on Graphics 21 (2002), 267-276; the semi-saturation of E.
  Reinhard and K. Devlin, IEEE Transactions on Visualization and Computer Graphics 11 (2005), 13-24;
  the starlet transform of J.-L. Starck and F. Murtagh; the colour ratios of R. Lupton et al., PASP
  116 (2004), 133-137), with its knee, gate and the bound that keeps its curves rising derived for
  it. Read as well, nothing taken: J. Conejero, "MultiscaleAdaptiveStretch Released", PixInsight
  Development (Pleiades Astrophoto), 30 December 2025,
  https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-released.7/; V. Peris,
  "The MultiscaleAdaptiveStretch Tool", same site, 30 December 2025,
  https://pixinsight.net/dev/index.php?articles/the-multiscaleadaptivestretch-tool.6/; and V. Peris,
  "MultiscaleAdaptiveStretch Version 1.1 Released", same site, 27 January 2026, [release
  notes][mas-notes]. Also compared: WaveScale HDR and Statistical Stretch of Seti Astro Suite Pro
  (GPL-3.0, address above) and the stretches of Siril (`GPL-3.0-or-later`, address above). Nothing
  else was taken from any of them. The shared sky measure (`processes/sky_measure.h`) is that of
  Starbench's Statistical Stretch: the idea of measuring the noise of the sky on the darker half of
  the samples, and the black point a number of noise widths below the median and not below the
  darkest sample, are those of Statistical Stretch of Seti Astro Suite Pro; the noise width from the
  distance of the two medians is Starbench's own.
- The black point, white point and the midtone transfer function of Histogram Stretch and the
  stretches that use it (`engine/src/processes/midtone_transfer.h`) are as described in the Siril
  documentation, "Image stretching", section "Midtone Transfer Function Transformation (MTF)",
  equations 1 and 2, https://siril.readthedocs.io/en/stable/processing/stretching.html.
- Auto Stretch (`engine/src/processes/auto_stretch.cpp`). The Siril documentation ("Image
  stretching", address above) describes an automatic stretch with the same kind of settings, shadows
  clipping in sigma units below the background and a target background; the formulas here are
  derived independently. The defaults, 2.8 noise widths and a background of 0.25, are the defaults
  that the same documentation gives for that command: Free-Astro Team, Siril 1.4.4 documentation,
  "Commands", autostretch (2025), https://siril.readthedocs.io/en/stable/Commands.html.
- The display stretch of the image windows (`app/src/display_stretch_window.cpp`). Read, nothing
  taken: Free-Astro Team, Siril documentation, "Main Toolbar",
  https://siril.readthedocs.io/en/stable/GUI/toolbar.html, read 2026-12-12; Siril source,
  `src/filters/mtf.c` (GPL-3.0-or-later), https://gitlab.com/free-astro/siril, read 2026-12-12;
  Franklin Marek, Seti Astro Suite Pro, `src/setiastro/saspro/imageops/stretch.py` (GPL-3.0),
  https://github.com/setiastro/setiastrosuitepro, read 2026-12-12.
- The blend modes of layers (`engine/src/document/blending.cpp`) follow the W3C specification
  "Compositing and Blending Level 1" and ISO 32000-1 with the Adobe Supplement of 2009. For linear
  burn, linear light, vivid light and pin light, which these do not define, the formulas were
  checked against the layer modes of GIMP (`GPL-3.0-or-later`,
  app/operations/layer-modes/gimpoperationlayermode-blend.c, https://gitlab.gnome.org/GNOME/gimp)
  and the composite functions of Krita (`LGPL-2.1-or-later`,
  libs/pigment/compositeops/KoCompositeOpFunctions.h, https://invent.kde.org/graphics/krita), and
  the blend modes of Seti Astro Suite Pro (GPL-3.0, src/setiastro/saspro/layers.py, address above)
  were read for comparison. No code was taken from any of them; the rules for samples outside 0 to 1
  are Starbench's.
- Switching a mask of a layer (`engine/src/document/document.cpp`). Read on 2026-12-12, nothing
  taken: Seti Astro Suite Pro (GPL-3.0, Franklin Marek,
  https://github.com/setiastro/setiastrosuitepro, `src/setiastro/saspro/layers_dock.py` and
  `src/setiastro/saspro/gui/mixins/mask_mixin.py`), whose layers have no such switch.
- Dual-Band Separation (`engine/src/channels/dual_band.cpp`,
  `engine/src/processes/dual_band_separation.cpp`). The idea of removing the crosstalk of the
  colour filters by solving for the two lines is that of VeraLux Alchemy (Riccardo Paterniti,
  GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts, folder VeraLux, version 1.0.4
  compared on 2026-12-22), which names DBXtract (Raúl Hussein) as the origin of its separation.
  Alchemy solves red with green and red with blue, each pair with tabulated responses per camera,
  and takes a weighted average of the two O III values. The matrix from the user's curves, the
  weighted least squares of all three channels and the measured weights are Starbench's choice; no
  code and no table of it is used. Read as well: Siril's `extract_HaOIII`
  (`src/algos/extraction.c`, GPL-3.0-or-later, https://gitlab.com/free-astro/siril), which removes
  no crosstalk, and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  `src/setiastro/saspro/nbextract.py`), which fits a matrix of the same form from stars. No code
  of either is used.
- Continuum Subtraction (`engine/src/spectra/continuum_fit.cpp`,
  `engine/src/processes/continuum_subtraction.cpp`) takes the scale from the ratios of star
  fluxes as P. A. James et al., A&A 414 (2004) 23, and E. Schinnerer et al., ApJ 887 (2019) 49,
  describe it, and the weights of several continuum images from non-negative least squares
  (C. L. Lawson and R. J. Hanson, "Solving Least Squares Problems", 1974) with Tukey's biweight.
  That several continuum images are blended with weights that are not negative and are fitted
  to the stars is the same as in Seti Astro Suite Pro (address above; described in
  `src/setiastro/saspro/docs/continuum_subtract.html`, computed in
  `src/setiastro/saspro/imageops/continuum_calibration.py`). The script
  `processing/ContinuumSubtraction.py` of the Siril scripts (GPL-3.0, Adrian Knagg-Baugh and
  Dave Lindner, https://gitlab.com/free-astro/siril-scripts) was read for comparison. No code
  was taken from either.
- The colours of sources in Combine Channels and the process Add Narrowband
  (`engine/src/channels/channels.cpp`, `engine/src/processes/add_narrowband.cpp`) are written from
  the HSV hexcone of A. R. Smith, "Color gamut transform pairs", SIGGRAPH 1978, and the clipped
  median of E. Bertin and S. Arnouts, A&AS 117 (1996), 393. For comparison the RGB composition of
  Siril (`src/gui-gtk4/compositing.c`, read on 2026-12-11) and the narrowband integration of Seti
  Astro Suite Pro (`narrowbandintegration.py`, version 2.2.3) were read (addresses above), and the
  public descriptions of the NBColourMapper script by Mike Cranfield (PixInsight Forum, thread "New
  script: NBColourMapper", from 19 September 2023,
  https://pixinsight.com/forum/index.php?threads/new-script-nbcolourmapper.21673/) and a forum post
  on adding H-alpha to RGB (JoLo, PixInsight Forum, thread "Are narrowband and RGB workflows
  mutually exclusive?", 30 October 2015,
  https://pixinsight.com/forum/index.php?threads/are-narrowband-and-rgb-workflows-mutually-exclusive.8845/).
  Adding the line less its median, times a factor, to red is the same as in that forum post, and
  screening a narrowband image coloured by a hue into a colour image is the same as in
  `narrowbandintegration.py`; the clipped median as the background and its use in all three blends
  are Starbench's own. The script's code was not read, and its name, options, wording and layout are
  not taken over. No code was taken from any of them.
- LRGB Combination (`engine/src/processes/lrgb_combination.cpp`, `engine/src/channels/lrgb.h`).
  Replacing the lightness in CIE L\*a\*b\* is as Siril's documentation of RGB composition describes
  it (https://siril.readthedocs.io/en/latest/processing/rgbcomp.html). The luminance weight as a
  share of the lightness, the controls of lightness and saturation as midtones balances with 0.5 as
  the neutral value, the noise reduction of the chrominance and the option of uniform ranges of the
  channels follow the public descriptions of PixInsight's LRGBCombination by Juan Conejero
  (PixInsight Forum, Pleiades Astrophoto: "L-(L)RGB Combines", 5 May 2009,
  https://pixinsight.com/forum/index.php?threads/l-l-rgb-combines.1092/; "LRGB combination", 26
  October 2010, https://pixinsight.com/forum/index.php?threads/lrgb-combination.2409/; "Brain dead,
  I think", 17 January 2011, https://pixinsight.com/forum/index.php?threads/brain-dead-i-think.2667/);
  the defaults of lightness 0.5, weights of 1 and uniform ranges switched on are those the reply of
  2011 gives. The scales of the curves, the division by the largest weight, the wavelet, the noise
  estimate and the range rule are Starbench's own. The luminance ratio and the matching of the
  luminance by the ratio of medians are as in Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro), its documentation of luminance recombination. No
  code of these programs is used.
- The mosaic (`engine/src/mosaic/`: the sky grid, the reprojection onto it, the join) follows a
  study of mosaic tools made for Starbench. For it the mosaic code of Siril 1.4 (`GPL-3.0-or-later`,
  Team free-astro, https://gitlab.com/free-astro/siril; `src/registration/astrometric.c`,
  `applyreg.c`, `src/stacking/blending.c`, `median_and_mean.c`) and of Seti Astro Suite Pro
  (GPL-3.0, Franklin Marek, address above; `mosaic_master.py`) was read, and the user guide of SWarp
  (E. Bertin, https://www.astromatic.net/software/swarp). The map from the box to the field
  (`engine/src/mosaic/reprojection.cpp`) is the one of the montage reprojection in Siril 1.4
  (`src/registration/applyreg.c`) and of SWarp, which go from the output pixel to the input; no code
  of either is used. The idea of turning the automatic grid to the rotation of the smallest box is
  that of Siril's maximum framing (`src/registration/astrometric.c`) and is credited in the process;
  the centre of the automatic grid, the mean direction of the fields' centres, is the same as there.
  The finest scale, north up as the default and the search for the rotation are Starbench's own. The
  weighted mean of the join, with a feather that rises with the distance from the edge of the data
  and the inverse of the noise variance as a second weight, follows Siril's stacking
  (`src/stacking/blending.c`, `median_and_mean.c`); Seti Astro Suite Pro blends its panels by a
  distance feather as well, without a noise weight. The shape of the ramp, its width and the exact
  distances are Starbench's own. The distance transform of the feather is written from P. F.
  Felzenszwalb and D. P. Huttenlocher, Theory of Computing 8 (2012), 415-428; the projection from
  the FITS papers cited on [World coordinates](methods/world-coordinates.md#sources). No code was
  taken from any of them; [Join Fields](processes/field_join.md), [Mosaic
  placement](methods/mosaic-placement.md) and [Seams](methods/seams.md) describe the method in
  Starbench's terms.
- Match Fields (`engine/src/mosaic/match.cpp`) follows the joint matching of gains and planes over
  all overlaps: M. Brown and D. G. Lowe, International Journal of Computer Vision 74 (2007), 59-73,
  and Montage's `mBgModel` (California Institute of Technology, BSD-3-Clause,
  http://montage.ipac.caltech.edu). Read for it: `mosaic_master.py` of Seti Astro Suite Pro
  (`solve_global_panel_match`; its rules of holding a gain not pinned to 2 % and a slope without
  overlaps on both sides, and its weak priors for what the overlaps leave open, are taken as ideas
  and credited in the process; the limit of 2 % and the third of the half width from which an
  overlap counts as lying on one side are the same as there, the widths of the priors are
  Starbench's own) and `src/stacking/normalization.c` of Siril 1.4. The author's description of
  PixInsight's PhotometricMosaic script (J. Murphy, PixInsight Forum, thread "PhotometricMosaic
  4.0") was read for comparison. No ideas were taken from that description. The thread is at
  https://pixinsight.com/forum/index.php?threads/photometricmosiac-4-0.14838/. For Montage see
  https://irsa.ipac.caltech.edu/Montage/docs/m101tutorial.html. The robust weights are Huber's
  (1964) and Tukey's biweight (Beaton and Tukey, 1974). No code was taken from any of them.
- The placement refined from the stars of the overlaps (`engine/src/mosaic/placement.cpp`)
  follows the joint adjustment of Brown and Lowe (above). Read for it, at the versions of
  2026-12: Siril 1.4.5 (`src/registration/astrometric.c`, `applyreg.c`, `distorsion.c`), Seti
  Astro Suite Pro 2.2.3 (`src/setiastro/saspro/mosaic_master.py`, `seestar_mosaic.py` and its
  `docs/mosaic_master.html`) and
  the reference documents of PixInsight's MosaicByCoordinates and StarAlignment (Pleiades
  Astrophoto; descriptive text only). Nothing was taken from any of them.
- The colour channels aligned each by itself (`engine/src/frames/channel_alignment.cpp`, the
  option `align_channels` of registration) are Starbench's own: a shift and a scale per channel
  on top of the frame's transformation, fitted by weighted least squares to the stars of the
  channel paired with the reference's green. The size of the effect is computed from A. V.
  Filippenko, PASP 94 (1982), 715, in the form of B. Wehbe et al., arXiv:2103.02273 (2021), and
  Lensfun's tutorial on transversal chromatic aberration. Read, no code taken: Siril (team
  free-astro, `GPL-3.0-or-later`, https://gitlab.com/free-astro/siril; commit 6eda4f8d, 2026-12-11;
  `src/compositing/align_rgb.c`, `src/registration/applyreg.c`, and its documentation pages on the
  RGB composition, the registration and the commands, https://siril.readthedocs.io) and Seti Astro
  Suite Pro (GPL-3.0, Franklin Marek, address above; commit f7ae9f47, 2026-12-09;
  `src/setiastro/saspro/rgbalign.py`, `planetary_stacker.py`, `ser_stacker.py`). Taken as an idea:
  green as the target, as Seti Astro Suite Pro does.
  - Read as well, nothing taken: Pleiades Astrophoto (J. Conejero), "Arbitrary Distortion
    Correction with StarAlignment", undated,
    https://pixinsight.com/tutorials/sa-distortion/index.html.
  - Read as well, nothing taken: Pleiades Astrophoto, PixInsight forum, thread "WBPP - Is this a
    bug in the new option to debayer separate RGB channels for CFA images?", 2022-07-05 and
    2022-07-06,
    https://pixinsight.com/forum/index.php?threads/wbpp-is-this-a-bug-in-the-new-option-to-debayer-separate-rgb-channels-for-cfa-images.18778/.
  - Read as well, nothing taken: Pleiades Astrophoto, PixInsight forum, thread "Artifacts at
    bright stars", 2023-11-13 and 2023-11-14,
    https://pixinsight.com/forum/index.php?threads/artifacts-at-bright-stars.22082/.
- The sine of the resampling kernels (`engine/src/frames/resampling_kernel.h`, `resampling.comp`)
  is Starbench's own code for its Taylor series (M. Abramowitz and I. A. Stegun, "Handbook of
  Mathematical Functions", 4.3.65).
- The widening of the resampling kernels (`resampling_widening` in the same files) is the corrected
  hypotenuse without a fused multiplication and addition of C. F. Borges, "An Improved Algorithm
  for hypot(a,b)", arXiv:1904.09481 (2019), in the form the GNU C Library (`LGPL-2.1-or-later`,
  https://www.gnu.org/software/libc/) uses for `hypot`: the same expressions in the same order, on
  purpose, so that the results are the library's. They were written from knowledge of that form
  and compared with the library's results; its source was not opened for it.
  The square root on a device is Starbench's own code for Newton's method for the inverse square
  root, common knowledge,
  with a residual from exact products after T. J. Dekker, "A Floating-Point Technique for
  Extending the Available Precision", Numerische Mathematik 18 (1971), 224-242.
- The seam lines of Join Fields (`engine/src/mosaic/seam.cpp`) are written from F. Meyer and S.
  Beucher, Journal of Visual Communication and Image Representation 1 (1990), 21-46 (the
  watershed by flooding from markers) and P. Soille, IEEE Transactions on Pattern Analysis and
  Machine Intelligence 28 (2006), 673-683 (its use for mosaics). Siril 1.4.5
  (`src/stacking/blending.c`) and Seti Astro Suite Pro 2.2.3 (`mosaic_master.py`), which feather
  only, were read for comparison. Nothing was taken.
- The catalogue as the gauge of Match Fields (`engine/src/mosaic/anchor.cpp`) uses Starbench's own
  spectrophotometric colour calibration and star catalogue (Gaia DR3, see Reference data below). The
  idea of tying the tiles of a mosaic to one flux scale through the catalogue's spectra is that of
  J. Conejero's description of PixInsight's SpectrophotometricFluxCalibration for mosaics
  (PixInsight Forum, 2024-12-03; prose only). The post is in the forum thread "The New
  MultiscaleGradientCorrection Tool"; no code was read. Nothing else was read for it.
- Broadband Star Colour (`engine/src/processes/broadband_star_colour.cpp`). The idea of mapping
  narrowband star colours through black bodies is that of R. Raupach, Planck Star Color Mapping,
  https://github.com/DrRaupach/PSCM (GPL-3.0); no code used. The colours from the catalogue use the
  shared core of the colour calibration.
- Flux Calibration (`engine/src/spectra/flux_scale.cpp`,
  `engine/src/processes/flux_calibration.cpp`) is written from the AB system of J. B. Oke and
  J. E. Gunn (ApJ 266, 1983, 713), its synthetic form in photon counts of M. S. Bessell and
  S. Murphy (PASP 124, 2012, 140), the pivot wavelength of A. T. Tokunaga and W. D. Vacca (PASP
  117, 2005, 421), the keywords of the ESO Science Data Products Standard (ESO-044286 version 8,
  2022) and of the Hubble Space Telescope (STScI), and the accuracy of Gaia's spectra of
  P. Montegriffo et al. (A&A 674, 2023, A3); it uses Starbench's own stars, curves and robust fit
  of the colour calibration. Read as well, nothing taken:
  Pleiades Astrophoto, PixInsight Forum, thread "The New MultiscaleGradientCorrection Tool",
  posts by V. Peris (2024-11-30) and J. Conejero (2024-12-05),
  https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/.
  Siril (`src/algos/spcc.c`, `src/algos/photometric_cc.c`, `src/io/fits_keywords.c`) and Seti Astro
  Suite Pro
  (`src/setiastro/saspro/sfcc.py`), addresses above, were read for comparison; neither keeps a
  flux scale, and nothing was taken. No data of the catalogue is part of Starbench; the tests
  invent their stars and spectra.
- The curves of cameras and filters (`engine/src/spectra/`). Read for the design, nothing taken
  beyond the file format of Siril's curve database recorded below: Siril's photometric colour
  calibration (`src/gui/photometric_cc.c` of version 1.4, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro, `sfcc.py`). The average spiral galaxy as the
  preset white reference is the same as in Siril; the spectrum is another one.
- What an image's header suggests for the settings of the camera
  (`engine/src/processes/camera_suggestions.cpp`) uses the meaning of keywords as capture programs
  document or write them: `INSTRUME` as the camera's name, `FILTER` from the filter wheel and
  `BAYERPAT` in N.I.N.A. by Stefan Berg and contributors (MPL-2.0, https://github.com/isbeorn/nina,
  its documentation of the FITS keywords at
  https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/), and `INSTRUME` as the
  device's name and `BAYERPAT` where the sensor has a mosaic in the INDI library by Jasem Mutlaq and
  contributors (https://github.com/indilib/indi, `libs/indibase/indiccd.cpp`, GNU Library General
  Public License, version 2). `COLORTYP` with a pattern is a convention of other capture programs.
  Matching the names of cameras and filters is Starbench's own. No code was taken from either.
- The quick pass and the exact preview of the desktop application. Read as well, nothing taken:
  Pleiades Astrophoto, PixInsight Class Library reference, class `pcl::ProcessInterface`
  (descriptive text only),
  https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1ProcessInterface.html (read
  2026-12-11). Siril (GPL-3.0), "Region of Interest Processing",
  https://siril.readthedocs.io/en/latest/GUI/roi.html; Seti Astro Suite Pro (Franklin Marek,
  GPL-3.0), `src/setiastro/saspro/curve_editor_pro.py`,
  https://github.com/setiastro/setiastrosuitepro.
- The field evaluation of Star Measurement (`engine/src/stars/star_field.cpp`). As in the analysis
  of the focal plane of Seti Astro Suite Pro (Franklin Marek, GPL-3.0, address above,
  `image_peeker_pro.py`, compared on 2026-12-22), the ellipticities are separated into a part all
  stars share and a part along the radius that grows with r^2, the tilt and the curvature of the
  FWHM are fitted together, and a finding needs a least size and three standard errors. The
  defaults of the mosaic of crops (3 x 3 crops of 256 pixels, 4 pixels apart) are the same. The
  fits differ: there a weighted mean and separate lines, here one robust fit of all terms. No code
  of it is used.
  That a tilt is judged by the difference of the FWHM between the best and the worst corner, and
  counts from 10 % of the FWHM, follows Siril's documentation (Free-Astro Team, Siril 1.4.4, "Image
  Inspectors", section "Tilt", https://siril.readthedocs.io/en/stable/Image-inspection.html).
  Starbench takes the difference from a fitted surface; the limit of 20 % for a strong finding is
  its own. No code of Siril is used.
- Frame Review (`app/src/frame_review_*.{h,cpp}`) is Starbench's own design: reduced copies by
  area means, its cache, its stretch rule (the display stretch of the image windows) and the star
  measurement of Star Measurement. Read for comparison, at their versions of 2026-12: the
  documentation of Siril's sequences, plot and list of images (`GPL-3.0-or-later`, Team
  free-astro, https://siril.readthedocs.io/en/stable/Sequences.html,
  https://siril.readthedocs.io/en/stable/Plot.html) and the blink comparator of Seti Astro Suite
  Pro (GPL-3.0, Franklin Marek, https://github.com/setiastro/setiastrosuitepro,
  `src/setiastro/saspro/blink_comparator_pro.py` and `docs/blink.html`). No code was taken.
  The list and process entry are Starbench's own. For comparison see Siril's documentation of
  conversion (GPL-3.0-or-later, Team free-astro, 1.4.4,
  https://siril.readthedocs.io/en/stable/preprocessing/conversion.html) and
  Seti Astro Suite Pro (GPL-3.0, Franklin Marek, commit f7ae9f4 of 2026-12-09,
  `src/setiastro/saspro/blink_comparator_pro.py`, `src/setiastro/saspro/gui/main_window.py`,
  `src/setiastro/saspro/stacking_suite.py`).
  Its rejection rules, plots and sample of stars are its own design; the airmass from the
  altitude follows the published formula of K. A. Pickering, "The Southern Limits of the Ancient
  Star Catalog and the Commentary of Hipparchos", DIO 12 (2002), 3-27.
- Gradient Removal (`engine/src/processes/gradient_removal.cpp`). Applying the method of asymmetric
  least squares smoothing to the sky background of astronomical images is an idea after VeraLux Nox
  1.0.1 by Riccardo Paterniti (GPL-3.0-or-later), https://gitlab.com/free-astro/siril-scripts; no
  code of it was taken.
- Gradient Removal by Reference (`engine/src/processes/reference_gradient_removal.cpp`) is written
  from published papers: the joint fit of a scale and a smooth background of C. Alard and R. H.
  Lupton, ApJ 503 (1998), 325-331; the scale fitted on band-passed maps of M.-A. Miville-Deschenes
  and G. Lagache, ApJS 157 (2005), 302-323, and A. M. Meisner and D. P. Finkbeiner, ApJ 781 (2014),
  5; the Whittaker smoother of P. H. C. Eilers (2003) already used by Gradient Removal; the
  errors-in-variables correction of W. A. Fuller, "Measurement Error Models" (1987); the diagonal
  estimator of M. F. Hutchinson (1990) and C. Bekas, E. Kokiopoulou and Y. Saad (2007). The
  comparison at large scales after a multiscale median transform follows the published description
  of V. Peris, "Multiscale Gradient Correction", tutorial, Pleiades Astrophoto, 2020-04-08,
  https://pixinsight.com/tutorials/multiscale-gradient-correction/ (descriptive text only). The idea
  of bringing image and reference to one scale through their flux calibrations is that of the forum
  thread "The New MultiscaleGradientCorrection Tool" (PixInsight Forum, posts by V. Peris of
  2024-11-30,
  https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/;
  prose only); Starbench fits the scale from the structures both images show and takes the ratio of
  the flux factors only where these do not fix it. For the study the survey gradient correction of
  Seti Astro Suite Pro (GPL-3.0, Franklin Marek, address above;
  `src/setiastro/saspro/survey_gradient.py`) was read; its least coverage of a quarter of the field
  is taken as a value and credited in the process; the caution below 99 % coverage and the working
  grid of 1024 pixels are the same as there. No code was taken from any of them; [Gradient Removal
  by Reference](processes/reference_gradient_removal.md) describes the method in Starbench's terms.
  Its survey reference (`engine/src/catalogue/sky_survey.cpp`) is written from the paper of the map
  (D. P. Finkbeiner, ApJS 146 (2003), 407), the properties of the HiPS CDS/P/Finkbeiner, the
  description of the CDS's service hips2fits and the FITS Standard 4.0; how Seti Astro Suite Pro
  reads the map was read in `survey_gradient.py`, and no code was taken. Read as well, nothing
  taken: V. Peris, J. Conejero et al., "The Multiscale All-Sky Reference Survey Project",
  2023-11-12, https://pixinsight.com/doc/docs/MARS/MARS.html. Read as well, nothing taken: Pleiades
  Astrophoto, "MARS DR2", 2026-06-21, https://pixinsight.net/dev/index.php?articles/mars-dr2.18/. No
  reference data from these comparisons were fetched or inspected. For survey cutouts see [CDS
  hips2fits](https://alasky.cds.unistra.fr/hips-image-services/hips2fits).
- Drizzle Integration (`engine/src/frames/drizzle.cpp`, `engine/src/frames/drizzle_geometry.cpp`)
  is written from A. S. Fruchter and R. N. Hook, PASP 114 (2002), 144, and the documentation of
  AstroDrizzle (Space Telescope Science Institute): the exact square as the default, a Gaussian as
  an option and the weight map beside the result are those of the published method. Siril (team
  free-astro, GPL-3.0-or-later; its drizzle files are the BSD-3-Clause code of the Association of
  Universities for Research in Astronomy) and Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  address above) were read. As in both, raw colour frames are drizzled straight from their mosaic.
  As in Seti Astro Suite Pro, an ordinary integration is run first for the rejection, and each
  frame is drizzled with its own pattern and offsets. No code of either is used.
- The area all frames cover (`engine/src/frames/common_area.cpp`) is Starbench's own in the
  footprints from the samples or from the exact outline, the limiting frames, the record CAREAX..
  and the search from the samples with its refusal; the search for the largest rectangle under a
  histogram is the textbook method. Read for comparison, no code taken: Siril (GPL-3.0-or-later,
  Team free-astro, commit 6eda4f8d of 2026-12-11, `src/registration/applyreg.c`, function
  `compute_framing`, and the documentation of registration, commands, stacking and drizzle at
  https://siril.readthedocs.io/en/latest/), Seti Astro Suite Pro (GPL-3.0, Franklin Marek, commit
  f7ae9f47, `src/setiastro/saspro/stacking_suite.py`, whose share of the frames, largest rectangle
  of a count of the frames per pixel and equal crop of the drizzled result are taken as ideas; the
  share and the rectangle are credited in both processes, the crop in Drizzle Integration) and
  DeepSkyStacker (BSD-3-Clause,
  https://github.com/deepskystacker/DSS, commit 51b86ddb, `DeepSkyStackerKernel/StackingEngine.cpp`,
  function `computeSmallestRectangle`). Read as well, nothing taken: Pleiades Astrophoto,
  "ImageIntegration", generated 2014-02-18, copy of 2024-04-19,
  https://web.archive.org/web/20240419123811/https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html;
  Pleiades Astrophoto, PixInsight forum, "WBPP 2.5.4 released", 2022-11-21,
  https://pixinsight.com/forum/index.php?threads/wbpp-2-5-4-released.19604/. See also [The area all
  frames cover](procedures/common_area.md).
- Field Illumination (`engine/src/illumination/`). For stacks and the search (no code taken): IRAF,
  imcombine (iraf.readthedocs.io; NCOMBINE); Siril (the Free-Astro team, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril), `src/io/fits_keywords.c` (STACKCNT),
  `src/stacking/stacking.c` (the HISTORY of a stack), `src/core/preprocess.c` (the HISTORY of
  calibration), its documentation, "Path parsing" (siril.readthedocs.io), and its preprocessing
  scripts (`scripts/*.ssf`: folders biases, flats, darks, lights, process, masters); Seti Astro
  Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro),
  `stacking_suite.py` (IMAGETYP, STACKED, NSTACK, the choice of a master flat, the folder
  Master_Calibration_Files) and `stacking_intake.py` (recognising masters); and the published FITS
  keyword list of another implementation (SNAPSHOT, CALSTAT). The subfolders looked in are those the
  scripts and stacking of Siril and Seti Astro Suite Pro write masters to ("masters", "process",
  "Master_Calibration_Files"), and the usual ones of calibration files.
- Line Pattern Removal (`engine/src/frames/line_pattern.cpp`) is Starbench's own, written from
  published papers: the additive row offsets of CMOS read-out of L. Shao et al., Research in
  Astronomy and Astrophysics 24 (2024), 025021, doi:10.1088/1674-4527/ad1793; the binary
  segmentation of A. J. Scott and M. Knott, Biometrics 30 (1974), 507-512, with the statistic of
  a change in the mean of D. V. Hinkley, Biometrika 57 (1970), 1-17; the background cells already
  used by Gradient Removal. Read for comparison, nothing taken: Siril (GPL-3.0-or-later, Team
  free-astro, https://gitlab.com/free-astro/siril, `src/filters/banding.c`), Seti Astro Suite Pro
  (GPL-3.0, Franklin Marek, https://github.com/setiastro/setiastrosuitepro,
  `src/setiastro/saspro/banding_blaster.py` and `blemish_blaster.py`), both read 2026-12-12;
  B. J. Rauscher, PASP 136 (2024), 015001; the JWST pipeline's documentation of Clean Flicker
  Noise, https://jwst-pipeline.readthedocs.io/en/latest/jwst/clean_flicker_noise/main.html.
  Read as well, nothing taken: V. Peris, "Correcting Defective Lines in PixInsight", Pleiades
  Astrophoto, 2019-12-23, https://pixinsight.com/tutorials/LDD-LPS/. No code was taken.
- Halo Removal (`engine/src/processes/halo_removal.cpp`) is Starbench's own, written from
  published papers: the extended profile in rings with other sources masked of R. Infante-Sainz,
  I. Trujillo and J. Roman, MNRAS 491 (2020), 5317, arXiv:1911.01430; the half-sample mode of
  D. R. Bickel and R. Fruehwirth, Computational Statistics & Data Analysis 50 (2006), 3500,
  arXiv:math/0505419; the power-law aureole of R. Racine, PASP 108 (1996), 699, and I. R. King,
  PASP 83 (1971), 199; the profile form of A. F. J. Moffat, A&A 3 (1969), 455; the halo models
  and reflections of C. T. Slater, P. Harding and J. C. Mihos, PASP 121 (2009), 1267. The papers
  are named in the source and on the page of [Halo Removal](processes/halo_removal.md); the
  process carries no credits, as
  it takes no code. For the study that preceded it the
  manual of GNU Astronomy Utilities ("PSF construction and subtraction", GPL-3.0,
  https://www.gnu.org/software/gnuastro/manual/) and the halo tool of Seti Astro Suite Pro
  (GPL-3.0, Franklin Marek, https://github.com/setiastro/setiastrosuitepro,
  `src/setiastro/saspro/halobgon.py`, which darkens through a mask and models no profile) were
  read; nothing was taken from either. [Halo Removal](processes/halo_removal.md) describes the
  method.
- Pixel Math (`engine/src/processes/pixel_math.cpp`). Read for the syntax of other images, their
  channels, new images and other sizes: Siril (Team free-astro, GPL-3.0-or-later,
  https://gitlab.com/free-astro/siril), `src/pixelMath/pixel_math_runner.c`, and Seti Astro Suite
  Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro), `pixelmath.py`.
  No code was taken from either; the syntax and the rules are Starbench's own.
- Colour Ranges (`engine/src/processes/colour_ranges.cpp`) is Starbench's own, written from the
  colour-science literature and the generally known idea of editing hue and saturation by ranges
  of colours: the chroma plane and hue angle of R. C. Gonzalez and R. E. Woods, "Digital Image
  Processing" (3rd ed., 2008), the hexcone of A. R. Smith, SIGGRAPH 1978, the hue rotation about
  the grey axis of P. Haeberli, "Matrix Operations for Image Processing" (Grafica Obscura, 1993),
  the saturation about luminance of P. Haeberli and D. Voorhies (1994), the BT.709 luminance
  (ITU-R BT.709-6), the smoothstep of D. S. Ebert et al., "Texturing and Modeling: A Procedural
  Approach", and the series of sine and cosine of M. Abramowitz and I. A. Stegun,
  "Handbook of Mathematical Functions" (4.3.65, 4.3.66). No implementation of another program was
  read for it, and no code was taken.
- Convert to sRGB (`engine/src/processes/convert_to_srgb.cpp`,
  `engine/src/io/colour_profile.cpp`) is written from ICC.1:2022, ICC.1:2001-04 and
  IEC 61966-2-1. No code was taken from any source.
- Convolution (`engine/src/processes/convolution.cpp`, `convolution_kernel.cpp`,
  `engine/src/multiscale/convolution_2d.cpp`) is written from textbooks and papers: convolution
  and its borders from R. C. Gonzalez and R. E. Woods, "Digital Image Processing" (3rd ed.,
  2008), normalised convolution from H. Knutsson and C.-F. Westin (CVPR 1993), overlap-save from
  A. V. Oppenheim and R. W. Schafer, "Discrete-Time Signal Processing" (3rd ed., 2010), the error
  bound of the transform from N. J. Higham, "Accuracy and Stability of Numerical Algorithms"
  (2nd ed., 2002), the generalised normal shape from S. Nadarajah, Journal of Applied Statistics
  32 (2005), and the incomplete gamma function from the NIST Digital Library of Mathematical
  Functions (sections 8.7 and 8.9). The matrix templates are the standard kernels of these
  textbooks. No implementation of another program was read for it, and no code was taken.
- Images in data numbers (`engine/src/data_numbers.cpp`). Siril (GPL-3.0-or-later,
  `src/io/image_format_fits.c`) and Seti Astro Suite Pro (GPL-3.0) were read for how they scale
  floating-point files that hold counts. The fixed factor of 65535 is the same as Siril's; the
  rule that decides by the share of samples above 1 is Starbench's own. No code was taken from
  either.

## File formats

- Implement file formats from their published specifications, or use a library with a compatible
  licence.
- Process icons and project files use Starbench's own formats.
- The `ROWORDER` keyword is not part of the FITS Standard. It is a convention documented publicly by
  Siril and N.I.N.A. (`engine/src/io/fits_format.cpp`). `BAYERPAT`, `XBAYROFF` and `YBAYROFF`
  (`engine/src/frames/colour_filter_array.cpp`) are conventions documented publicly by capture
  programs, not part of the FITS Standard.
- The image weight property of XISF files (`engine/src/io/xisf_format.cpp`) is identified as a
  per-channel vector in Pleiades Astrophoto, "PixInsight 1.9.6 Lockhart Released", 2026,
  https://pixinsight.net/dev/index.php?articles/pixinsight-1-9-6-lockhart-released.28/. Starbench
  uses F64Vector and accepts F32Vector as well.

## Names and appearance

- Processes and parameters are called by the terms astrophotographers use for the methods; some of
  these are also the names other programs use. A name that another program gave its own tool is
  taken as written only where it has become the common term for the method, as SCNR (subtractive
  chromatic noise reduction) has; identifiers and file formats are Starbench's own.
- The user interface is Starbench's own design. Do not reproduce the distinctive look of another
  product.
- Starbench is not described or advertised as a copy of another product.
- Starbench's stand-in for Siril's Python module (`engine/src/scripts/sirilpy_stand_in.py`) keeps
  the names and forms of data of the published interface of `sirilpy` 1.1 (Siril's Python module,
  `GPL-3.0-or-later`, Team free-astro, https://siril.readthedocs.io/en/latest/Python-API.html), so
  that scripts written for Siril run unchanged where they keep to the part of that interface the
  stand-in serves; it refuses Siril's own commands. It was written from that documentation; no
  code of `sirilpy` was taken.
- The bridges (`engine/src/external/`) are written from the tools' published documentation and the
  output of their help options, not from their source code. For Siril (`siril.cpp`) these are its
  manual page and its command reference; for GraXpert (`graxpert.cpp`) its README and its --help
  (versions 3 and 4); for StarNet2 2.6 and newer (`starnet.cpp`) its command-line reference; for the
  RC-Astro tools (`rc_astro.cpp`) the integrator documentation that comes with the program and, for
  the options of each product, its parameter document (`rc-astro <product> --json`); for DeepSNR
  (`deepsnr.cpp`) the README.txt of its command-line package and its --help (version 1.3.2). The
  fields of StarNet2's progress events are not documented; the bridge takes "current" of "total"
  where an event has them, as version 2.6.2 sends them.
- For blind solving Plate Solve can run Skyshot (A. Jesionkiewicz,
  https://github.com/ashtree74/skyshot-solver), a blind plate solver whose code is under the Apache
  License 2.0, as a separate program (`engine/src/external/skyshot.cpp`,
  `engine/include/starbench/blind_solver.h`). Starbench writes a list of star positions for it and
  reads its JSON answer, from its documented command line (`docs/CLI.md` of skyshot-solver 0.1.0);
  that `ra` and `dec` of its answer are the position of the image's centre was checked in its source
  code, which its licence allows to be read. No code of Skyshot is in Starbench.

## Reference data

- Test and reference data committed to the repository are files with a known origin and a licence
  that allows redistribution.
- Output of closed third-party tools is not committed as benchmark or training data.
- The built-in curves over wavelength of the colour calibration (filters, sensor quantum
  efficiencies, white references; `engine/src/spectra/curve.cpp`) are computed from formulas and
  physical constants, so they carry no third-party data, except the measured white references
  below. A compiled data table needs terms that allow redistribution with the GPL program.
  Gaia passbands and spectra (CC BY-NC 3.0 IGO) are not bundled.
- The program ships seven files of Siril curves and five Starbench mono sensor profiles.
  The [optional Siril download](../data/curves/siril-spcc-database/README.md) supplies the
  remaining responses, including Canon and Nikon profiles. The original measurements, file
  names and identifiers are preserved. No profiles are regenerated or resampled on download.
  The five Starbench profiles share the monochrome IMX455 measurement in
  [Alarcon et al., Figure 10](https://arxiv.org/abs/2302.03700v2) under CC BY 4.0.
  See [digitisation and limitations](../data/curves/starbench/README.md).
  The [distribution review](data-licences.md) lists the evidence and
  remaining gaps, including the other camera and filter sources. The collection licence does
  not resolve all rights in individual data files.
  The reader of the collections' JSON format (`engine/src/spectra/curve_collection.cpp`) is written
  from the format's schema and documentation
  (`data/curves/siril-spcc-database/spcc-database-schema.json` and `UPSTREAM-README.md`).
- The camera table `data/curves/starbench/cameras.tsv` (which sensor each camera has, and whether
  it is a colour or a mono camera) holds facts, one line per camera, each taken on 2026-12-11
  from the camera maker's own product or specification page, whose address stands on the line:
  ZWO, Player One, QHYCCD, ToupTek, SVBONY, Altair, Moravian Instruments and SBIG. Only the
  camera's name, the sensor's name and the kind were noted; no text, picture or table of a page
  was copied, and a camera whose page did not state the sensor and the kind plainly, or could not
  be read, was left out. The table is licensed under the licence of this repository.
- A few values of a relation published in the literature, whose author states no licence and
  asks for a citation, are bundled on that condition: the citation stands next to the values, in
  this file and in the notices of every package. Each such case is named below.
- A bundled table is compiled in, generated by a committed script from the original files: the
  script names the files, where they are published and their SHA-256 sums, refuses other files
  and describes every change; the generated source file carries the SPDX identifier of the data's
  licence, the attribution and the checksums. The original files are not committed. The
  packages name the data in `THIRD-PARTY-NOTICES.txt` and carry the attribution and licence text
  in `licenses/`.
- Measured white references (`engine/src/spectra/measured_spectra_data.cpp`, written by
  `make_measured_spectra.py` next to it): `sun_reference_stis_002.fits` (CALSPEC) and
  `elliptical_template.fits`, `s0_template.fits`, `sa_template.fits`, `sb_template.fits`
  (Kinney-Calzetti atlas), from the REFERENCE-ATLASES collection of the Mikulski Archive for
  Space Telescopes, doi:10.17909/t9-khb7-4049, https://archive.stsci.edu/hlsp/reference-atlases.
  Licence: CC BY 4.0, as the collection's page states ("These HLSP data products are licensed for
  use under CC BY 4.0") and the archive's data use policy confirms for its high-level science
  products, whose terms "convey with the data" when they are passed on
  (https://archive.stsci.edu/publishing/data-use). Attribution: the ReDCaT Team at STScI and
  MAST, the DOI, and the papers of each spectrum (in its source note and in
  `packaging/licenses/reference-spectra.txt`). Changes: restricted in wavelength, averaged to
  2 nm, rescaled.
- The BP−RP temperature estimate in `engine/src/spectra/star_colour.cpp` implements the
  mathematical relation published by M. Montalto et al. in [The all-sky PLATO input
  catalogue](https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11)
  (2021), equation 4. The end corrections and inverse are Starbench's. The paper describes
  its calibration samples in section 5.1, including Pecaut and Mamajek for hot stars.
  The optional local reader supports E. E. Mamajek's “A Modern Mean Dwarf Stellar Color
  and Effective Temperature Sequence”, 2022.04.16. The requested credit to M. J. Pecaut
  and E. E. Mamajek, ApJS 208 (2013), 9, is in the notices. The reader was checked against a
  local reference file. The tests use artificial intermediate values. No sequence is shipped.
  The coefficients of the flux excess of BP and RP are those of
  M. Riello et al., A&A 649 (2021), A3.
- The letters that Annotation draws into pictures (`engine/src/annotation/glyph_table.cpp`,
  written by `make_glyph_table.py` beside it) are the outlines, advances and kerning of the
  characters it uses, from Inter 4.1 Regular and Medium (the program's interface font,
  `app/fonts/`) and Noto Serif 2.015 Italic (<https://github.com/notofonts/latin-greek-cyrillic>),
  both under the SIL Open Font License 1.1. The script names the font files and their SHA-256
  sums and refuses others; the table carries the SPDX identifier `OFL-1.1` and its checksum, which
  a test recomputes. The Noto Serif licence is in `packaging/licenses/noto-serif/OFL.txt`; the
  font files themselves are not committed. The styles Poster and Chart use the same table; no
  further font was added for them.
- The placement of Poster's callouts (`draw_poster` in `engine/src/annotation/scene.cpp`) follows
  the boundary labelling of M. A. Bekos, M. Kaufmann, A. Symvonis and A. Wolff, "Boundary
  labeling: Models and efficient algorithms for rectangular maps", Computational Geometry 36
  (2007) 215-236 (doi:10.1016/j.comgeo.2006.05.003; its full text read in the technical report
  2004-15 of the University of Karlsruhe, <https://publikationen.bibliothek.kit.edu/1000001841>):
  straight
  leaders to one side, matched to their places by the least total length, which has no
  crossing. The code is written from the paper; no code was taken.
- Chart's colours (`chart_colour`, computed by `check_colours.py`) take the palette of M. Okabe
  and K. Ito, "Color Universal Design (CUD): How to make figures and presentations that are
  friendly to colorblind people" (2008), as a guide (its yellow, orange, vermillion, bluish green,
  sky blue and reddish purple, lightened for a dark sky), and are checked with the simulation of
  Machado, Oliveira and Fernandes that `check_colours.py` cites.
- The catalogues that Annotation names objects and stars from are not bundled: OpenNGC (release
  v20260501, Mattia Verga, CC BY-SA 4.0, <https://github.com/mattiaverga/OpenNGC>), the IAU
  Catalog of Star Names (IAU Working Group on Star Names, edition of 2022-04-04, released under
  Creative Commons Attribution as its header says) and the Bright Star Catalogue, 5th Revised Ed.
  (D. Hoffleit and W. H. Warren Jr., 1991, VizieR V/50 from the Harvard mirror, no licence is
  stated). The programs download them when the user asks, pinned by length and SHA-256
  (`engine/src/annotation/object_catalogue.cpp`), and refuse a file that differs. The tests use
  invented rows in these formats; a picture's credit line names the catalogues.
- The optional sets of Annotation (`engine/src/annotation/catalogue_sets.cpp`) are tables of
  VizieR (CDS, Strasbourg) downloaded at the user's request from
  <https://vizier.cfa.harvard.edu/ftp/cats/>, pinned by length and SHA-256: S. Sharpless, ApJS 4
  (1959) 257 (VII/20); S. van den Bergh, AJ 71 (1966) 990 (VII/21); E. E. Barnard, Catalogue of
  349 dark objects in the sky (1927) (VII/220A); B. T. Lynds, ApJS 12 (1965) 163 (VII/9) and ApJS
  7 (1962) 1 (VII/7A); A. Acker et al., Strasbourg-ESO Catalogue of Galactic Planetary Nebulae
  (1992) (V/84); H. Arp, ApJS 14 (1966) 1 (VII/192); P. Hickson, ApJ 255 (1982) 382 (VII/213);
  P. Nilson, Uppsala General Catalogue of Galaxies (1973) (VII/26D); G. O. Abell, H. G. Corwin and
  R. P. Olowin, ApJS 70 (1989) 1 (VII/110A); and the constellation boundaries of E. Delporte
  (1930) as digitised in VI/49. The byte layouts the readers use are those the ReadMe files give.
  The conversion of positions of B1875 and B1950 to J2000 (`engine/src/annotation/sky_frames.cpp`)
  implements the IAU 1976 precession angles of J. H. Lieske, T. Lederle, W. Fricke and B. Morando,
  A&A 58 (1977) 1, in the form of J. Meeus, Astronomical Algorithms (2nd ed., 1998), equations
  21.3 and 21.4; galactic positions are turned with the matrix of the Hipparcos catalogue (ESA
  SP-1200, 1997, vol. 1, section 1.5.3). The names of the 88 constellations
  (`engine/src/annotation/constellations.cpp`) are the IAU's. The rule that joins overlapping
  markers and lets a larger marker's lines give way is Starbench's own, after looking at how
  published charts and other annotation programs draw nested nebulae; no code of theirs is used.
  The tests use invented rows in each layout, and known objects (M 31 at B1950, the galactic
  centre and pole) to check the conversions.
- The figure lines of the constellations (the set `constellation_lines` in
  `engine/src/annotation/catalogue_sets.cpp`, read by `read_constellation_lines` in
  `engine/src/annotation/constellations.cpp`) are not bundled: the programs download, at the
  user's request, `data/constellations.lines.json` of d3-celestial (Olaf Frohn, BSD-3-Clause,
  release tag v0.7.32 of 2020-09-13, the file last changed 2020-03-20,
  https://github.com/ofrohn/d3-celestial) from `raw.githubusercontent.com`, with the data readme
  and the licence, pinned by length and SHA-256. Its readme gives the IAU's constellation charts
  as the source of the lines, with name positions and some lines changed by its author, and the
  data at J2000; the charts were made with Sky & Telescope (R. Sinnott, R. Fienberg; figures by
  A. MacRobert after H. A. Rey) and are published by the IAU under CC BY 4.0 (its page of the
  constellations and its copyright page, read in the Internet Archive's copies of 2025-01-08 and
  2024-12-17, the pages themselves being gone). In issues 161 and 162 of the repository the
  author answered on 2026-12-04 that the IAU's data are credited under CC BY 4.0 in the short
  form; which lines he changed he did not name. The reading, the great-circle subdivision
  (spherical linear interpolation after K. Shoemake, "Animating Rotation with Quaternion
  Curves", SIGGRAPH 1985), the clipping (Y.-D. Liang and B. A. Barsky, "A New
  Concept and Method for Line Clipping", ACM Transactions on Graphics 3 (1984) 1-22) and the rule
  that stops a line short of its stars are written for Starbench. For comparison, at their
  versions of 2026-12: Siril (Team free-astro, GPL-3.0-or-later, `data/constellations.csv` and
  `src/io/annotation_catalogues.c`, and its documentation of annotations,
  https://siril.readthedocs.io/en/latest/astrometry/annotations.html) and Seti Astro Suite Pro
  (Franklin Marek, GPL-3.0, commit f7ae9f4 of 2026-12-09, `src/setiastro/saspro/skychart_engine.py`
  and `src/setiastro/data/skychart/README.md`); no code or data was taken from either.
  Read as well, nothing taken: Andrés del Pozo and Pleiades Astrophoto S.L., "PixInsight
  Reference Documentation | AnnotateImage", generated 2026-09-16,
  https://pixinsight.com/doc/scripts/AnnotateImage/AnnotateImage.html.
  The tests use invented figures only.
- The colours of Annotation's markers and designations (`kind_colour` in
  `engine/src/annotation/scene.cpp`) are assigned so that each contrasts with the light of its own
  kind of object (light blue on red emission nebulae, pink on blue reflection nebulae, yellow for
  clusters, amber for galaxies); `engine/src/annotation/check_colours.py` raises the CIE lightness
  of those whose contrast with the halo over a bright core would fall below 4.5, at the same hue,
  and checks their distances under simulated colour-vision deficiencies (G. M. Machado, M. M.
  Oliveira and L. A. F. Fernandes, IEEE TVCG 15 (2009), 1291).
- Annotation corrects five entries of OpenNGC in a table with a reason per entry (`corrections` in
  `engine/src/annotation/object_catalogue.cpp`): IC 434 loses the name "Flame Nebula", which atlases
  give to NGC 2024, and NGC 2024 receives it; IC 349 is given 0.5′ instead of the 25.7′ of the
  Merope Nebula around it; NGC 1432, listed as an HII region, and NGC 1435, listed without a kind,
  become reflection nebulae. Common names lose a leading "the" and have the Bright Star Catalogue's
  abbreviations of Bayer letters replaced by the Greek letter.
- The H-alpha all-sky map that Gradient Removal by Reference may take as its reference (D. P.
  Finkbeiner, ApJS 146 (2003), 407, from the surveys VTSS, SHASSA and WHAM) is not bundled. The
  programs fetch a cutout for the image's field at the user's request from hips2fits, the cutout
  service of the CDS (the HiPS CDS/P/Finkbeiner, CNRS/Unistra, ODbL-1.0,
  doi:10.26093/cds/aladin/3a4t-avb; NASA's SkyView states the map as public domain), keep it in
  the user's cache of the star catalogue, and say what they send (the field's centre, size and
  orientation). The acknowledgements the paper asks to carry on (those of its three surveys) and
  those of the CDS are in the notices (entry `halpha-map` of `cmake/StarbenchNotices.cmake`) and
  the About window; the process's credit lines name the paper, its three surveys and the CDS. A
  step keeps its fitted model, not the map. The
  survey tests answer with an invented map (`tests/survey_test_support.cpp`); no cutout of the
  real map is committed.
- The star catalogue's tests contain no rows of the Gaia catalogue. Their stars are invented (from a
  seeded generator in `tests/catalogue_test_support.cpp`) and answered in the format of the Gaia
  archive's TAP and DataLink services, which was taken from the archive's public documentation
  and from its answers to a few small queries; those answers are not committed.
- The answers of VizieR in `tests/data/catalogue/vizier_*.tsv` have the layout of real answers of
  the service (its lines of description, column descriptions and error lines, the columns'
  widths, decimals and nulls) and invented content: the stars are the invented ones of
  `gaia_archive_cone_sources.csv` beside them, in VizieR's columns, and the spectrum of one of
  them is invented as well, so they hold no row of the Gaia catalogue. The date of the answer is
  a placeholder, the request is cut to the service's address, and the contact address is left
  out. The error answers hold only the service's messages.

## Images

Sample and test images need a free licence or the written permission of their author.

[mas-notes]: https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-version-1-1-released.11/
