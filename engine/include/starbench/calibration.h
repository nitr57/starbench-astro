// SPDX-License-Identifier: GPL-3.0-or-later

// Calibrating frames with master bias, dark, flat and flat-dark frames: the light minus the bias
// and the dark current, divided by the flat scaled to a mean of 1, with the pedestals of the
// inputs taken off and an output pedestal added. See
// docs/procedures/calibration.md for the formulas, the conventions and the literature.

#pragma once

#include <starbench/frame_io.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/defects.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/publication.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Pedestals are given and recorded (PEDESTAL) in data numbers of 16 bits: a pedestal of p adds
/// p / 65535 to the samples, whose range is 0 to 1.
inline constexpr double pedestal_data_numbers = 65535.0;

/// The largest automatic output pedestal, in data numbers: so that a frame with a wrong master,
/// far below 0, does not get a pedestal that hides the mistake.
inline constexpr double maximum_automatic_pedestal = 1000.0;

/// How the master flat is scaled to a mean of 1: each group of samples is divided by its own
/// (trimmed) mean.
enum class FlatNormalisation {
    /// per_cfa_colour for a single-channel flat whose CFA pattern can be read (see
    /// read_cfa_pattern), per_cfa_site for a single-channel flat whose BAYERPAT is not a pattern
    /// of the four, per_channel otherwise.
    automatic,
    /// Each channel is divided by its own mean.
    per_channel,
    /// Raw data of a sensor with a colour filter array of 2 x 2 cells: each of the four places of
    /// the cell is divided by its own mean, so that every filter colour has the mean 1. The two
    /// green places are scaled separately; so the pattern need not be known, but a difference of
    /// sensitivity between the two greens stays in the calibrated frames.
    per_cfa_site,
    /// Raw data of a sensor with a Bayer pattern: red, green and blue are each divided by their
    /// own mean, the two green places together, so that a difference of sensitivity between the
    /// greens that the flat recorded is taken out of the lights. Needs the flat's pattern.
    per_cfa_colour,
};

[[nodiscard]] std::string_view
flat_normalisation_identifier(FlatNormalisation normalisation) noexcept;
[[nodiscard]] std::optional<FlatNormalisation>
flat_normalisation_from_identifier(std::string_view text);

/// Where the pedestal of each input (light or master) comes from. It is subtracted from every
/// input before anything else.
enum class InputPedestal {
    /// No pedestal is subtracted.
    none,
    /// The input's own header keyword (input_pedestal_keyword, PEDESTAL by default): its absolute
    /// value, in data numbers, since writers disagree about its sign. A value whose comment says
    /// "units of the samples" was written by an earlier version of this program in units of the
    /// samples (0 to 1) and is subtracted as it is. An input without the keyword has none.
    keyword,
    /// input_pedestal_value, in data numbers, from every input.
    literal,
};

[[nodiscard]] std::string_view input_pedestal_identifier(InputPedestal pedestal) noexcept;
[[nodiscard]] std::optional<InputPedestal> input_pedestal_from_identifier(std::string_view text);

/// How the output pedestal is chosen.
enum class OutputPedestal {
    /// output_pedestal, in data numbers, for every frame.
    literal,
    /// For each frame the smallest whole number of data numbers that leaves at most the share
    /// automatic_pedestal_limit of its finite samples below 0, at most
    /// maximum_automatic_pedestal; 0 when the calibrated frame has no more than that share below
    /// 0 already.
    automatic,
};

[[nodiscard]] std::string_view output_pedestal_identifier(OutputPedestal pedestal) noexcept;
[[nodiscard]] std::optional<OutputPedestal> output_pedestal_from_identifier(std::string_view text);

/// How the dark current of the master dark is scaled to each light.
enum class DarkScaling {
    /// Subtracted as it is (factor 1).
    none,
    /// By the ratio of the light's dark time to the dark's: DARKTIME, else the exposure of one
    /// frame (DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a total) of each header.
    exposure_time,
    /// For each light the factor k that leaves the least noise of the dark current: the k that
    /// minimises the variance of the small-scale part of light - k x dark current over the
    /// pixels of the dark current (bias-free master dark) more than dark_optimisation_threshold
    /// robust standard deviations (1.4826 times the MAD) above its median, within the centred
    /// square of dark_optimisation_window pixels (0: the whole frame), all channels together.
    ///
    /// At each such pixel the median of its 8 neighbours (at a distance of 2 pixels, the same
    /// colour, where a master records a CFA pattern, or where none does and the light records
    /// one), leaving out neighbours of strong dark
    /// current, is subtracted from the light and from the dark current, so that sky, gradient,
    /// nebula and vignetting drop out; pixels whose neighbours in the light spread more than 3
    /// times as widely as at the typical such pixel (stars) are left out. k is the slope of the
    /// light's residuals against the dark current's, fitted by least squares with an intercept
    /// from a resistant start (in which no pixel weighs more than 5 %) and refitted without the
    /// residuals beyond 3 robust standard deviations until none changes (a star core on a hot
    /// pixel), at least 0. The start needs at least 20 usable pixels (finite, not in a star) whose
    /// dark current residual differs from their median; with fewer the factor is too uncertain.
    /// The comparison is made on the light minus the bias, before the flat divides it, where the
    /// dark is subtracted. FrameCalibration::dark_scale_error gives the standard error of k, which
    /// allows for the leverage of each pixel.
    ///
    /// With fewer than 16 such pixels that have 3 neighbours of weak dark current, k is the
    /// least-squares slope of the light against the dark current over all pixels of the window,
    /// which needs at least 3 pixels finite in the light and a dark current that varies there.
    /// In both, one pixel that alone gives the dark current its spread (leaving it out leaves
    /// the others less than 1e-9 of the sum of squared deviations: a leverage of 1) leaves the
    /// error undetermined and the factor too uncertain. A factor whose standard error exceeds
    /// both 5 % of it and 0.025, or that lacks the support above (its error is then NaN), is too
    /// uncertain: the dark is then subtracted as it is (factor 1,
    /// dark_scaling none), with a warning that gives the error, or the number of usable pixels
    /// and whether they are too few or the dark current varies too little among them. It needs
    /// the dark current apart from the bias: a master
    /// dark that
    /// contains the bias needs a master bias; without one the dark is subtracted as it is
    /// (factor 1) and its HISTORY entry says so.
    optimise,
    /// By whether the master dark fits the light: one that fits is subtracted as it is (factor
    /// 1), one that does not is optimised (optimise). Whether it fits is CalibrationOptions::
    /// dark_fits where the caller knows it (the assignment of masters of preprocessing decides it
    /// for a group of lights, DarkMatch of starbench/preprocessing_masters.h), else
    /// dark_fits_light of the light's and the dark's headers, by the same rules. For a dark that
    /// fits, the factor of optimise is measured all the same, with a master bias or a dark that is
    /// free of the bias, but not applied (FrameCalibration::measured_dark_scale); where it differs
    /// clearly from 1
    /// (dark_scale_differs_clearly) a warning names it, since the dark then fits by its header
    /// only.
    automatic,
};

