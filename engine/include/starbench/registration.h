// SPDX-License-Identifier: GPL-3.0-or-later

// Registering frames: matching the stars of a frame with those of a reference frame without
// knowing how the frame is shifted, turned or scaled, estimating the transformation between them,
// and resampling the frame onto the reference's grid, so that the frames can be combined pixel by
// pixel. See docs/procedures/star_alignment.md for the method, the thresholds and the literature.
//
// Coordinates are those of starbench/star_measurement.h: the centre of the top left pixel is at
// (0.5, 0.5).

#pragma once

#include <starbench/frame_io.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/publication.h>
#include <starbench/star_measurement.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The kind of transformation fitted to the pairs of stars.
enum class TransformModel {
    /// Shift, rotation and one scale (4 parameters); mirrored too when allowed.
    similarity,
    /// Any linear map and a shift (6 parameters): besides a similarity, different scales along
    /// two directions and shear, which the differential refraction of the atmosphere causes.
    affine,
    /// A homography (8 parameters): an affine map with perspective, as a sensor tilted against
    /// the focal plane gives; between frames taken on both sides of the meridian the tilt seen
    /// from the sky turns by 180 degrees, and only this model follows it. Used only where the
    /// stars show perspective, otherwise the affine map is fitted (StarMatchingOptions::model).
    projective,
};

[[nodiscard]] std::string_view transform_model_identifier(TransformModel model) noexcept;
[[nodiscard]] std::optional<TransformModel> transform_model_from_identifier(std::string_view text);

/// What the matrix of a transformation leaves of the stars' offsets: the distortion of the
/// optics that differs between the frame and the reference (a field that is not flat, the
/// distortion of a lens seen through another rotation after a meridian flip, another camera or
/// telescope). A thin-plate spline with smoothing, fitted to the offsets of the pairs of stars
/// after the matrix and added to it (see docs/methods/distortion-spline.md):
///
///     d(p) = a0 + a1 u + a2 v + sum_i w_i phi(|(u, v) - n_i|),   phi(r) = r^2 ln r,
///
/// for each axis, with (u, v) = (p - centre) / scale and the nodes n_i in the same normalised
/// coordinates. A point p outside the nodes' bounds is taken at the nearest point of the bounds,
/// so that the correction is held constant beyond the stars that measure it.
struct DistortionModel {
    /// The normalisation of reference coordinates.
    std::array<double, 2> centre{0.0, 0.0};
    double scale = 1.0;
    /// The rectangle of the nodes in reference pixels: left, top, right, bottom.
    std::array<double, 4> bounds{0.0, 0.0, 0.0, 0.0};
    /// The nodes in normalised coordinates, and the weights of each for x and y.
    std::vector<std::array<double, 2>> nodes;
    std::vector<std::array<double, 2>> weights;
    /// The affine part for x and for y: a0, a1, a2.
    std::array<double, 3> affine_x{0.0, 0.0, 0.0};
    std::array<double, 3> affine_y{0.0, 0.0, 0.0};
    /// The smoothing chosen by cross-validation (in normalised units).
    double smoothing = 0.0;
    /// The largest correction within the bounds, in pixels.
    double largest = 0.0;

    /// The correction at a point of the reference, in pixels of the frame.
    [[nodiscard]] std::array<double, 2> displacement(double x, double y) const noexcept;
};

