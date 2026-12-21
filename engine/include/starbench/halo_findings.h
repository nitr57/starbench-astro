// SPDX-License-Identifier: GPL-3.0-or-later

// What the process halo_removal measured about the halo of each bright star of a run, for a user
// interface or a script that shows it: the centre it found, the radii it used, the profile of the
// rings with its fit and its cap, the amplitude of each channel, and the cautions it gave; with
// several stars, how their models were separated and whether they share a shape. The process
// reports it as findings, a std::shared_ptr<const HaloRemovalFindings>, whenever it measured
// (also with Result: Halo model). Coordinates are those of starbench/star_measurement.h: the
// centre of the top left pixel is at (0.5, 0.5). The method is described at the top of
// engine/src/processes/halo_removal.cpp; starbench/halo_stars.h reads the list of stars and
// proposes the stars of an image.

#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view halo_removal_identifier = "halo_removal";

/// How far from the position given the process looks for the star's centre, in pixels.
inline constexpr double halo_search_radius = 16.0;

/// What a caution of the process is about, in the order of HaloRemovalFindings::warnings.
enum class HaloCaution {
    /// The halo could not be measured, and nothing was subtracted (the image was left as it is,
    /// or with Result: Halo model the model is 0): the reach leaves no room outside the core; too
    /// little sky lies between the reach and 1.25 times it; too few rings have enough pixels
    /// without a mask. (A position that is not set or lies outside the image is refused before
    /// the process runs.)
    no_room,
    no_background,
    no_rings,
    /// No star stands out at the position; the halo was measured about it as given.
    no_star,
    /// The reach crosses the edge of the frame (HaloRemovalFindings::edge_distance).
    edge,
    /// The free halo centre ended at its bound (HaloRemovalFindings::centre_bound).
    centre_at_bound,
    /// The background lies between 0.2 and 1 (HaloRemovalFindings::background): a linear image in
    /// the range 0 to 1 has its sky far lower. A background above 1 is that of an image whose
    /// samples are not scaled to that range, which says nothing of a stretch.
    stretched,
    /// Many pixels end below the background (HaloRemovalFindings::below_background).
    below_background,
    /// With Reflection disc: no disc worth the name was found (its edge does not stand out, or
    /// its amplitude lies within the noise in every channel), and none was subtracted
    /// (HaloDisc::found).
    no_disc,
    /// With Reflection disc: the disc's centre ended at its bound, or its outer radius at the
    /// largest the reach allows (HaloDisc::at_bound, HaloDisc::at_limit), and none was
    /// subtracted.
    disc_at_bound,
    /// With more than one star: the position found the same star as a position before it in the
    /// list, and the star is measured once (HaloRemovalFindings::same_as).
    same_star,
    /// With Wing shape: Shared: this star keeps a shape of its own, as its rings are too few to
    /// judge it or to measure its amplitude, or the shared shape fits them markedly worse than its
    /// own (HaloRemovalFindings::shape_shared, shape_misfit).
    own_shape,
    /// With Wing shape: Shared: fewer than two stars could share a shape, and each keeps its own
    /// (HaloShape::used).
    shape_refused,
    /// With more than one star: the models of the stars still changed after the last pass the
    /// separation allows (HaloRemovalFindings::settled).
    not_settled,
};

/// A source left out of the measurement (a neighbouring star, a compact spot, a spike or a part
/// attached to the star that the star detection found): the disc left out about its centre.
/// Its region, which for a spike reaches beyond the disc, is left out too
/// (HaloRemovalFindings::masked).
struct HaloNeighbour {
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;
};

/// A spoke left out of the measurement (a diffraction spike or a bleeding column): the pixels about
/// the star's centre whose direction lies between the two angles, in degrees from the direction of
/// rising x towards that of rising y (down the image), from HaloRemovalFindings::spoke_inner out
/// to the edge of the measured box; to may exceed 360 for a spoke across angle 0.
struct HaloSpoke {
    double from = 0.0;
    double to = 0.0;
};