/// Whether a master dark fits a light by their headers, by the rules of the assignment of
/// masters (DarkMatch of starbench/preprocessing_masters.h): the exposures of one frame (DIT,
/// else EXPTIME or EXPOSURE) agree within 1 % of the longer, and neither the temperatures
/// (CCD-TEMP, else SET-TEMP) are known to differ by more than 1 degree nor the gains (GAIN) to
/// differ. A light or dark without an exposure does not fit.
[[nodiscard]] bool dark_fits_light(const ImageMetadata& light, const ImageMetadata& dark);

/// Whether a factor of the dark current measured with this standard error differs clearly from
/// 1, so that a dark that fits its light by the header seems not to fit it: the factor lies more
/// than three standard errors and more than 0.1 from 1. The first keeps the scatter of the
/// measurement from raising the warning (one light in about 370 of a dark that truly fits would
/// lie beyond three standard errors by chance alone); the second keeps a factor that is measured
/// so well that a few per cent are significant from raising it, since the dark current changes by
/// about a tenth within the degree of temperature by which darks are taken as fitting. A factor
/// without a finite error never differs clearly.
[[nodiscard]] bool dark_scale_differs_clearly(double factor, double error) noexcept;

[[nodiscard]] std::string_view dark_scaling_identifier(DarkScaling scaling) noexcept;
[[nodiscard]] std::optional<DarkScaling> dark_scaling_from_identifier(std::string_view text);

/// A rectangle of a raw frame, in pixels from its top left corner.
struct CalibrationRectangle {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t width = 0;
    std::size_t height = 0;
};

/// One overscan region: the median of the source rectangle (per channel) is subtracted from the
/// target rectangle.
struct OverscanRegion {
    CalibrationRectangle source;
    CalibrationRectangle target;
};

/// Overscan correction of raw frames whose sensor has covered (overscan) areas: each region's
/// source median is subtracted from its target, in the order of the regions, after the input
/// pedestal; then the frame is cropped to the image rectangle. Lights and masters of the raw size
/// are corrected; masters of the image rectangle's size are taken as corrected already.
struct Overscan {
    CalibrationRectangle image;
    /// One to four regions; their targets must not overlap.
    std::vector<OverscanRegion> regions;
};

/// An overscan as text: the image rectangle, then each region as source > target, separated by
/// semicolons, each rectangle as x,y,width,height, such as
/// "8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000". Spaces are ignored; the empty text is none.
/// Throws ParameterError (parameter "overscan") for text of another form or an overscan that
/// CalibrationMasters refuses for its rectangles alone.
[[nodiscard]] std::optional<Overscan> parse_overscan(std::string_view text);
/// The text parse_overscan reads; empty for none.
[[nodiscard]] std::string overscan_text(const std::optional<Overscan>& overscan);

/// The width and height a frame (light or master) of width x height has once calibration has
/// applied the overscan correction to it: the image rectangle's. A frame of that size is taken as
/// corrected already and kept as it is, unless it is a camera raw file (camera_raw), which holds
/// what the sensor gave in its visible area; one in which the image rectangle or a region does not
/// lie gives nothing, as calibration fails it. For a user interface that compares sizes before a
/// run.
[[nodiscard]] std::optional<std::array<std::size_t, 2>>
overscan_corrected_size(const Overscan& overscan, std::size_t width, std::size_t height,
                        bool camera_raw = false) noexcept;

/// The CFA pattern a frame (light or master) of width x height whose header gives pattern has
/// once calibration has applied the overscan correction to it: shifted by the image rectangle's
/// place where the frame is cut out, as it is where it is taken as corrected already. For a user
/// interface that compares patterns before a run.
[[nodiscard]] CfaPattern overscan_corrected_pattern(const Overscan& overscan, std::size_t width,
                                                    std::size_t height, const CfaPattern& pattern,
                                                    bool camera_raw = false) noexcept;