/// A transformation that takes a point of the reference to the same point of the sky in the
/// frame: (x', y', w) = matrix (x, y, 1), the point (x' / w, y' / w), plus the correction of the
/// distortion at (x, y) if there is one. The last row of the matrix is (0, 0, 1) for similarity
/// and affine transformations.
struct FrameTransform {
    TransformModel model = TransformModel::affine;
    /// Row by row.
    std::array<double, 9> matrix{1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    /// The correction of the distortion, if one was fitted (StarMatchingOptions::distortion).
    std::shared_ptr<const DistortionModel> distortion;

    /// The image of a point of the reference in the frame.
    [[nodiscard]] std::array<double, 2> apply(double x, double y) const noexcept;
    /// The point of the reference whose image is the point (x, y) of the frame: the inverse of
    /// the matrix, refined by fixed-point iteration where there is a distortion (to 1e-9 pixels,
    /// at most 50 rounds). Nothing where the matrix cannot be inverted there or the iteration
    /// does not converge. A drizzle integration maps the pixels of a frame with it.
    [[nodiscard]] std::optional<std::array<double, 2>> invert(double x, double y) const;
    /// The identity: the frame is the reference.
    [[nodiscard]] static FrameTransform identity(TransformModel model = TransformModel::affine);
};

/// What a transformation does, for the report: how the frame lies against the reference.
struct TransformSummary {
    /// Where the centre of the reference lies in the frame, minus that centre: the shift of the
    /// frame's content against the reference's, in pixels.
    double shift_x = 0.0;
    double shift_y = 0.0;
    /// The angle by which the content of the frame is turned against the reference, in degrees
    /// from -180 to 180, clockwise as the images are shown (x to the right, y downwards); the
    /// mean of the angles of the two axes for an affine map.
    double rotation = 0.0;
    /// The square root of the absolute determinant of the linear part at the centre: pixels of the
    /// frame per pixel of the reference (above 1 where the frame samples the sky more finely).
    double scale = 1.0;
    /// Whether the frame is mirrored against the reference (a negative determinant).
    bool mirrored = false;
};

/// The summary of a transformation in a reference of width x height pixels.
[[nodiscard]] TransformSummary summarise_transform(const FrameTransform& transform,
                                                   std::size_t width, std::size_t height) noexcept;

/// How the stars of a frame are matched with those of the reference.
struct StarMatchingOptions {
    /// The model fitted. Projective by default, which means: projective where the stars show
    /// perspective (at least 20 pairs, and the projective fit better than the affine one by a
    /// clear margin of an F test), as across a meridian flip with a slightly tilted sensor;
    /// affine otherwise, since perspective terms that the stars do not measure only add noise
    /// towards the corners. StarMatch::transform.model says which model was fitted.
    TransformModel model = TransformModel::projective;
    /// Whether a frame may be mirrored against the reference (another optical train with an odd
    /// number of mirrors). Off, mirrored solutions are not considered.
    bool allow_mirrored = false;
    /// How much the scale of a frame may differ from the reference's: 0.1 allows from 1 / 1.1 to
    /// 1.1. From 0 to 1.
    double scale_tolerance = 0.1;
    /// The fewest pairs of stars a transformation must rest on. At least 3, and at least as many
    /// as the model has parameters halved and rounded up.
    std::size_t minimum_pairs = 6;
    /// The distance in pixels within which a star of the frame and the image of a star of the
    /// reference are paired while the transformation is first verified; the fit then narrows it
    /// to five times the scatter of the pairs (at least 0.5 pixels). Above 0.
    double match_radius = 3.0;
    /// Whether the distortion the matrix leaves is corrected by a thin-plate spline
    /// (DistortionModel), where the stars show it: at least 30 pairs, and a spline that predicts
    /// pairs it was not fitted to clearly better than the matrix alone (cross-validation over its
    /// nodes, and a paired test on the pairs that are not nodes). Off by default, and then the
    /// matrix alone is fitted: the spline cannot tell a distortion from the shift that lopsided
    /// stars (coma, a tilted sensor) give the measured positions, which a meridian flip turns
    /// round. On frames of very little noise it follows that shift as well and gets no nearer to
    /// the true map; at a usual noise the paired test leaves the matrix alone there.
    bool distortion = false;
};

/// A pair of stars: indices into the stars of the reference and of the frame.
struct StarPair {
    std::size_t reference = 0;
    std::size_t frame = 0;
    /// The distance from the star of the frame to the image of the reference star, in pixels.
    double residual = 0.0;
};

/// The outcome of matching a frame's stars with the reference's.
struct StarMatch {
    FrameTransform transform;
    std::vector<StarPair> pairs;
    /// The root mean square and the largest of the residuals of the pairs, in pixels of the frame.
    double rms_residual = 0.0;
    double max_residual = 0.0;
    /// With a distortion model: the root mean square of the residuals of the same pairs with the
    /// matrix alone. Otherwise rms_residual.
    double rms_without_distortion = 0.0;
};

/// Matches the stars of a frame with those of the reference and fits the transformation from the
/// reference to the frame. Throws ProcessError with a message that says why if there are too few
/// stars or no transformation that pairs at least minimum_pairs stars, and ParameterError for
/// options outside their ranges. The result does not depend on anything but the star lists and
/// the options.
[[nodiscard]] StarMatch match_stars(const StarMeasurement& reference, const StarMeasurement& frame,
                                    const StarMatchingOptions& options = {});

/// How one colour channel of a frame lies against the frame's transformation, when the channels
/// are aligned each by itself (RegistrationOptions::align_channels): the dispersion of the
/// atmosphere moves the colours of every star apart along the vertical, by an amount that grows
/// as the object sinks, and the lateral colour of the optics gives each colour its own scale.
/// The channel's transformation is the frame's, followed in the frame by this scale about the
/// centre of the frame and this shift (channel_transform):
///
///     q_c = centre + scale (T(p) - centre) + shift.
///
/// See docs/methods/channel-alignment.md for the fit and its limits.
struct ChannelAlignment {
    /// What was fitted. shift_and_scale where the stars pin both, shift where they are too few
    /// for the scale, none where the channel has too few stars for either: the channel then
    /// keeps the frame's transformation (shift 0, scale 1).
    enum class Fit { none, shift, shift_and_scale };
    Fit fit = Fit::none;
    /// In pixels of the frame, x to the right, y downwards.
    double shift_x = 0.0;
    double shift_y = 0.0;
    /// The ratio of the channel's scale to the frame's, about the centre of the frame.
    double scale = 1.0;
    /// The standard errors of the shift along each axis (their root mean square, pixels) and of
    /// the scale; 0 where nothing was fitted.
    double shift_error = 0.0;
    double scale_error = 0.0;
    /// The stars found in the channel, and the pairs with the stars of the reference the fit
    /// rests on, with their RMS residual in pixels; where nothing was fitted, the pairs that were
    /// found.
    std::size_t stars = 0;
    std::size_t pairs = 0;
    double rms_residual = 0.0;
};

[[nodiscard]] std::string_view channel_fit_identifier(ChannelAlignment::Fit fit) noexcept;
[[nodiscard]] std::optional<ChannelAlignment::Fit>
channel_fit_from_identifier(std::string_view text);

/// The transformation of a channel: the frame's transformation, then the channel's scale about
/// the centre of the frame of width x height pixels and its shift. The matrix and a distortion
/// model are changed so that the result is that composition exactly; with shift 0 and scale 1 it
/// is the frame's transformation, bit for bit.
[[nodiscard]] FrameTransform channel_transform(const FrameTransform& frame,
                                               const ChannelAlignment& channel, std::size_t width,
                                               std::size_t height);

/// Fits the shift and scale of a channel of a frame of width x height pixels against the frame's
/// transformation: the stars of the channel (frame_channel) are paired with the images under
/// the transformation of the stars of the reference's channel (reference_channel), as
/// match_stars pairs them, and the shift and the scale fitted to the pairs by weighted least
/// squares. Too few pairs for the scale fit the shift alone; too few for the shift (fewer than
/// options.minimum_pairs) fit nothing. Throws ParameterError for invalid options.
[[nodiscard]] ChannelAlignment fit_channel(const StarMeasurement& reference_channel,
                                           const StarMeasurement& frame_channel,
                                           const FrameTransform& frame, std::size_t width,
                                           std::size_t height,
                                           const StarMatchingOptions& options = {});

/// Resamples a frame onto the grid of a reference of width x height pixels: the result at the
/// pixel centre p is the frame interpolated at transform(p), with the kernels and the clamp of
/// starbench/layer_transform.h (widened where the transformation shrinks the frame). Pixels
/// whose source lies outside the frame are NaN. A sample of the frame that is not finite makes
/// NaN only the pixels whose source lies in that sample's pixel; elsewhere such samples are left
/// out and the weights of the others renormalised. The identity copies the samples. The light
/// the clamp changes is given back to the pixels near by, so that the sum of every channel is
/// that of the unclamped kernel (sampling/clamped_light.h), except where light the clamp made
/// finds too little above the bound within the reach to be taken from (a star's core beyond the
/// edge or in a hole), which keeps the clamped value. After that every pixel lies within the range
/// its first pass allowed, less the light taken from it: at or above the lowest lower bound of
/// the clamped pixels near by that took light from it, which can lie below its own (on the flank
/// of a star next to a ring; on a real frame up to 1.1 times the noise for pixels near the sky
/// level, 3.2 times on the flank of a star, and 0.17 times next to stars of 500 times the noise of
/// FWHM 1 to 2 pixels); no light is taken across a row or column without a value. The ringing
/// limit is the default of ResamplingOptions. The result has the frame's channels and metadata
/// and is the same with any number of threads.
[[nodiscard]] Image resample_frame(const Image& frame, const FrameTransform& transform,
                                   std::size_t width, std::size_t height,
                                   Interpolation interpolation = default_interpolation,
                                   const ExecutionContext& context = {});

/// How resample_frame interpolates.
struct ResamplingOptions {
    Interpolation interpolation = default_interpolation;
    /// How far a value of bicubic or Lanczos-3 interpolation may reach beyond the samples
    /// nearest the source point, as a share of how far the clamp to all samples used would let
    /// it: with n_lo and n_hi the lowest and highest of the nearest samples and s_lo and s_hi
    /// those of all samples with a weight, the value is limited to n_lo - t (n_lo - s_lo) and
    /// n_hi + t (s_hi - n_hi). The nearest samples are the two on each side of the source point
    /// along each axis (the four around it), and where the kernel is widened along an axis by a
    /// factor f of 2 or more (a reduction), floor(f) on each side along it: the samples within
    /// the widened kernel's central lobe, whose average the value is. 1 is the clamp of the
    /// layer transforms and the geometry processes alone; lower values keep the dark rings next
    /// to bright stars shallower, 0 limits every value to its nearest samples. From 0 to 1; 0.3
    /// by default, as wherever frames are resampled onto a reference or a sky grid
    /// (registration, the Preprocessing plan, the sky mosaic and Sky Grid Reprojection). The
    /// light the limited clamp changes is given back to the pixels near by
    /// (sampling/clamped_light.h, starbench/layer_transform.h "Ringing").
    double ringing_limit = 0.3;
};

/// resample_frame with the ringing limit. A distortion of the transformation is evaluated
/// exactly on a grid of 16 pixels of the reference and interpolated bilinearly in between (its
/// curvature is far too small for that to matter); the kernel is widened by the matrix alone,
/// while the reach within which the clamp's light is given back takes the distortion's
/// derivative into account (the widest over the cells of its grid).
[[nodiscard]] Image resample_frame(const Image& frame, const FrameTransform& transform,
                                   std::size_t width, std::size_t height,
                                   const ResamplingOptions& options,
                                   const ExecutionContext& context = {});

/// resample_frame with a transformation of its own for each channel (one per channel of the
/// frame): each channel is interpolated once, as resample_frame would with its transformation
/// alone, so the result is the same bit for bit as resampling each channel by itself.
[[nodiscard]] Image resample_channels(const Image& frame,
                                      std::span<const FrameTransform> transforms, std::size_t width,
                                      std::size_t height, const ResamplingOptions& options,
                                      const ExecutionContext& context = {});

/// Limits on the quality of a frame, below which register_frames leaves it out (status
/// rejected) instead of registering it. 0 switches a limit off; all are off by default. The
/// reference is never left out.
struct FrameAcceptance {
    /// The fewest stars a frame must have.
    std::size_t minimum_stars = 0;
    /// The largest median FWHM of its stars, as a multiple of the reference's (0, or 1 and more).
    double maximum_fwhm_ratio = 0.0;
    /// The largest median elongation of its stars (0, or 1 and more).
    double maximum_elongation = 0.0;
    /// The largest root mean square residual of the fit, in pixels.
    double maximum_rms_residual = 0.0;
};

using RegistrationImage = FrameImage;

/// What register_frames does.
struct RegistrationOptions {
    /// The reference frame. It may be one of the frames or another file; without it the
    /// reference is chosen among the frames (see choose_reference).
    std::optional<std::filesystem::path> reference;
    StarDetectionOptions detection;
    StarMatchingOptions matching;
    Interpolation interpolation = default_interpolation;
    /// ResamplingOptions::ringing_limit, 0.3 by default.
    double ringing_limit = 0.3;
    FrameAcceptance acceptance;
    /// Whether the colour channels of colour frames (three channels) are aligned each by itself:
    /// the stars of every channel are measured, the shift and scale of each channel against the
    /// frame's transformation fitted onto the stars of the reference's green channel, or of a mono
    /// reference (fit_channel), and each channel resampled with its own transformation
    /// (resample_channels), the reference's red and blue too. A channel with too few stars keeps
    /// the frame's transformation. Off, every frame is resampled with one transformation, as before
    /// the option existed; mono frames are never concerned.
    bool align_channels = false;
    /// Per-run open frames and result destinations (frame_io.h).
    FrameIO io = {};
};

/// Where and how register_frames writes its results: as CalibrationOutput of calibrate_frames.
struct RegistrationOutput {
    /// The folder for the results; made if it does not exist.
    std::filesystem::path directory;
    /// A result is named after its input: the input's name without extension, this suffix and
    /// the extension of the format. Must not be empty and must not contain a path separator.
    std::string suffix = "_registered";
    /// FITS or XISF; empty for the input's format if it is one of them, else FITS. The samples
    /// are written as 32-bit floating point.
    std::optional<FileFormat> format;
    /// Replace existing results. Without it a frame whose result exists fails. An input is never
    /// overwritten.
    bool overwrite = false;
    /// Stop at the first frame that fails: frames that have not started are left out.
    bool stop_on_error = false;
    /// Bytes for the frames worked on at once (about 50 bytes per pixel each).
    std::size_t memory_budget = default_frame_memory_budget();
    /// Write the registered frames. With both write_images and return_images off, only
    /// transformations are kept and a record must be given.
    bool write_images = true;
    /// The file of the registration record (starbench/registration_record.h), relative to the
    /// folder unless absolute; empty for none. Written when all frames are done, under a
    /// temporary name and renamed when complete.
    std::filesystem::path record;
    /// The name of the open image that is the reference, given in memory or as a file that goes
    /// after the run. The record keeps its name and header. Empty for a reference file that stays.
    std::string reference_image;
    BeforePublish before_publish = {};
    /// Also return the registered images in memory. Disable write_images for RAM only. Allow room for all results in addition to memory_budget.
    bool return_images = false;
};

/// The outcome of one frame of register_frames.
struct RegisteredFrame {
    std::filesystem::path input;
    std::filesystem::path output;
    /// rejected: left out by the limits of FrameAcceptance; error says which.
    enum class Status { registered, failed, not_started, rejected };
    Status status = Status::not_started;
    /// Why it failed or was rejected.
    std::string error;
    /// Whether this frame is the reference (not resampled).
    bool is_reference = false;
    /// The measurement of the frame's stars, without the list of stars, and the number of stars
    /// found; valid when the frame could be read and measured.
    bool measured = false;
    StarMeasurement stars;
    std::size_t star_count = 0;
    /// The transformation from the reference to the frame, and the pairs it rests on.
    FrameTransform transform;
    TransformSummary summary;
    std::size_t pairs = 0;
    double rms_residual = 0.0;
    double max_residual = 0.0;
    /// StarMatch::rms_without_distortion.
    double rms_without_distortion = 0.0;
    /// With RegistrationOptions::align_channels, for a colour frame: each channel against the
    /// transformation (red, green, blue). Empty otherwise.
    std::vector<ChannelAlignment> channels;
    /// Remarks that do not stop the registration: few stars or pairs, a large residual, a scale
    /// that differs from the reference's, a channel that kept the frame's transformation.
    std::vector<std::string> warnings;
};

struct RegistrationReport {
    /// The reference and, if it is one of the frames, its index.
    std::filesystem::path reference;
    std::optional<std::size_t> reference_index;
    /// Why the reference was chosen, in words.
    std::string reference_reason;
    /// The measurement of the reference's stars, without the list, and their number.
    StarMeasurement reference_stars;
    std::size_t reference_star_count = 0;
    /// The size of the reference: the size of every result.
    std::size_t reference_width = 0;
    std::size_t reference_height = 0;
    std::vector<RegisteredFrame> frames;
    /// With return_images, one entry per input, null for unsuccessful frames.
    std::vector<std::shared_ptr<Image>> images = {};
    std::size_t registered = 0;
    std::size_t failed = 0;
    std::size_t rejected = 0;
    /// The registration record written, if one was asked for.
    std::filesystem::path record;
    /// Whether a result was made of a colour filter mosaic (BAYERPAT). Resampling mixes the
    /// colours of the filters, so that the results, the reference's too, have no BAYERPAT.
    bool mosaics = false;
    /// Remarks about the whole run: undersampled_warning where at least one frame was
    /// resampled (not for a reference that is not resampled, nor when every other frame
    /// failed or was left out before it was resampled), and one about the colours for mosaics.
    std::vector<std::string> warnings;
    /// The name of the GPU device that resampled frames (all their channels), empty if none did,
    /// and the number of those frames.
    std::string device;
    std::size_t device_frames = 0;
    /// Why the CPU resampled frames although the context names a device; empty otherwise.
    std::string device_note;
};

/// Below this median FWHM of the reference's stars, in pixels, register_frames and align_image
/// warn that the stars are undersampled (undersampled_warning). Resampling with Lanczos-3 and
/// the ringing limit 0.3 widens a Gaussian star of 1.6 pixels by about 7 % and lowers its peak
/// by about 6 % on average over the sub-pixel shifts, of 1.2 pixels by 21 % and 14 %, of 2
/// pixels by 2 % and 3 % (docs/developer/recorded-figures.md, "Stars and matching").
inline constexpr double undersampled_fwhm = 1.6;

/// The warning about stars of the median FWHM that resampling onto a reference changes, if it
/// is below undersampled_fwhm (NaN gives none): what resampling does to them and that Drizzle
/// Integration works from the frames without resampling them.
[[nodiscard]] std::optional<std::string> undersampled_warning(double median_fwhm);

/// What choose_reference compares of a frame: the number of its stars and their median FWHM and
/// elongation (NaN if unknown).
struct ReferenceCandidate {
    std::size_t stars = 0;
    double median_fwhm = 0.0;
    double median_elongation = 0.0;
};

/// The frame that register_frames takes as reference when none is given: of the frames with at
/// least three quarters as many stars as the frame with the most, the one with the smallest
/// median FWHM, then the smallest median elongation, then the first. Nothing if no frame has a
/// star.
[[nodiscard]] std::optional<std::size_t>
choose_reference(std::span<const ReferenceCandidate> candidates);

/// Registers frames onto a reference and writes each result as a 32-bit floating-point file with
/// the input's header keywords (those of a world coordinate system replaced by the reference's,
/// the flux calibration brought to the size of its pixels, and so the pixel size and pixel scale
/// where the scale differs by 0.5 % or more and the pixels stay square) and HISTORY entries that
/// say what was applied. The reference is written the same way, not resampled (with align_channels
/// its red and blue are) and without the keywords of a colour filter array. Several frames are
/// worked on at once within the memory budget, each on a share of the threads; the results are the
/// same with any number of threads and any budget.
///
/// With a GPU device in the context the frames are resampled there with the bicubic and
/// Lanczos-3 interpolations, the light of the clamp given back on the CPU; the results are the
/// same bit for bit. Everything else runs on the CPU, and so does the resampling where the device
/// cannot do it exactly, has too little memory or fails; the report says so
/// (RegistrationReport::device_note). The device is never the reason for a frame to fail.
///
/// Problems of single frames (a file that cannot be read, too few stars, no match, an existing
/// result) are reported in the frame's entry and do not stop the others, unless
/// output.stop_on_error. Throws for problems of the whole run: ProcessError for an empty list, an
/// invalid suffix, a folder that cannot be made, two inputs that would give the same result, a
/// result that would replace an input, or a given reference without stars; ImageIoError for a
/// given reference that cannot be read; ParameterError for invalid options; ProcessCancelled.
/// Results are written under a temporary name and renamed when complete.
[[nodiscard]] RegistrationReport register_frames(std::span<const std::filesystem::path> frames,
                                                 const RegistrationOptions& options,
                                                 const RegistrationOutput& output,
                                                 const ExecutionContext& context = {});

/// An image aligned onto another by align_image.
struct ImageAlignment {
    /// The image on the reference's grid, with its own metadata, the reference's world
    /// coordinates and HISTORY entries.
    Image image;
    StarMatch match;
    TransformSummary summary;
    /// The measurements of both images' stars, without the lists, and their numbers.
    StarMeasurement reference_stars;
    StarMeasurement image_stars;
    std::size_t reference_star_count = 0;
    std::size_t image_star_count = 0;
    /// Remarks as register_frames makes them.
    std::vector<std::string> warnings;
};

/// Aligns one image onto another by their stars, as register_frames aligns a frame onto its
/// reference (options.reference and options.acceptance do not count): for channels or a
/// luminance that come from stacks of their own. Throws ProcessError when the stars cannot be
/// matched, ParameterError for invalid options and ProcessCancelled. The result does not depend
/// on the number of threads.
[[nodiscard]] ImageAlignment align_image(const Image& reference, const Image& image,
                                         const RegistrationOptions& options,
                                         const ExecutionContext& context = {});

} // namespace starbench