/// A run of clipped pixels on one row (left as they are): row y, columns x_begin to x_end - 1.
struct HaloRun {
    std::size_t y = 0;
    std::size_t x_begin = 0;
    std::size_t x_end = 0;
};

/// One ring of the profile, in the units of the image's samples above the background plane.
struct HaloRing {
    /// The mean distance of the ring's pixels from the halo centre, and the ring's inner and outer
    /// radius.
    double radius = 0.0;
    double inner = 0.0;
    double outer = 0.0;
    /// The pixels of the ring that were measured (not masked, finite in every channel; beyond
    /// 256 pixels from the centre one in k * k, k the radius over 256, chosen by a hash of the
    /// position).
    std::size_t pixels = 0;
    /// Per channel (in the order of HaloRemovalFindings::channels): the median of the ring.
    std::vector<double> median;
    /// The median of the ring before the slope of the profile across it was taken out: the trend
    /// that the median, the mode and the quantile were measured without (interpolated between
    /// the rings' radii).
    std::vector<double> trend;
    /// The half-sample mode of the ring.
    std::vector<double> mode;
    /// The smooth monotone fit at the ring's radius (the power law without its constant).
    std::vector<double> fit;
    /// The lower envelope of the ring above that of the background: the ring's 10 % quantile
    /// (after the slope of the profile across the ring is taken out) plus 1.2816 noise widths,
    /// less the same of the background beyond the reach. The model never exceeds it where the cap
    /// is on; infinite where the ring has too few pixels for a quantile.
    std::vector<double> cap;
    /// The noise width of one pixel in the ring.
    std::vector<double> noise;
    /// The model at the ring's radius, at strength 1, before the taper and the core; between the
    /// rings it is interpolated, and where the cap is on it stays at each pixel below the cap of
    /// the pixel's ring, moved across the ring by the trend; it is never below 0.
    std::vector<double> model;
    /// With Reflection disc: per channel the mean of the disc's model (at strength 1, after its
    /// cap, before the taper and the core) over the ring's measured pixels, 0 where no disc was
    /// subtracted; the median, mode, fit, cap and model above are then those of the image with
    /// the disc's model taken out. Empty without the option.
    std::vector<double> disc;
    /// With shared channels: the median of the ring in the sum of the channels less the sum of
    /// their background planes, from which the shared shape is measured (not the sum of the
    /// channels' medians), and the fit of the shape at the ring's radius, in the units of that
    /// sum. NaN with independent channels, where the ring has too few pixels and where no fit was
    /// made.
    double shared_median = std::numeric_limits<double>::quiet_NaN();
    double shared_fit = std::numeric_limits<double>::quiet_NaN();
};

/// The power law fitted to one profile (see HaloRemovalFindings::fits).
struct HaloFit {
    /// Whether the power law was fitted: it needs 5 measured rings. Without it the model follows
    /// the rings throughout.
    bool fitted = false;
    /// The exponent and the core radius r0 of the shape A (1 + (r / r0)^2)^(-alpha / 2); NaN
    /// where no fit was made.
    double alpha = std::numeric_limits<double>::quiet_NaN();
    double r0 = std::numeric_limits<double>::quiet_NaN();
    /// The radius at which the model goes over from the free ring statistic to the fit (see
    /// HaloRemovalFindings::blend_radius).
    double blend_radius = 0.0;
};