/// The time by which DarkScaling::exposure_time scales the dark current, as a header gives it:
/// DARKTIME, else the exposure of one frame (DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks
/// an integration of several exposures); nothing where the header gives none as a number. The
/// file name is not read. Calibration fails a light without one, and every light when the master
/// dark has none above 0. For a user interface that says so before a run.
[[nodiscard]] std::optional<double> dark_scaling_time(const ImageMetadata& metadata);

/// What is subtracted and divided. Every master must have the size and channel count of the
/// lights.
struct CalibrationOptions {
    std::optional<std::filesystem::path> master_bias;
    std::optional<std::filesystem::path> master_dark;
    /// A master flat. Without master_flat_dark it must be free of bias and dark signal: made from
    /// flat frames from which a master bias or a master flat-dark was subtracted (see
    /// FrameCombinationOptions::subtract). One whose HISTORY says that combine_frames made it
    /// with nothing subtracted gives a warning.
    std::optional<std::filesystem::path> master_flat;
    /// A master dark of the flats' exposure (a flat-dark), subtracted from the master flat before
    /// it is scaled. Needs a master flat.
    std::optional<std::filesystem::path> master_flat_dark;

    /// Whether the master dark still contains the bias, as a master made from plain dark frames
    /// does. It is then subtracted as it is, and the master bias is not needed. When it is false,
    /// the master dark holds the dark current only, and the master bias is subtracted as well.
    bool dark_includes_bias = true;
    /// Decides dark_includes_bias from the masters instead of taking it as given (what user
    /// interfaces offer as "automatic"): false where the master dark's HISTORY says a master was
    /// subtracted from its frames when it was made (dark_bias_from_header); else, with a master
    /// bias whose median is above 0, whether the median of the dark lies above half that of the
    /// bias, each with its input pedestal taken off (the line the warnings about a bias
    /// subtracted twice draw); else dark_includes_bias as given.
    /// CalibrationMasters::dark_includes_bias says what was decided, and on what.
    bool detect_dark_bias = false;

    /// How the dark current is scaled to each light (DarkScaling). Scaling by the exposure time
    /// needs a master bias for a master dark that contains the bias, to separate the two.
    DarkScaling dark_scaling = DarkScaling::automatic;
    /// For DarkScaling::automatic: whether the master dark fits the lights, where the caller
    /// knows it (the assignment of masters, DarkMatch::fits); nothing decides it for each light
    /// from the headers (dark_fits_light).
    std::optional<bool> dark_fits;
    /// The pixels of the dark current that DarkScaling::optimise measures: those more than this
    /// many robust standard deviations above its median; 0 to 10.
    double dark_optimisation_threshold = 3.0;
    /// The side of the centred square that DarkScaling::optimise measures, in pixels; 0 for the
    /// whole frame (also for a side as large as the frame).
    std::size_t dark_optimisation_window = 0;

    /// Overscan correction and cropping; nothing for none.
    std::optional<Overscan> overscan;

    FlatNormalisation flat_normalisation = FlatNormalisation::automatic;
    /// The share of the samples of each group of the flat left out at each end before its mean
    /// is taken (a symmetric trimmed mean), so that dust shadows, dead columns, hot pixels and
    /// the darkest corners do not move it. 0 takes the plain mean of the finite samples. From 0
    /// to below 0.5.
    double flat_trim = 0.05;

    /// Samples where the scaled flat is below this value, or not finite, have no usable flat and
    /// become NaN. Must be above 0.
    double minimum_flat = 0.005;

    InputPedestal input_pedestal = InputPedestal::keyword;
    /// The keyword read with InputPedestal::keyword. Must not be empty.
    std::string input_pedestal_keyword = "PEDESTAL";
    /// The pedestal of InputPedestal::literal, in data numbers; 0 to 65535.
    double input_pedestal_value = 0.0;

    OutputPedestal output_pedestal_mode = OutputPedestal::literal;
    /// Added to every result with OutputPedestal::literal, in data numbers (0 to 65535), so that
    /// results below 0 (noise around a background near the bias) keep their values when they are
    /// stored as integers or read by programs that cut them. Recorded as PEDESTAL.
    double output_pedestal = 0.0;
    /// The share of the samples that OutputPedestal::automatic may leave below 0; 0 to 0.05.
    double automatic_pedestal_limit = 1e-4;

    /// Limits the results to 0 to 1 (on by default; integer output formats limit them anyway,
    /// see CalibrationOutput::sample_format). Off, the results keep their values below 0 and
    /// above 1, so that the mean of a dark background is not raised. An infinite result is NaN
    /// either way.
    bool clip = true;

    /// Takes an input whose samples are in data numbers rather than in 0 to 1 back to 0 to 1:
    /// one stored as floating point whose median is above 1 is divided by 65535, one stored as
    /// 32-bit integers whose samples all lie within 0 to 65535 data numbers is multiplied by
    /// (2^32 - 1) / 65535 (the rule of starbench/data_numbers.h, which opening a file shares). A
    /// master bias, dark or flat-dark stored as floating point is also divided where more than one
    /// finite sample in 10,000 lies above 2: a dark free of its bias has its median near 0 in
    /// either unit. An input still above 1 in its median after that is an error.
    ///
    /// With scale_lights, the master dark is also taken from the scale of another bit depth to that
    /// of the lights, such as one whose 12-bit counts were divided by 65535 for lights whose counts
    /// fill 16 bits: where its hot pixels are 4, 16 or 64 times as strong in the light as in the
    /// dark, or the same fraction, within 15 % and allowing for the exposures, the samples of the
    /// smaller scale fill no more of 0 to 1 than that bit depth does, and the dark then lies no
    /// higher than the light. That needs the same exposure, temperature and gain in both headers;
    /// where the exposures differ or one of the settings is missing, a warning says what was found
    /// and the dark stays as it is. A master bias on the level of the dark is multiplied with it.
    bool detect_data_numbers = true;
    /// Lights as the camera gave them, for the check of the dark's scale; empty for no check. Those
    /// of the exposure, temperature and gain of the dark are asked first, then those of uncertain
    /// settings, at most five of each, until one tells. calibrate_frames takes all lights it
    /// is given, also those whose results are kept, if none is given.
    std::vector<std::filesystem::path> scale_lights;