/// The reflection disc (the option Reflection disc): the defocused image of the entrance pupil
/// that a reflection between a filter or the sensor's window and the sensor throws about a bright
/// star, a disc of nearly even brightness with a sharp edge, often with a central hole (the
/// shadow of a secondary mirror), often coloured, and off the star where the star lies off the
/// optical axis. Its model in channel c at the distance q from its centre is amplitude[c] times
/// 0.5 (1 - tanh((q - outer) / softness)) - 0.5 (1 - tanh((q - inner) / softness)), the second
/// term only where inner > 0; the geometry is shared by the channels. Coordinates as those of
/// the star.
struct HaloDisc {
    /// Whether the option was on and the halo measured far enough for the disc to be sought.
    bool sought = false;
    /// Whether the outer edge stood out all round (edge_significance at least
    /// halo_disc_edge_level).
    bool edge_found = false;
    /// Whether a disc was found and subtracted: its edge stood out, its centre did not end at its
    /// bound nor its outer radius at its limit, and its amplitude stood out of the noise in at
    /// least one channel (HaloCaution::no_disc or HaloCaution::disc_at_bound otherwise).
    bool found = false;
    /// Where the search began (the position given, or the star's centre) and how far from there
    /// the centre may lie, in pixels.
    double start_x = 0.0;
    double start_y = 0.0;
    double bound = 0.0;
    /// The centre, the outer radius, the radius of the hole (0 for none) and the softness of the
    /// edges, in pixels: as fitted where an edge stood out, otherwise those the search ended on
    /// (softness NaN); NaN where nothing was sought.
    double x = std::numeric_limits<double>::quiet_NaN();
    double y = std::numeric_limits<double>::quiet_NaN();
    double outer = std::numeric_limits<double>::quiet_NaN();
    double inner = std::numeric_limits<double>::quiet_NaN();
    double softness = std::numeric_limits<double>::quiet_NaN();
    /// How far the outer edge stands out all round, from what the fitted wing leaves summed over
    /// the channels in noise widths: in 8 sectors about the centre the median of a band just
    /// inside the edge less that of a band just outside, over its error; the lower quartile of
    /// these, shrunk where the sectors' steps differ much in height (as those of structure do).
    /// NaN where the search found no edge to fit.
    double edge_significance = std::numeric_limits<double>::quiet_NaN();
    /// Per channel: the amplitude subtracted (0 where the channel has no disc worth the name),
    /// the amplitude as fitted (it may lie below 0), and how far the channel's edge stands out,
    /// measured as edge_significance on that channel alone. A channel's disc is subtracted where
    /// the edge was found, the geometry is not at a bound, its significance reaches
    /// halo_disc_amplitude_level and its fitted amplitude is above 0. Empty where the search
    /// found no edge to fit.
    std::vector<double> amplitude;
    std::vector<double> fitted;
    std::vector<double> significance;
    /// Per channel: the share of the disc's pixels whose model the cap lowered (0 where the cap is
    /// off or no disc was subtracted).
    std::vector<double> capped;
    /// Whether the centre ended at its bound, and the outer radius at the largest the reach
    /// allows (the reach less its taper and the centre's distance from the halo's).
    bool at_bound = false;
    bool at_limit = false;
};

/// The significance of the outer edge (HaloDisc::edge_significance) from which a disc is fitted,
/// and that of a channel's amplitude (HaloDisc::significance) from which it is subtracted.
inline constexpr double halo_disc_edge_level = 5.0;
inline constexpr double halo_disc_amplitude_level = 3.0;

/// The wing shape the stars of a run share (Wing shape: Shared): per channel the power law
/// (1 + (r / r0)^2)^(-alpha / 2) fitted to the rings of every star that shares it at once, each
/// star with an amplitude and a constant of its own; with Shared channels one shape from the sum
/// of the channels, the same for every channel.
struct HaloShape {
    /// Whether the option was on and at least two stars were measured.
    bool sought = false;
    /// Whether at least two stars share it (HaloCaution::shape_refused otherwise).
    bool used = false;
    /// The stars that share it, by their place in the list.
    std::vector<std::size_t> stars;
    /// Per channel (in the order of HaloRemovalFindings::channels) the exponent and the core
    /// radius; empty where it is not used.
    std::vector<double> alpha;
    std::vector<double> r0;
};

/// How much worse the shared shape may fit a star's rings than the star's own power law, as the
/// mean increase of the robust loss per ring (HaloRemovalFindings::shape_misfit), for the star to
/// share it. Stars of one shape stay below 0.5 on the test frames and on real frames; a star of
/// another shape lies far above it.
inline constexpr double halo_shape_misfit_limit = 1.0;

/// The most passes of the separation of several stars, and the change of a model below which
/// they have settled: in noise widths of the background, or in hundredths of the model where
/// that is larger (HaloRemovalFindings::change). Half a noise width lies below what the
/// separation errs by near overlapping halos on the test frames (tests/halo_removal_test.cpp).
inline constexpr std::size_t halo_most_passes = 4;
inline constexpr double halo_settled_change = 0.5;

/// What halo_removal measured. With one star, all of it is that star's; with several, the fields
/// down to disc are those of the first star of the list (Star x and Star y), stars holds those of
/// every star, and the warnings and the cautions are those of the whole run.
struct HaloRemovalFindings {
    /// False where the halo could not be measured (nothing was subtracted); the reason is among
    /// the warnings, and only what was found before it failed is set: the position, the centre
    /// and the radii always, the masks where they were made, the background of the channels
    /// measured.
    bool measured = false;
    /// The position given.
    double given_x = 0.0;
    double given_y = 0.0;
    /// Whether a star stood at the position (its peak at least 5 noise widths above its
    /// surroundings within the search radius); without one the halo is measured about the
    /// position as given.
    bool star_found = false;
    /// Whether the star's top is flat (clipped at the white point).
    bool saturated = false;
    /// The star's centre.
    double star_x = 0.0;
    double star_y = 0.0;
    /// The centre of the halo: the star's centre, or with a free halo centre the centre found
    /// within the bound.
    double halo_x = 0.0;
    double halo_y = 0.0;
    /// The radius of the core about the star's centre, left as it is (the model rises from 0 at
    /// it to its full value at 1.5 times it).
    double core_radius = 0.0;
    /// The reach: the model goes to 0 there, with a taper over its outer 15 %. The background
    /// plane is fitted from reach to 1.25 times it.
    double reach = 0.0;
    /// Whether the reach was found from the profile (Reach 0).
    bool reach_automatic = false;
    /// The radius at which the model goes over from the free ring statistic to the smooth fit
    /// (half of each); the inner radius of the rings (1.5 times the core radius) where the fit is
    /// used everywhere, the reach where it is used nowhere (also where no fit was made).
    double blend_radius = 0.0;
    /// Whether the power law was fitted: it needs 5 measured rings. Without it the model follows
    /// the rings throughout.
    bool fitted = false;
    /// The exponent of the fitted power law and its core radius r0, of the shape: the profile
    /// A (1 + (r / r0)^2)^(-alpha / 2); NaN where no fit was made.
    double alpha = std::numeric_limits<double>::quiet_NaN();
    double r0 = std::numeric_limits<double>::quiet_NaN();
    /// Whether all channels share one shape (with an amplitude each). blend_radius, fitted, alpha
    /// and r0 above are those of the shared shape; with independent channels those of the first
    /// channel, and fits holds every channel's.
    bool shared = true;
    /// Per channel: its fit and blend radius; with shared channels each is the shared shape's.
    /// Empty where the halo could not be measured.
    std::vector<HaloFit> fits;
    /// "the image" for one channel, "the red channel" and so on.
    std::vector<std::string> channels;
    /// Per channel: the amplitude of the shared shape (1 for independent channels), the level
    /// of the background plane at the halo centre and the noise width of a pixel there.
    std::vector<double> amplitudes;
    std::vector<double> background;
    std::vector<double> background_noise;
    /// The rings from the core to the reach.
    std::vector<HaloRing> rings;
    /// Per channel: the share of the rings whose model the cap lowered.
    std::vector<double> rings_capped;
    /// Per channel: the share of the pixels between the core and the reach that the pixel clamp
    /// lowered; 0 where the clamp is off.
    std::vector<double> pixels_clamped;
    /// Per channel: the share of the measured pixels between 1.5 times the core and the reach
    /// that lie more than 2 widths below the background plane after the correction, and the
    /// share of the pixels beyond the reach (from it to 1.25 times it) that lie so far below it
    /// in the image as given: about 2.3 % for noise alone. The width is that of the background
    /// (noise and structure, 1.4826 times the MAD of the pixels beyond the reach, at least the
    /// noise), within the reach the noise of the pixel's ring where that is larger: near a
    /// bright halo its own photon noise widens the spread, which says nothing of a subtraction.
    std::vector<double> below_background;
    std::vector<double> below_background_beyond;
    /// The distance from the halo's centre, about which the rings run, to the nearest edge of the
    /// frame, and the bound of a free halo centre (0 where the centre is not free).
    double edge_distance = 0.0;
    double centre_bound = 0.0;
    /// What the measurement left out, for an overlay: the neighbouring sources, the spokes about
    /// the star's centre from spoke_inner (half the core radius) outwards, the clipped pixels (in
    /// any channel; never changed), and every pixel left out by these masks, the regions of the
    /// sources and the clipped pixels grown by 2 pixels among them, as runs along the rows. All
    /// lie in the box of 1.25 times the reach about the star (with a free halo centre, plus its
    /// bound). Besides these, pixels without a value and the core are left out.
    std::vector<HaloNeighbour> neighbours;
    std::vector<HaloSpoke> spokes;
    double spoke_inner = 0.0;
    std::vector<HaloRun> clipped;
    std::vector<HaloRun> masked;
    /// Whether the lists above hold everything: each keeps at most 100000 entries, so that the
    /// findings stay small for a mask in many pieces; the measurement leaves out every masked
    /// pixel either way.
    bool overlay_complete = true;
    /// The reflection disc (the option Reflection disc); HaloDisc::sought is false without it.
    HaloDisc disc;
    /// The place of the star in the list, from 0 (Star x and Star y; then the positions of More
    /// stars in their order), and its place in the order in which the stars are measured: the
    /// brightest first (a clipped star before the others, by the radius of its flat top, the
    /// others by their height), equals in the order of the list.
    std::size_t index = 0;
    std::size_t order = 0;
    /// Where the position found the same star as a position before it in the list (centres
    /// within 2 pixels): the place of that one; the star is not measured a second time.
    std::optional<std::size_t> same_as;
    /// With Wing shape: Shared: whether the star's wing follows the shape the stars share
    /// (HaloRemovalFindings::shape), with an amplitude of its own from its inner rings (those
    /// where the halo stands at least 5 times their scatter above the background), and on how
    /// many rings that amplitude was measured (0 where it was not).
    bool shape_shared = false;
    std::size_t amplitude_rings = 0;
    /// With Wing shape: Shared: how much worse the shared shape fits the star's rings than its
    /// own power law, as the mean increase of the robust loss per ring; NaN where the star was
    /// not judged (too few rings). The star shares the shape where it stays within
    /// halo_shape_misfit_limit.
    double shape_misfit = std::numeric_limits<double>::quiet_NaN();
    /// The cautions about this star (with several stars, those of the star alone in its entry of
    /// stars; at the top those of the whole run), and what each is about.
    std::vector<std::string> warnings;
    std::vector<HaloCaution> caution_kinds;

    /// Every star of the run in the order of the list, the first included, each with its own
    /// findings (its own stars empty); one entry for one star.
    std::vector<HaloRemovalFindings> stars;
    /// How many passes the separation of the stars took, and whether their models settled:
    /// each star is measured on the image less the models of the others, and the passes repeat
    /// until no model changes by more than halo_settled_change, at most halo_most_passes times
    /// (1 and true for one star).
    std::size_t passes = 1;
    bool settled = true;
    /// The largest change of a star's model in the last pass, in noise widths of its background
    /// or in hundredths of the model where that is larger; 0 for one star.
    double change = 0.0;
    /// The shape the stars share (Wing shape: Shared); HaloShape::sought is false without it.
    HaloShape shape;
};

/// The share of pixels below the background by which HaloRemovalFindings::below_background must
/// exceed below_background_beyond for the process to warn that the halo may be over-subtracted or
/// the structure beneath taken with it.
inline constexpr double halo_below_background_warning = 0.08;

} // namespace starbench