    /// Leaves out a light whose finite samples are all 0, or that has no
    /// finite sample: its report says so and calibrate_frames writes no result for it.
    bool skip_empty_frames = true;

    /// Measures the noise of each channel of every calibrated frame and records it as NOISE00,
    /// NOISE01, ... (see FrameCalibration::noise).
    bool measure_noise = true;

    /// A defect map (make_defect_map, or any image of the lights' size whose samples mark
    /// defects as DefectMap describes): the pixels it marks are replaced in every calibrated
    /// frame by the median of their neighbours, but for hot pixels that lie in a star of
    /// defect_detection.star_fwhm (automatic by default: choose_star_width) or wider (see
    /// DefectCorrectionOptions). Its size must be that
    /// of the masters and lights, with one channel or theirs.
    std::optional<std::filesystem::path> defect_map;
    /// Finds defective pixels in each calibrated frame itself (with defect_detection) and
    /// replaces them as well. Off by default, as is the map: without either the results are
    /// those of the masters alone.
    bool detect_defects = false;
    DefectDetectionOptions defect_detection;
    /// Which neighbours judge and replace a defect; automatic chooses those of the same CFA
    /// colour for a single-channel light whose header names the filters of a 2 x 2 cell (BAYERPAT).
    DefectNeighbours defect_neighbours = DefectNeighbours::automatic;
    /// Finds the defects that recur in the series of lights (SeriesDefectFinder, with the limits,
    /// sharpest stars and test across the colours of defect_detection) and replaces them as the
    /// pixels of the defect map are: calibrate_frames calibrates every light once more before,
    /// without its defects, and judges the average of the calibrated lights (lights whose result
    /// is kept are not part of it). With fewer than fewest_series_frames lights it finds nothing.
    /// In raw colour lights it leaves the hot pixels more than hot_sigma noise units of a light
    /// above their neighbours to each light's own detection or to the defect map
    /// (SeriesDefectFinder). Off by default, as are the map and detection; the cosmetic correction
    /// has its own (CosmeticCorrectionOptions::series) and refuses this one.
    /// CalibrationMasters::calibrate alone has no series.
    bool series_defects = false;

    /// Cosmetic correction within the calibration, with the sources, limits and defaults of the
    /// Cosmetic Correction process (CosmeticCorrectionOptions): the defects of a master dark, a
    /// defect map and a defect list, made one map when the masters are loaded, and those that
    /// detection finds in each calibrated frame (with its test across the CFA colours) are
    /// replaced at the place of the defects above: after the bias, the dark, the flat and a fixed
    /// output pedestal, before an automatic pedestal is chosen, the noise is measured and the
    /// results are limited. A master dark that is the calibration's own (master_dark) is taken as
    /// the calibration loaded it (in units of the samples, overscan corrected and cut out); the
    /// other sources must have the size of the calibrated frames. Nothing (the default) for none.
    /// It takes the place of defect_map and detect_defects, which must be off with it. Its
    /// line_pattern must be unset: the line pattern is removed by cosmetic_correct_frames.
    std::optional<CosmeticCorrectionOptions> cosmetic_correction;
    /// Per-run open frames and result destinations (frame_io.h). calibrate_frames settles the order
    /// of the rows (io.row_orders) for the masters and defect maps that are FITS files without
    /// ROWORDER and have no entry there: the order in which the hot pixels of the master dark lie
    /// as in the first light that can be read, else that in which the light is stored.
    /// CalibrationMasters alone reads them from the top.
    FrameIO io = {};
};

/// What decided whether the master dark contains the bias (CalibrationOptions::
/// detect_dark_bias).
enum class DarkBiasEvidence {
    /// CalibrationOptions::dark_includes_bias as given.
    given,
    /// The HISTORY of the master dark.
    header,
    /// The medians of the master dark and the master bias.
    medians,
};

[[nodiscard]] std::string_view dark_bias_evidence_identifier(DarkBiasEvidence evidence) noexcept;

/// What the header of a master dark says about its bias: false where its HISTORY says a master
/// was subtracted from its frames when it was made (as combine_frames records it, "subtracted
/// master bias" or "subtracted from every frame"), nothing where it does not tell. Reads the
/// header only, so that a user interface can say it before a run.
[[nodiscard]] std::optional<bool> dark_bias_from_header(const ImageMetadata& dark);

/// What calibrating one frame did.
struct FrameCalibration {
    /// Factor applied to the dark current: the ratio of the dark times or the optimised factor
    /// when the dark is scaled, otherwise 1; NaN without a master dark.
    double dark_scale = 0.0;
    /// How dark_scale was found: none when the dark was subtracted as it is (also when
    /// DarkScaling::optimise could not separate the dark current from the bias, or found a
    /// factor too uncertain to use).
    DarkScaling dark_scaling = DarkScaling::none;
    /// The standard error of the factor DarkScaling::optimise found (also when it was too
    /// uncertain to use); NaN otherwise and where it is not known.
    double dark_scale_error = std::numeric_limits<double>::quiet_NaN();
    /// DarkScaling::automatic: whether the master dark was taken as fitting the light (and on
    /// what: given by the caller, or from the headers); nothing with another scaling or without
    /// a master dark.
    std::optional<bool> dark_fits;
    bool dark_fits_given = false;
    /// DarkScaling::automatic with a dark that fits: the factor of DarkScaling::optimise
    /// measured but not applied, and its standard error; NaN where it could not be measured
    /// (no master bias to separate the dark current, or too little support) and otherwise.
    double measured_dark_scale = std::numeric_limits<double>::quiet_NaN();
    double measured_dark_scale_error = std::numeric_limits<double>::quiet_NaN();
    /// The pedestal subtracted from the light and the one added to the result, in data numbers.
    double input_pedestal = 0.0;
    double output_pedestal = 0.0;
    /// The factor the light's samples were multiplied by because they were in data numbers
    /// (CalibrationOptions::detect_data_numbers); 1 otherwise.
    double data_number_scale = 1.0;
    /// The noise of each channel of the calibrated frame, in units of the samples (0 to 1), as
    /// recorded in NOISE00, NOISE01, ...: the standard deviation of the finest starlet detail
    /// layer, over its noise factor, where no layer holds significant structure (the
    /// multiresolution support of J.-L. Starck and F. Murtagh, PASP 110 (1998) 193; the engine's
    /// estimator, see docs/methods/noise-estimation.md), measured on the calibrated frame
    /// before the clipping; for a single-channel frame with a CFA, on each of the four planes of
    /// the places of the cell, combined as the root of the mean of their squares. Empty without
    /// CalibrationOptions::measure_noise.
    std::vector<double> noise;
    /// Samples that became NaN because the flat was below minimum_flat or not finite there.
    std::uint64_t samples_without_flat = 0;
    /// Finite samples below 0 after calibration (with the output pedestal), which clipping or
    /// an integer output format cut to 0.
    std::uint64_t samples_below_zero = 0;
    /// The light was empty (CalibrationOptions::skip_empty_frames) and was left as it was.
    bool empty = false;
    /// The CFA pattern of the light as loaded, if it has one.
    std::optional<CfaPattern> cfa_pattern;
    /// The defective pixels replaced, with a defect map, detection or the cosmetic correction; all
    /// 0 without. Its star_width gives the sharpest stars kept and how they were chosen.
    DefectCorrection defects;
    /// Remarks that do not stop the calibration: settings of the light that differ from those of
    /// a master (exposure, temperature, gain, offset and binning against the dark; gain, offset
    /// and binning against the bias; binning against the flat), a CFA pattern that differs from a
    /// master's, a missing exposure time, a light that seems calibrated already, a result whose
    /// median lies far below 0 (the bias subtracted twice), samples in data numbers, sharpest
    /// stars to keep set by hand wider than the light's stars (StarWidth::warning).
    std::vector<std::string> warnings;
};

struct CalibratedFrame;
struct CalibrationOutput;
struct CalibrationReport;

/// The master frames, loaded, prepared and checked once, for calibrating any number of frames.
///
/// Each master is prepared as an input: taken back from data numbers if it is in them, its input
/// pedestal subtracted; the flat then has the flat-dark subtracted and is scaled.
class CalibrationMasters {
  public:
    /// Loads the masters and checks them and the options. Throws ImageIoError for a master that
    /// cannot be read, ParameterError for options that do not fit together (scaling by exposure
    /// time without a master dark, or a dark that contains the bias without a master bias; a
    /// flat-dark without a flat; numbers out of their range; overscan rectangles outside the
    /// masters, empty or overlapping targets; limits of the defect correction that are not valid,
    /// see check_defect_correction) and ProcessError for masters of different sizes (the defect
    /// map among them, which may have one channel), an empty master, a master above the range of
    /// data numbers (with detect_data_numbers), a flat whose mean is not above 0, or scaling per
    /// CFA colour without a pattern.
    explicit CalibrationMasters(CalibrationOptions options, const ExecutionContext& context = {});

    [[nodiscard]] const CalibrationOptions& options() const noexcept { return options_; }

    /// The normalisation chosen for the flat and the means it divides by: one per channel, four
    /// per CFA place (top left, top right, bottom left, bottom right) or three per CFA colour
    /// (red, green, blue). Empty without a flat.
    [[nodiscard]] FlatNormalisation flat_normalisation() const noexcept { return normalisation_; }
    [[nodiscard]] const std::vector<double>& flat_means() const noexcept { return flat_means_; }

    /// The CFA pattern of the master flat, if it has one.
    [[nodiscard]] const std::optional<CfaPattern>& flat_cfa_pattern() const noexcept {
        return flat_pattern_;
    }

    /// Remarks about the options and masters that do not stop the calibration, such as a master
    /// bias that is not used, a master dark that seems to have lost its bias already or a defect
    /// map that marks more than 1 % of the pixels.
    [[nodiscard]] const std::vector<std::string>& warnings() const noexcept { return warnings_; }

    /// Whether the master dark is taken as containing the bias: CalibrationOptions::
    /// dark_includes_bias, or what detect_dark_bias decided; and on what.
    [[nodiscard]] bool dark_includes_bias() const noexcept { return options_.dark_includes_bias; }
    [[nodiscard]] DarkBiasEvidence dark_bias_evidence() const noexcept { return dark_evidence_; }

    /// The defect map as loaded; null without one.
    [[nodiscard]] const Image* defect_map() const noexcept {
        return defect_map_ ? &*defect_map_ : nullptr;
    }

    /// The defects of the sources of the cosmetic correction (CalibrationOptions::
    /// cosmetic_correction), without their map; nothing without the correction.
    [[nodiscard]] const std::optional<CosmeticDefects>& cosmetic_sources() const noexcept {
        return cosmetic_sources_;
    }

    /// What the series found (CalibrationOptions::series_defects or that of the cosmetic
    /// correction), once calibrate_frames has added it; nothing before and without it.
    [[nodiscard]] const std::optional<SeriesDefectReport>& series() const noexcept {
        return series_;
    }

    /// Bytes of the masters, the defect map and the samples of the dark optimisation held in
    /// memory.
    [[nodiscard]] std::size_t memory_size() const noexcept;

    /// Bytes a frame takes besides itself while the dark is fitted to it (dark optimisation):
    /// its values at the samples of the fit; 0 without the optimisation.
    [[nodiscard]] std::size_t optimisation_frame_size() const noexcept;

    /// Bytes of one frame of the masters' size (0 without a master).
    [[nodiscard]] std::size_t frame_size() const noexcept;

    /// Calibrates an image in place (see CalibrationOptions) and adds to its metadata HISTORY
    /// entries that say what was applied, with which masters and factors, PEDESTAL if a pedestal
    /// was added (the light's own is removed once it is subtracted), NOISE00, NOISE01, ... and
    /// DEFHOT, DEFCOLD and DEFNAN if defects were corrected. In this order: the light's data
    /// numbers and its input pedestal; bias, dark and flat; a literal output pedestal; defects;
    /// an automatic output pedestal; the noise; the clipping.
    ///
    /// light_name names the image in messages. file describes the file the image was loaded from
    /// (inspect_image), for its CFA pattern (XISF element, FITS rows stored bottom up) and for
    /// 32-bit integer data numbers; without it the image is taken as loaded from a top-down file
    /// of floating-point samples. Throws ProcessError if the image does not have the masters'
    /// size and channels, if the dark is to be scaled and a dark time is missing, or if the image
    /// is above the range of data numbers (with detect_data_numbers), and ProcessCancelled; in
    /// these cases the image is left as it was. An empty image (skip_empty_frames) is left as it
    /// was too. The result is the same with any number of threads.
    FrameCalibration calibrate(Image& light, std::string_view light_name,
                               const ExecutionContext& context = {},
                               const ImageFileInfo* file = nullptr) const;

  private:
    // calibrate_frames calibrates each frame in its own samples, as it does not keep a frame
    // that fails.
    friend CalibrationReport
    calibrate_frames(std::span<const std::filesystem::path> lights,
                     const CalibrationOptions& options, const CalibrationOutput& output,
                     const ExecutionContext& context,
                     const std::function<void(std::size_t, const CalibratedFrame&)>& frame_done);

    /// calibrate; in_place writes the results into the light's own samples, which leaves them
    /// changed when it throws after the arithmetic. evaluation_threads, if given, gives the
    /// threads of the noise and of the PSF signal as each starts (frames calibrated at once take
    /// the threads of those that are done).
    /// series, if not null, takes the light as calibrated before its defects are replaced, and
    /// nothing else is done to it (the light is changed and not to be kept); may_join is
    /// SeriesDefectFinder::add's.
    FrameCalibration calibrate_frame(Image& light, std::string_view light_name,
                                     const ExecutionContext& context, const ImageFileInfo* file,
                                     bool in_place,
                                     const std::function<unsigned()>& evaluation_threads = {},
                                     SeriesDefectFinder* series = nullptr,
                                     const std::function<bool()>& may_join = {}) const;
    /// Takes the map of the series into the defects replaced in every light.
    void add_series(const SeriesDefects& series);
    /// Makes the map of the sources of the cosmetic correction for frames of the size of first
    /// (the first master; null without one).
    void prepare_cosmetic_correction(const Image* first, const ExecutionContext& context);
    /// DarkScaling::optimise: the samples it measures (indices into the samples of a frame,
    /// channel after channel) and the number of samples above the threshold. With the
    /// neighbours (neighbours not empty): the samples above the threshold that have enough
    /// neighbours of weak dark current, with the residual of their dark current (current: the
    /// dark current less the median of those neighbours) and the bits of their usable
    /// neighbours among the 8 at the distance step. Without (too few such samples): every sample
    /// of the window with its dark current (the dark minus its pedestal and the bias), its mean
    /// over them and its sum of squared deviations.
    struct OptimisationSamples {
        std::vector<std::size_t> samples;
        std::vector<double> current;
        std::vector<std::uint8_t> neighbours;
        std::size_t step = 1;
        std::size_t selected = 0;
        double mean = 0.0;
        double squares = 0.0;
    };
    /// Chooses the samples that DarkScaling::optimise measures and keeps their dark current.
    void prepare_optimisation();
    /// Whether a fit of the dark current's factor has the support it needs, else why not: too
    /// few usable samples, or too little spread of the dark current among them.
    enum class DarkScaleSupport { enough, few_samples, little_spread };
    /// The optimised factor of the dark current, its standard error (NaN where not known, and
    /// always without enough support), the samples the fit kept, the samples it could use and
    /// whether they support it.
    struct DarkScaleFit {
        double factor = 1.0;
        double error = std::numeric_limits<double>::quiet_NaN();
        std::size_t kept = 0;
        std::size_t usable = 0;
        DarkScaleSupport support = DarkScaleSupport::enough;
    };
    /// The optimised factor of the dark current over the chosen samples for a light whose
    /// samples are multiplied by scale and have offset subtracted (DarkScaling::optimise); factor
    /// 1 if the dark current does not vary over the samples, which then do not support it.
    [[nodiscard]] DarkScaleFit optimised_dark_scale(const OptimisationSamples& chosen,
                                                    const Image& light, double scale, double offset,
                                                    const ExecutionContext& context) const;

    CalibrationOptions options_;
    std::optional<Image> bias_;
    std::optional<Image> dark_;
    std::optional<Image> flat_;
    std::optional<Image> defect_map_;
    // The cosmetic correction: the map of its sources (empty without any) and their counts.
    Image cosmetic_map_;
    std::optional<CosmeticDefects> cosmetic_sources_;
    // The series: its report, and without the cosmetic correction the map of the defect map's
    // pixels and the series' together (empty without a series that found anything).
    std::optional<SeriesDefectReport> series_;
    Image series_map_;
    // The input pedestals of the bias and the dark, in units of the samples, subtracted in the
    // arithmetic of every sample.
    double bias_pedestal_ = 0.0;
    double dark_pedestal_ = 0.0;
    std::optional<CfaPattern> bias_pattern_;
    std::optional<CfaPattern> dark_pattern_;
    std::optional<CfaPattern> flat_pattern_;
    std::vector<std::string> master_history_;
    FlatNormalisation normalisation_ = FlatNormalisation::per_channel;
    std::vector<double> flat_means_;
    // The mean of flat_means_ for each channel and place of the 2 x 2 cell (CfaPattern::place).
    std::vector<std::array<double, 4>> flat_row_means_;
    double bias_median_ = 0.0;
    std::vector<std::string> warnings_;
    DarkBiasEvidence dark_evidence_ = DarkBiasEvidence::given;
    // Whether the dark current is scaled (by the exposure time or optimised).
    bool scaled_dark_ = false;
    // DarkScaling::optimise: whether the dark current can be told from the bias, and the samples
    // it measures, against the neighbours 2 pixels away (of the same colour) where a master of
    // one channel records a CFA pattern, else against those next to them. Where masters of one
    // channel record none: the same with the neighbours 2 pixels away as well, for lights that
    // record a pattern.
    bool optimisable_ = false;
    OptimisationSamples optimisation_;
    std::optional<OptimisationSamples> same_colour_optimisation_;
};

/// The memory budget of calibrate_frames for a machine with the given physical memory in bytes:
/// frame_memory_budget, a quarter of it, but at least 2 GiB and at most 32 GiB; 2 GiB if the
/// physical memory is unknown (0).
[[nodiscard]] std::size_t calibration_memory_budget(std::size_t physical_memory) noexcept;

/// calibration_memory_budget of this machine (see physical_memory in history.h): the default of
/// CalibrationOutput::memory_budget.
[[nodiscard]] std::size_t default_calibration_memory_budget() noexcept;

/// What becomes of a light whose result exists already in the output folder.
enum class ExistingResults {
    /// The light fails, and the result stays.
    fail,
    /// The result is written again.
    replace,
    /// The result stays and the light is not opened (CalibratedFrame::Status::kept): a second
    /// run after a correction calibrates the lights that are missing.
    skip,
};

[[nodiscard]] std::string_view existing_results_identifier(ExistingResults existing) noexcept;
[[nodiscard]] std::optional<ExistingResults>
existing_results_from_identifier(std::string_view text);

/// Where and how calibrate_frames writes its results.
struct CalibrationOutput {
    /// The folder for the results; made if it does not exist.
    std::filesystem::path directory;
    /// A result is named after its input: the input's name without extension, this suffix and
    /// the extension of the format, such as M31_0001_calibrated.xisf. Must not be empty and
    /// must not contain a path separator.
    std::string suffix = "_calibrated";
    /// FITS or XISF; empty for the input's format if it is one of them, else FITS.
    std::optional<FileFormat> format;
    /// float32 (default), uint16 or uint32. Floating point keeps values below 0 and above 1;
    /// the integer formats limit the results to 0 to 1 (NaN is stored as 0), which the result's
    /// HISTORY says either way.
    SampleFormat sample_format = SampleFormat::float32;
    /// What becomes of a frame whose result exists (ExistingResults): looked at once for all
    /// frames before any is read, for the memory, and again as work on each light begins, so
    /// that a light whose result exists by then is not opened. Without replace, a result that
    /// appears while its light is calibrated is not replaced either: the light is then kept
    /// (skip) or fails (fail). Where the file system offers no way to add a file without the risk
    /// of replacing one (neither an exclusive rename nor hard links), such a write fails. With a
    /// series (calibrate_frames) whether a light's result is kept is decided before the series'
    /// pass: a light that took part in the series is not kept afterwards, and fails if its result
    /// appears during the run. An input is never overwritten.
    ExistingResults existing = ExistingResults::fail;
    /// Files that no result may replace besides the inputs, such as lights a program lists but
    /// leaves out of this run; refused as a result over an input is.
    std::vector<std::filesystem::path> protected_files;
    /// Stop at the first frame that fails, in the order of the list: no frame after it is
    /// written, kept, skipped or fails, also one worked on at once with it (not_started), as with
    /// one thread. Without it the other frames are calibrated. With a series, whose pass over the
    /// lights comes before every result, a light that fails in it (unreadable, of another size or
    /// CFA pattern) stops that pass: the lights before it joined the series and are calibrated,
    /// the lights kept before the pass are kept, and the others are left out.
    bool stop_on_error = false;
    /// Bytes for the masters and the frames calibrated at once, each frame counted with the most
    /// its calibration, noise and PSF signal hold at one time (about twice the frame, or the frame
    /// and some 26 bytes a pixel of a plane with the PSF signal). Below the masters and one frame,
    /// the frames are calibrated one at a time with a warning; so are the lights of a series where
    /// the budget is less than the masters, the series and one light, or what judging the series
    /// holds (series_finishing_bytes). The results do not depend on it.
    std::size_t memory_budget = default_calibration_memory_budget();
    BeforePublish before_publish = {};
};

/// The file calibrate_frames writes for a light: in output.directory, the light's name without
/// its extension, output.suffix and the extension of the format (CalibrationOutput::format, else
/// the light's if it is FITS or XISF, else FITS). For a user interface that says before a run
/// which results exist already or would be the same.
[[nodiscard]] std::filesystem::path calibration_result_path(const std::filesystem::path& light,
                                                            const CalibrationOutput& output);

/// The outcome of one frame of calibrate_frames.
struct CalibratedFrame {
    std::filesystem::path input;
    std::filesystem::path output;
    /// skipped: an empty light (CalibrationOptions::skip_empty_frames), for which no result is
    /// written; kept: a light whose result existed when work on it began and was kept
    /// (ExistingResults::skip), which was not read, or whose result appeared while it was
    /// calibrated.
    enum class Status { calibrated, failed, skipped, kept, not_started };
    Status status = Status::not_started;
    /// Why it failed or was skipped.
    std::string error;
    FrameCalibration calibration;
    /// The samples outside 0 to 1 that an integer sample format of the output limited in the
    /// result (CalibrationOutput::sample_format; SaveResult::limited of starbench/image_io.h),
    /// such as those CalibrationOptions::clip off leaves below 0 and above 1 and those without a
    /// value where the flat was too low (FrameCalibration::samples_without_flat); empty for
    /// float32.
    SampleRangeCount limited;
};

struct CalibrationReport {
    FlatNormalisation flat_normalisation = FlatNormalisation::per_channel;
    std::vector<double> flat_means;
    /// Remarks about the options and masters (see CalibrationMasters::warnings).
    std::vector<std::string> warnings;
    /// The counts of the sources of the cosmetic correction (CalibrationMasters::
    /// cosmetic_sources); nothing without it.
    std::optional<CosmeticDefects> cosmetic_sources;
    /// What the series found (CalibrationOptions::series_defects, CosmeticCorrectionOptions::
    /// series); nothing with the series off.
    std::optional<SeriesDefectReport> series;
    std::vector<CalibratedFrame> frames;
    /// Whether the master dark was taken as containing the bias, and on what (CalibrationOptions::
    /// detect_dark_bias); true and given without a master dark.
    bool dark_includes_bias = true;
    DarkBiasEvidence dark_bias_evidence = DarkBiasEvidence::given;
    std::size_t calibrated = 0;
    std::size_t failed = 0;
    std::size_t skipped = 0;
    std::size_t kept = 0;
};

/// Calibrates frames and writes each result in the sample format of the output, with the input's
/// header keywords and ICC profile and the entries of CalibrationMasters::calibrate. With a series
/// (CalibrationOptions::series_defects, CosmeticCorrectionOptions::series) and at least
/// fewest_series_frames lights to calibrate, every light is read and calibrated once more before,
/// for the series; a light that cannot join it (unreadable, of another size or CFA pattern than
/// the first) fails, and with output.stop_on_error ends the series' pass
/// (CalibrationOutput::stop_on_error). The lights whose results exist at the start take no part
/// in the series. Several frames are calibrated at once within the memory budget, each on a share
/// of the threads.
///
/// Problems of single frames (a file that cannot be read, another size, a missing dark time, an
/// existing result that is not to be replaced or kept) are reported in the frame's entry and do
/// not stop the others, unless output.stop_on_error; empty frames are skipped. A light whose result
/// exists as work on it begins is not opened, also when the result appeared during the run, and
/// one whose result exists at the start is not opened to plan the memory either. Throws for
/// problems of the whole run, before any frame is read: what CalibrationMasters throws,
/// ProcessError for an empty list, an invalid suffix or sample format, a folder that cannot be
/// made, two inputs that would give the same result, or a result that would replace an input, a
/// master (the defect map included) or one of output.protected_files, and ProcessCancelled. Results
/// are written under a temporary name and renamed when complete, so a failure or a cancellation
/// leaves no partial file. Progress is reported as frames are done, and frame_done, if given, is
/// called with the index and the entry of each frame as soon as it ends (calibrated, failed,
/// skipped or kept), while other frames may still be at work, on the thread that worked on it:
/// calls may come at once from several threads, so frame_done must be safe to call so. The results
/// do not depend on the memory budget or the number of threads.
[[nodiscard]] CalibrationReport
calibrate_frames(std::span<const std::filesystem::path> lights, const CalibrationOptions& options,
                 const CalibrationOutput& output, const ExecutionContext& context = {},
                 const std::function<void(std::size_t, const CalibratedFrame&)>& frame_done = {});

/// The forms of the remarks and failures in English that calibrate_frames and
/// CalibrationMasters write, with {1}, {2}, ... where values stand (numbers, sizes, paths, CFA
/// patterns): a remark or failure about a frame is the frame's path, then ": " or " ", then one
/// of them; one about the masters or the run is one of them. For programs that show them in other
/// words or languages; a message that matches none is shown as it is.
[[nodiscard]] std::span<const std::string_view> calibration_message_forms();

} // namespace starbench
