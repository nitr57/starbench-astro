// SPDX-License-Identifier: GPL-3.0-or-later

// Declarations of processes and their parameters.
//
// A declaration is plain data. The process window with its help view, the command-line options,
// the Python signature, the MCP description and the explanation line of the user interface are
// generated from it, so everything a user needs to know about a process and its parameters is
// here and nowhere else.
//
// Identifiers are snake_case (lower-case letters, digits and single underscores, starting with a
// letter). They are stable: they appear on the command line, in Python and in saved files. Labels,
// summaries and help texts are English source strings, written for the user of the program; a
// program that shows them in another language passes a declaration through
// translated_declaration.

#pragma once

#include <starbench/credit.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

class ParameterSet;
struct ImageMetadata;

/// A point of a point list parameter, such as a control point of a curve.
struct Point {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const Point&, const Point&) = default;
};

/// The value of a point list parameter: points in their order.
///
/// A thin wrapper of std::vector<Point>. Its special members are defined in the engine rather
/// than inline, which keeps GCC from a false warning about freeing memory that was not allocated
/// (-Wfree-nonheap-object) in code that copies a ParameterValue.
class PointList {
  public:
    PointList() noexcept;
    PointList(std::initializer_list<Point> points);
    PointList(std::vector<Point> points) noexcept;
    PointList(const PointList& other);
    PointList(PointList&& other) noexcept;
    PointList& operator=(const PointList& other);
    PointList& operator=(PointList&& other) noexcept;
    ~PointList();

    [[nodiscard]] const std::vector<Point>& points() const noexcept { return points_; }
    [[nodiscard]] std::size_t size() const noexcept { return points_.size(); }
    [[nodiscard]] bool empty() const noexcept { return points_.empty(); }
    [[nodiscard]] const Point& operator[](std::size_t index) const { return points_[index]; }
    [[nodiscard]] std::vector<Point>::const_iterator begin() const noexcept {
        return points_.begin();
    }
    [[nodiscard]] std::vector<Point>::const_iterator end() const noexcept { return points_.end(); }

    friend bool operator==(const PointList& a, const PointList& b) {
        return a.points_ == b.points_;
    }

  private:
    std::vector<Point> points_;
};

/// Value of one parameter. The alternative in use is given by the parameter's type: bool for
/// boolean, std::int64_t for integer, double for real, std::string for choice parameters (the
/// identifier of the chosen option) and for text parameters (the text), and PointList for point
/// list parameters.
using ParameterValue = std::variant<bool, std::int64_t, double, std::string, PointList>;

/// Type of a parameter. The order matches the alternatives of ParameterKind.
enum class ParameterType { boolean, integer, real, choice, point_list, text };

/// How a control for a number should move through its range.
enum class ControlScale {
    /// Equal steps of the control change the value by equal amounts.
    linear,
    /// Equal steps of the control change the value by equal factors; the minimum must be above 0.
    logarithmic,
};

/// A parameter that is on or off.
struct BooleanParameter {
    bool default_value = false;
    /// For a boolean that a newer version of the process added and that an option's also_sets
    /// switches: the value that a stored set which does not list it stands for (a process icon,
    /// a step of a history or a project written before it existed), given as if the set listed
    /// it, so that the option does not switch it (stored_defaults in starbench/process.h). Empty
    /// for most: stored sets then take default_value, which an option may switch.
    std::optional<bool> stored_default = {};
};

/// A whole number within an inclusive range.
struct IntegerParameter {
    std::int64_t default_value = 0;
    std::int64_t minimum = 0;
    std::int64_t maximum = 0;
    /// Suggested change per step of a control, at least 1.
    std::int64_t step = 1;
    ControlScale scale = ControlScale::linear;
    /// Unit shown next to the value, such as "px"; empty for none.
    std::string unit;
};

/// A real number within an inclusive range.
struct RealParameter {
    double default_value = 0.0;
    double minimum = 0.0;
    double maximum = 1.0;
    /// Suggested change per step of a control, above 0.
    double step = 0.01;
    ControlScale scale = ControlScale::linear;
    /// Unit shown next to the value, such as "px" or "%"; empty for none.
    std::string unit;
    /// Number of decimals a control shows.
    int decimals = 2;
    /// For a range starting at 0 where 0 switches a limit off, the least positive setting.
    double minimum_positive = 0.0;
};

/// How a user interface offers an option of a choice.
enum class OptionOffer {
    /// Among the options, under its group: the usual case.
    listed,
    /// Only where the user asks for the options that do not belong in the list, such as a
    /// filter for the whole camera chosen as the red filter of a mono camera: valid like any
    /// other, but an unusual choice.
    on_request,
    /// Not offered: kept so that settings stored before keep their meaning, such as a curve that
    /// a collection holds twice and that is offered under its other identifier. Valid like any
    /// other; lists for the user (the window, the help of the command line, Python and MCP)
    /// leave it out, except a window that shows it while it is the value.
    hidden,
};

/// One option of a choice parameter.
struct ChoiceOption {
    /// Stable snake_case identifier; this is the parameter's value when the option is chosen.
    std::string identifier;
    std::string label;
    std::string help;
    /// For a long list, the group the option is shown under, such as the maker of a camera;
    /// options of one group follow each other. Empty for a list without groups, and in a list
    /// with groups for an option that stands by itself, such as "None".
    std::string group = {};
    /// How a user interface offers it.
    OptionOffer offer = OptionOffer::listed;
    /// Other parameters of the process, with valid values, that the option is meant with, such
    /// as the legend that a style of chart shows: choosing it sets them as well. ParameterSet::set
    /// and set_from_text set each only where it was not given, before or after the choice, so
    /// that a value given wins whatever its order; a user interface sets them when the user
    /// chooses the option. Empty for most.
    std::vector<std::pair<std::string, ParameterValue>> also_sets = {};
};

/// Whether the option is offered to the user in lists of options: not a hidden one.
[[nodiscard]] bool option_offered(const ChoiceOption& option) noexcept;

/// For a choice that a newer version of a process put in front of parameters it had before: the
/// option that those parameters stand for. A parameter set whose choice was never given takes
/// this option as soon as one of the named parameters is given (ParameterSet::set and
/// set_from_text), so that a command line, a script, a process icon or a step of a history
/// written before the choice existed, which names those parameters but not the choice, keeps
/// its meaning; the choice given, before or after them, wins.
struct ImpliedOption {
    /// An option of the choice.
    std::string option;
    /// Parameters of the same process.
    std::vector<std::string> by;
};

/// An option that an earlier version of a process offered and this version does not, with what
/// it means now, so that settings stored by the earlier version (a process icon, a step of a
/// history, a script) keep their meaning. ParameterSet::set and set_from_text accept its
/// identifier and set what it stands for; a parameter set never holds it, and user interfaces do
/// not offer it.
struct FormerChoiceOption {
    /// The identifier the earlier version used; not the identifier of a current option.
    std::string identifier;
    /// The current option of the same parameter that it is read as.
    std::string read_as;
    /// Other parameters of the process that it sets as well, with valid values: parameters that
    /// took over part of what the option meant, such as a check box added in its place.
    std::vector<std::pair<std::string, ParameterValue>> also_sets = {};
};

/// One of a list of options: a fixed list, or one that the program finds while it runs.
struct ChoiceParameter {
    /// The options of a fixed list; empty for a choice with current_options.
    std::vector<ChoiceOption> options;
    /// Identifier of the option chosen by default; for a choice with current_options, one that
    /// is always among them (such as a curve built into Starbench).
    std::string default_value;
    /// Options of earlier versions of the process that this one reads; empty for most.
    std::vector<FormerChoiceOption> former_options = {};
    /// For a choice whose options can change while the program runs, such as the spectral curves
    /// a user imports: lists the options there are now. Empty for a fixed list. Everything that
    /// needs the options (the check of a value, the controls, the command line, Python, the MCP
    /// schemas) asks choice_options at that moment, so that an option added meanwhile is offered
    /// and one that is gone is refused. Called on any thread; it must not depend on the caller.
    /// Its identifiers need not be snake_case: they name things the user made, such as a curve
    /// "my-filter.v2".
    std::function<std::vector<ChoiceOption>()> current_options = {};
    /// For a choice with current_options: what to do about a value that names no option there
    /// is now (one that was removed, or that another computer has), said after the problem in
    /// the message of ParameterError.
    std::string unavailable_help = {};
    /// The options that earlier settings stand for (ImpliedOption); empty for most.
    std::vector<ImpliedOption> implied_by = {};
    /// For a choice whose default a newer version of the process changed: the option that a
    /// stored set which does not list the choice stands for (a process icon, a step of a history
    /// or a project written before the choice existed), as stored_defaults in starbench/process.h
    /// gives it to the readers of stored sets. A set made anew, by a call that does not give the
    /// choice (the command line, Python, MCP, a new window), takes default_value. Empty for most:
    /// stored sets then take default_value too.
    std::string stored_default = {};
    /// For a choice with current_options: the option that a value among them does not name
    /// stands for, if the value is valid all the same, such as a model version of an external
    /// program while that program has not said which versions it has; nothing for a value that
    /// is not valid. It counts as a hidden option (OptionOffer::hidden): valid, left out of the
    /// lists for the user, shown by a window while it is the value. Called on any thread; empty
    /// for most.
    std::function<std::optional<ChoiceOption>(std::string_view identifier)> unlisted_option = {};
};

/// The options of a choice as they are now: the fixed list, or what current_options lists.
[[nodiscard]] std::vector<ChoiceOption> choice_options(const ChoiceParameter& choice);

/// How the points of a point list parameter are joined into a curve, as the process uses them
/// and a user interface draws them; starbench/point_curve.h computes these curves.
enum class PointCurve {
    /// Straight lines from point to point.
    straight,
    /// The smooth monotone curve of the curves process: a piecewise cubic that never overshoots
    /// the points.
    monotone_cubic,
    /// The rounder curve of the curves process (Akima's interpolation): a piecewise cubic that
    /// bends smoothly through every point and may swing a little beyond the points next to a
    /// peak or a valley.
    akima_cubic,
    /// The natural cubic spline through the points: a piecewise cubic whose slope and bend are
    /// continuous at every point and whose bend is 0 at the first and last point; the smoothest
    /// of the curves, which swings furthest beyond the points.
    natural_cubic,
};

/// A choice parameter that chooses how the points of a point list parameter are joined.
struct PointCurveChoice {
    /// The identifier of the choice parameter, in the same process.
    std::string parameter;
    /// The curve of each option of the choice, by the option's identifier; every option has one.
    std::vector<std::pair<std::string, PointCurve>> curves;
};

/// What the x of the curve through the points of a point list parameter stands for in the pixels
/// of the image the process changes: what a user interface shows the histogram of behind the
/// curve and marks for the pixel under the pointer. starbench/point_curve.h computes it.
enum class PointInput {
    /// Every sample of every channel.
    samples,
    /// The luminance of a pixel of three channels, 0.2126 R + 0.7152 G + 0.0722 B (ITU-R
    /// BT.709-6, item 3.2); the samples of other images.
    luminance,
    /// The CIE lightness L* / 100 of a pixel of three channels taken as sRGB-encoded samples,
    /// and of each sample of other images taken as a grey.
    lightness,
    /// The CIE chroma C*ab / 200 of a pixel of three channels taken as sRGB-encoded samples;
    /// nothing for other images, which have no colour.
    chroma,
    /// The first, second or third channel of an image of three or more channels; the samples of
    /// other images.
    red,
    green,
    blue,
    /// The CIE a* or b* of a pixel of three channels taken as sRGB-encoded samples, as
    /// 0.5 + a* / 256 or 0.5 + b* / 256 (0.5 for grey); nothing for other images.
    lab_a,
    lab_b,
    /// The hue H of the HSV model of A. R. Smith on the samples of a pixel of three channels as a
    /// fraction of a turn (0 red, 1/3 green, 2/3 blue), from 0 up to but not including 1; NaN
    /// for a grey, which has none, and for a pixel with a sample below 0; nothing for other
    /// images.
    hue,
    /// The saturation S of the same model, (max - min) / max of the samples of a pixel of three
    /// channels; NaN for a pixel with a sample below 0; nothing for other images.
    saturation,
    /// The relative chroma C*ab / C*max of a pixel of three channels taken as sRGB-encoded
    /// samples: its chroma as a share of the largest chroma of a colour with linear samples
    /// from 0 to 1 at its lightness and hue; 0 for a grey, above 1 for a colour beyond those
    /// samples; NaN for a pixel whose luminance is not between 0 and 1 (exclusive), which has
    /// no such colour; nothing for other images.
    relative_chroma,
};

/// A choice parameter that chooses what the x of a curve stands for.
struct PointInputChoice {
    /// The identifier of the choice parameter, in the same process.
    std::string parameter;
    /// The input of each option of the choice, by the option's identifier; every option has one.
    std::vector<std::pair<std::string, PointInput>> inputs;
};

/// The parameters of the same process that limit a curve to a range of values of the pixels it
/// acts on (starbench/tone_range.h, the Range of Curves), by their identifiers: real parameters
/// from 0 to 1 for the lower and the upper limit and the softness, a boolean for invert, and the
/// choice of the value the limits apply to (options named as in Range Selection's Select by).
/// Optional identifiers name the inward transition switch and the Gaussian radius in pixels.
/// A user interface may show the range on the curve's horizontal axis and set the limits there.
struct PointRange {
    std::string lower;
    std::string upper;
    std::string softness;
    std::string invert;
    std::string source;
    std::string inward = {};
    std::string blur = {};
};

/// A list of points (x, y) with x strictly increasing from point to point, such as the control
/// points of a curve. Every coordinate is finite and lies within its inclusive range.
struct PointListParameter {
    PointList default_value;
    /// Fewest and most points, with 1 <= minimum_count <= maximum_count.
    std::size_t minimum_count = 2;
    std::size_t maximum_count = 16;
    double x_minimum = 0.0;
    double x_maximum = 1.0;
    double y_minimum = 0.0;
    double y_maximum = 1.0;
    /// Number of decimals a control shows for a coordinate.
    int decimals = 3;
    /// Values other than the default that show what the parameter can do, such as an S-shaped
    /// curve; each is a valid value. A user interface may offer them as starting points.
    std::vector<PointList> examples;
    /// How the process joins the points into a curve; with curve_choice, the curve of the
    /// choice's default option.
    PointCurve curve = PointCurve::straight;
    /// The choice parameter that chooses the curve, if there is one: the process then joins the
    /// points with the curve of the chosen option (point_curve_of in starbench/point_curve.h).
    std::optional<PointCurveChoice> curve_choice = std::nullopt;
    /// What x stands for in the image; with input_choice, the input of the choice's default
    /// option.
    PointInput input = PointInput::samples;
    /// The choice parameter that chooses what x stands for, if there is one (point_input_of in
    /// starbench/point_curve.h).
    std::optional<PointInputChoice> input_choice = std::nullopt;
    /// For one of several point lists that are the curves of one process, each acting on its own
    /// input one after another (the targets of Curves): the place of this list in the order the
    /// process applies them, from 0. Lists of one stage act on different samples, so that their
    /// order does not matter. Point lists with a stage follow each other in the declaration; a
    /// user interface edits them in one editor, one at a time, and may show the histogram of a
    /// list's input as the lists of earlier stages leave the image. Empty for a list that stands
    /// alone.
    std::optional<int> stage = std::nullopt;
    /// The parameters that limit the process to a range of values, if it has them; the lists of
    /// one process with a stage all name the same.
    std::optional<PointRange> range = std::nullopt;
};

/// An entry of the reference of a text parameter: something the text can use, such as a name,
/// a function or an operator, how it is written and what it means.
struct TextReference {
    /// The group the entry belongs to, such as "Functions"; entries of a group follow each other.
    std::string group;
    /// How it is written, such as "clamp(a, low, high)".
    std::string usage;
    /// What it means, in a short sentence.
    std::string help;
};

/// A text, such as an expression. It is UTF-8 without control characters other than tab, line
/// feed and carriage return; what else makes a text valid (its syntax) is checked by the process
/// (Process::check), which says where the text is wrong.
struct TextParameter {
    std::string default_value;
    /// Most bytes of UTF-8, at least 1.
    std::size_t maximum_length = 1000;
    /// Values other than the default that show what the parameter can do; each passes the
    /// process's check with the other parameters at their defaults. A user interface may offer
    /// them as starting points.
    std::vector<std::string> examples;
    /// The names, functions and operators the text can use, for a text in a language of the
    /// process; empty for other texts. A user interface may show it next to the text.
    std::vector<TextReference> reference = {};
    /// Whether the text is the name of another image that the process reads
    /// (ProcessDeclaration::uses_images): a user interface may offer the open images to choose
    /// from.
    bool names_image = false;
    /// For a text that names an image: whether naming none (the empty text, the default) is a
    /// valid choice, for an image the process can do without, such as the luminance image of an
    /// LRGB combination. A user interface then keeps offering none among the open images.
    bool image_optional = false;
    /// Whether the text is a list of names of other images that the process reads, one per line
    /// (field_names in starbench/sky_mosaic.h reads it), such as the fields of a mosaic: a user
    /// interface may offer the open images to tick. Empty lines and spaces around a name do not
    /// count; a name listed twice counts once.
    bool names_images = false;
    /// What each example does, in a few words, for a menu that offers them by what they do; in
    /// the order of examples, or empty where the examples speak for themselves.
    std::vector<std::string> example_labels = {};
    /// Whether the text is a matrix of numbers, a row per line and the numbers of a row separated
    /// by spaces, such as the weights of a kernel: a user interface may offer a grid of number
    /// fields. What the text may hold is checked by the process, as for any text.
    bool holds_matrix = false;
    /// Whether the text holds what the process settled itself (ProcessDeclaration::settle_files,
    /// such as the imported curves kept with the settings) rather than what a user writes. A
    /// window shows no control for it and keeps the value it is given; a process icon does not
    /// keep it, so that the icon reads the files anew where it is used.
    bool settled = false;
};

/// The type-specific part of a parameter declaration.
using ParameterKind = std::variant<BooleanParameter, IntegerParameter, RealParameter,
                                   ChoiceParameter, PointListParameter, TextParameter>;

/// When a parameter is used: only while a choice parameter of the same process has one of the
/// given options, such as a parameter that belongs to one kind of curve, or while a boolean
/// parameter is on (or off), and that parameter is used itself. Under other values the process
/// ignores the parameter's value, and a user interface may disable its control.
///
/// Several such tests combine through all and any: the condition holds when its own test or one
/// of the conditions in any holds, and every condition in all holds as well. "Used unless A or
/// B" is {A off, all: {B off}}; "used unless A, and then when B is on or C is off" is
/// {A off, all: {B on, any: {C off}}}. A test of a parameter that is not used itself (see
/// parameter_used in starbench/process.h) does not hold.
struct ParameterCondition {
    /// The identifier of the choice or boolean parameter, declared before the parameter it
    /// governs.
    std::string parameter;
    /// For a choice: the identifiers of the options under which the condition holds, at least
    /// one. Empty for a boolean.
    std::vector<std::string> options = {};
    /// Whether a user interface hides the parameter's row while it is not used, rather than
    /// showing it disabled: for parameters of alternatives that exclude each other, such as
    /// those that describe a colour and a mono camera, whose rows would make a window long with
    /// settings that mean nothing. Only the outermost condition (ParameterDeclaration::used_when)
    /// says it; it is false in the conditions of all and any.
    bool hide = false;
    /// For a boolean: whether the condition holds while it is on (true) or off (false).
    bool when_on = true;
    /// Conditions that must hold as well; empty for most.
    std::vector<ParameterCondition> all = {};
    /// Conditions of which one holding is enough in place of this condition's own test; empty
    /// for most.
    std::vector<ParameterCondition> any = {};
};

/// How the value of a number parameter depends on the size of the image's pixels, for a preview
/// computed on a reduced copy of the image (ProcessDeclaration::reduced_preview, reduced_parameters
/// in starbench/process.h).
enum class PixelScaling {
    /// The value does not depend on the size of the pixels: a factor, a level, a share, a
    /// threshold in units of the image or of the noise.
    none,
    /// A length in pixels, such as the radius of a blur: on a copy reduced by a factor in each
    /// direction it is divided by that factor.
    length,
};

/// Declaration of one parameter of a process.
struct ParameterDeclaration {
    /// Stable snake_case identifier, unique within the process.
    std::string identifier;
    /// Short name shown next to the control.
    std::string label;
    /// What the parameter does and when to change it, shown in the explanation line.
    std::string help;
    /// Type, default value, range and presentation.
    ParameterKind kind;
    /// Whether most users can leave the parameter at its default. A user interface folds its
    /// control away at first: the section of its group starts folded, and an advanced parameter
    /// without a group is shown in a section "Fine tuning" at the end. The parameters of one
    /// group are all advanced or none. (ProcessDeclaration::folded_groups names further
    /// sections that start folded.)
    bool advanced = false;
    /// When the parameter is used; empty for a parameter that is always used. The help text says
    /// it in words as well.
    std::optional<ParameterCondition> used_when = std::nullopt;
    /// The group the parameter belongs to: a short title in title case, such as "Points", under
    /// which a user interface shows it in a section with the other parameters of the group.
    /// Parameters of one group follow each other. Empty for a parameter that belongs to no
    /// group, shown without a section.
    std::string group = {};
    /// How the value depends on the size of the image's pixels; only for an integer or real
    /// parameter of a process whose reduced preview is ReducedPreview::scaled, and there for
    /// every parameter in pixels (unit "px").
    PixelScaling scaling = PixelScaling::none;
    /// For a length (PixelScaling::length): the shortest it may become on a reduced copy, in the
    /// copy's pixels; 0 for no limit. A copy reduced further would show the process wrongly, such
    /// as a blur too narrow to reach the neighbouring pixels, so a preview reduces the image at
    /// most by the value over this (largest_reduction in starbench/process.h), and not at all
    /// where that is less than 2. It limits how far, not whether: values that have no
    /// counterpart on a reduced copy at any reduction are said with
    /// ProcessDeclaration::previewed_full_with, as Dark Structure Enhancement does with its own
    /// least scale (least_reduced_scale there, a whole number of pixels on the image, not on
    /// the copy) and no shortest_reduced.
    double shortest_reduced = 0.0;
    /// Whether the value belongs to one image rather than to the way of working: a place or a
    /// rectangle in its pixels (the rectangle of a crop, the star of a halo), the name of another
    /// open image, a centre on its sky, or what a measurement or a step of one image found and
    /// the choice that takes it as given. A program that takes settings from one image to
    /// another can leave such a value at its default (of_one_image marks one); a process icon and
    /// a step keep it as any other.
    bool of_image = false;
    /// For a parameter whose values belong to one image only at times: whether the value does.
    /// An expression of Pixel Math that reads other open images by their names (image("Ha"))
    /// belongs to the images open now, while one that reads only the image it acts on belongs to
    /// the way of working. Empty for every other parameter; such a parameter has of_image false.
    /// value_of_one_image reads both.
    std::function<bool(const ParameterValue& value)> of_image_when = {};

    [[nodiscard]] ParameterType type() const noexcept;

    /// The default value as a ParameterValue.
    [[nodiscard]] ParameterValue default_value() const;
};

/// The parameter marked as one whose value belongs to one image (ParameterDeclaration::of_image),
/// for declarations made by a helper.
[[nodiscard]] ParameterDeclaration of_one_image(ParameterDeclaration parameter);

/// Whether the value of the parameter belongs to one image: every value of a parameter marked
/// of_image, and a value that of_image_when says does.
[[nodiscard]] bool value_of_one_image(const ParameterDeclaration& parameter,
                                      const ParameterValue& value);

/// How a process runs on a GPU device, for processes that have a GPU implementation.
///
/// The CPU implementation is the reference. The GPU implementation computes in 32-bit floating
/// point; or repeats the CPU's 64-bit operations exactly with the 64-bit arithmetic of the
/// kernels' prelude (gpu/float64_way.h); or computes in that arithmetic with functions of its own
/// (logarithm, exponential) whose results differ from the C library's within the tolerance
/// (Arcsinh Stretch, Star Stretch, Dynamic Range Compression). Its result is compared with the CPU
/// result sample by sample: a sample that is NaN in one result is NaN in the other (the bits of a
/// NaN may differ), a sample that is infinite in one is the same infinity in the other, and finite
/// samples differ by at most the tolerance (a zero of either sign counts as 0).
struct GpuImplementation {
    /// Largest absolute difference between a finite sample of the CPU result and the same sample
    /// of the GPU result, for every input and every valid parameter set. Derived from an error
    /// analysis of both implementations, written next to the GPU implementation; 0 means the
    /// results are bit-identical apart from the bits of NaN.
    double tolerance = 0.0;
};

/// The fast GPU variant of a process, for previews (GpuAccuracy::fast in starbench/process.h).
///
/// It computes with the native 32-bit floating point of the device, so it is much faster than an
/// implementation that repeats the CPU's 64-bit operations, and its result differs from the CPU
/// reference by more. Results of the fast variant are meant to be looked at; a program keeps them
/// as steps only where the declaration allows it (may_be_kept), and otherwise computes a step
/// it records with the reference (the CPU, or the GpuImplementation of the declaration). A
/// document keeps the result of a step computed by the fast variant and never computes it again
/// (Document::apply). Its result is compared with the CPU result by the rule of
/// GpuImplementation, for input samples from 0 to 1 (the usual range of image data); finite
/// samples outside that range may differ by more, in proportion to their size.
struct FastGpuImplementation {
    /// Largest absolute difference between a finite sample of the CPU result and the same sample
    /// of the fast result, for input samples from 0 to 1 and every valid parameter set. Derived
    /// from an error analysis written next to the fast variant and checked on test images.
    double tolerance = 0.0;
    /// For processes that decide something at a threshold, such as whether a coefficient counts
    /// as a structure: a value within rounding of the threshold may be decided the other way,
    /// which changes the result near that place by more than the tolerance (by how much, the
    /// variant says). How many samples that affects depends on the image, so this is not a bound
    /// for every image but the fraction of samples beyond the tolerance that the tests allow on
    /// their images, with room above what was measured. 0 for processes that decide nothing at
    /// a threshold; for those, the tolerance holds for every sample.
    double outlier_fraction = 0.0;
    /// Whether the variant does so much work per sample (a filter over a neighbourhood, a
    /// multiscale decomposition) that a GPU computes it faster than the processor even with the
    /// copies of the image to the device and back. False for processes that change each sample
    /// on its own, which the processor does at the speed of its memory. A program may run
    /// previews of the processes for which it is true on a GPU also while the user has chosen
    /// the processor for steps. The program does not do so for a variant that may be kept
    /// (may_be_kept), whose previews show the bits of the step.
    bool outweighs_copying = false;
    /// Whether a program may compute the steps it keeps with the fast variant as well, not only
    /// its previews, while a GPU device is chosen: true only where the tolerance is far below
    /// what can be seen and the variant is much faster than the reference, so that the speed is
    /// worth a result that depends a little on the path that computed it. A program that does so
    /// computes the preview of such a process only where it computes the step, so that the
    /// preview shows the step's result bit for bit. The command line, Python and MCP compute
    /// with the reference unless asked for the fast variant.
    bool may_be_kept = false;
};

/// How a program may preview a process on a reduced copy. Automatic uses individual pixels
/// from 50 % upwards and block means below that. A pointwise adjustment in a pointwise stack
/// uses two means per block, combined by pixel count after rendering. Apply uses the full image.
enum class ReducedPreview {
    /// Not declared: a program previews the process at full size, as for full. Every process of
    /// Starbench declares one of the others; the tests check it.
    undeclared,
    /// A pointwise process gives the exact samples at stride 1. At larger strides it acts on
    /// block means, so the picture is approximate. With parameters for which the process is
    /// not pointwise (pointwise_with in starbench/process.h) it counts as full.
    exact,
    /// The process acts on a neighbourhood whose size its parameters give in pixels, and nothing
    /// in it depends on the whole image or on single pixels: on a copy made of the means of
    /// blocks of k by k pixels, with those parameters scaled (ParameterDeclaration::scaling), it
    /// gives about what the full result looks like at that size. The preview says that it is
    /// reduced.
    scaled,
    /// A reduced copy would mislead: the process judges single pixels (noise reduction, star
    /// sizes), measures the whole image (a stretch from statistics, a background model),
    /// changes the size, reads other images or the catalogue, or runs another program. A
    /// program previews it at full size.
    full,
};

/// Declaration of a process.
struct ProcessDeclaration {
    /// Stable snake_case identifier, unique among all processes.
    std::string identifier;
    /// Name shown in menus and in the title of the process window.
    std::string label;
    /// One sentence that says what the process does: the explanation line of the process window.
    std::string summary;
    /// Longer description: what the process does, when to use it and how the parameters work
    /// together. Paragraphs are separated by an empty line.
    std::string description;
    /// The parameters in the order a user interface shows them.
    std::vector<ParameterDeclaration> parameters;
    /// Whether the result always has the width, height and number of channels of the input (for
    /// a process that makes a selection, see makes_selection: the width and height, with one
    /// channel). Only such processes can be used as adjustment layers.
    bool keeps_size = true;
    /// Whether a linear image is still linear after the process: its samples still grow in
    /// proportion to the light that reached the sensor, up to an offset and a factor per channel
    /// and smooth or local corrections (a gradient or noise removed), so that it still needs a
    /// stretch to be seen. False for processes that map brightness through a non-linear function,
    /// such as stretches and curves, and for processes whose effect on linearity depends on what
    /// the user writes (pixel math): their result counts as stretched. Says nothing about an
    /// input that is stretched already, which stays stretched.
    bool keeps_linearity = true;
    /// For a process that keeps linearity (keeps_linearity) with some of its settings only:
    /// whether its result with these parameters counts as stretched, such as the magnitude of
    /// a convolution, or its range mapped to 0 to 1. Empty for most. keeps_linearity_with
    /// (starbench/process.h) takes both together.
    std::function<bool(const ParameterSet& parameters)> changes_linearity_with{};
    /// Whether the process is a stretch: it takes an image to the tones it is meant to be looked
    /// at with, as Histogram Stretch, Auto Stretch and the other stretches do, so that its result
    /// is to be shown as it is. A program that brightens what it shows for the screen (the
    /// display stretch of the graphical program) stops doing so for the result and for a preview
    /// of it, which it would otherwise brighten a second time. False for every other process,
    /// also for one whose result merely counts as stretched (keeps_linearity false: curves, an
    /// inversion, pixel math), which says nothing about how its result is to be looked at. A
    /// stretch never keeps linearity.
    bool stretches = false;
    /// Whether one unit of the samples still stands for the same amount of light after the
    /// process, in every channel: true for processes that move, resample, crop, blur, sharpen
    /// or denoise the image, take stars out or subtract a background, false for everything
    /// that scales or maps the samples (stretches, curves, colour balances and calibrations,
    /// combinations of images) and for whatever does not say. A flux calibration recorded in
    /// the header (starbench/flux_scale.h) holds only as long as this does: Process::apply
    /// removes its keywords from the result of a process that does not keep the scale. Says
    /// nothing for a process that changes only the header or makes a selection.
    bool keeps_flux_scale = false;
    /// For a process that keeps the flux scale (keeps_flux_scale) with some of its settings
    /// only: whether these parameters change what a unit of the samples stands for, such as a
    /// convolution whose weights are not scaled to a sum of 1. With parameters for which it says
    /// so the process counts as one that does not keep the scale (remove_stale_flux_scale in
    /// starbench/flux_scale.h). Empty for most.
    std::function<bool(const ParameterSet& parameters)> changes_flux_scale_with{};
    /// Whether the process assumes samples of 0 to 1, with 1 the brightness of white, as the
    /// stretches and Curves do: an image with a channel in data numbers (more than half of its
    /// samples above 1, starbench/data_numbers.h) is refused with a message before anything is
    /// computed, instead of turning white or staying as it is without a word. An adjustment
    /// layer takes the composite below it as it is (ExecutionContext::composite).
    bool assumes_unit_range = false;
    /// Whether the process is pointwise: each sample of the result depends only on the samples of
    /// the same pixel of the input (all its channels) and on the parameters. Not on other pixels
    /// (no neighbourhood), not on statistics or any other property of the whole image (its size
    /// included), not on the pixel's position and not on the image's metadata. Then the result
    /// for any set of pixels of an image, arranged as an image of their own (a crop, every k-th
    /// pixel in each direction, any choice of rows and columns), is the result for the whole
    /// image at those pixels, bit for bit, on the CPU; a program may compute a preview for only
    /// the pixels it shows. A process that needs the pixel's position (a vignetting
    /// correction, a gradient) or measures the image (a stretch from its median) is not
    /// pointwise. The selection is not the process's business: where a document limits a
    /// process by its selection, it mixes the result with the input by the selection's weight at
    /// the same pixel, which keeps the property for the step. Requires keeps_size and not
    /// makes_selection. The GPU implementations are not covered; they agree with the CPU within
    /// their tolerance. The tests check the property itself for every process that declares it.
    bool pointwise = false;
    /// For a pointwise process: the settings with which it measures the image instead, such as
    /// a value it finds from the image's statistics. With a parameter set that meets any of
    /// these conditions the process is not pointwise (pointwise_with in starbench/process.h).
    /// Empty for most.
    std::vector<ParameterCondition> measures_image_when{};
    /// For a pointwise process whose texts can make it measure the image, such as an expression
    /// that asks for the image's median or its position: whether these parameters do. With
    /// parameters for which it says so the process is not pointwise (pointwise_with). Empty for
    /// most.
    std::function<bool(const ParameterSet& parameters)> measures_image_with{};
    /// How a preview may be computed on a reduced copy of the image (ReducedPreview): exact for
    /// a pointwise process, scaled for a local one whose lengths scale, full for the rest.
    ReducedPreview reduced_preview = ReducedPreview::undeclared;
    /// For a process whose reduced preview is scaled: whether these parameters have no
    /// counterpart on a reduced copy, such as a length of one or two pixels that judges single
    /// pixels. With parameters for which it says so the process counts as full
    /// (reduced_preview_with in starbench/process.h). Empty for most.
    std::function<bool(const ParameterSet& parameters)> previewed_full_with{};
    /// Whether running the process again on the same input with the same parameters gives the
    /// same samples, bit for bit, on the CPU. True for the processes of Starbench itself (the
    /// tests check it for each of them). False for bridges (see external_tool), whose result can
    /// change with the external program's version, its AI model, the hardware it chooses and its
    /// own settings. The history keeps the results of steps that are not repeatable and never
    /// computes them again, and such a process cannot be an adjustment layer.
    bool repeatable = true;
    /// For a bridge, a process whose work an external program does: the identifier of that
    /// program in external_tools() (starbench/external_tools.h), such as "graxpert". Empty for
    /// the processes of Starbench itself.
    std::string external_tool{};
    /// For a process that a script of the user declares (starbench/scripts.h): the path of the
    /// script's file, in UTF-8. Empty for the processes of Starbench itself. Such a process is
    /// not repeatable either.
    std::string script{};
    /// Whether the process may ask the star catalogue (starbench/star_catalogue.h) for the stars
    /// of the image's field, such as a colour calibration that fits its factors to the spectra
    /// of those stars. It gets the catalogue through ExecutionContext::catalogue; whether a
    /// parameter set needs it says Process::needs_catalogue. Such a process cannot be an
    /// adjustment layer, and a document keeps the result of a step that ran with the catalogue
    /// at hand instead of computing it again (see starbench/history.h).
    bool uses_catalogue = false;
    /// For a process that asks the star catalogue: whether it settles parameters that need the
    /// catalogue into parameters that do not (Process::settle), such as the factors a colour
    /// calibration fitted, so that a document's history keeps those and can compute the step
    /// again. False for a process whose answer from the catalogue does not fit into a few
    /// parameters, such as the colours of thousands of stars: a document applies its step with
    /// the catalogue at hand, keeps the step's result and never computes it again (as for a
    /// bridge), and the step keeps the parameters as they were, which ask the catalogue anew
    /// where they are applied to another image.
    bool settles_catalogue = true;
    /// Whether the process may read other images besides the one it changes, named by its
    /// parameters, such as the reference whose levels a linear fit matches. It gets them through
    /// ExecutionContext::images; which images a parameter set reads says Process::images_read.
    /// Such a process settles those parameters into ones that read no other image
    /// (Process::settle), which a document's history keeps, unless settles_images is false; a
    /// process may settle what it measured and still read the images (Continuum Subtraction,
    /// whose settled weights still need the continuum images). It cannot be an adjustment
    /// layer. Which sizes the other images must have says Process::check_images.
    bool uses_images = false;
    /// For a process that reads other images (uses_images): whether it settles the parameters
    /// that read them into ones that read none, such as the fitted functions of a linear fit.
    /// A process whose result depends on the other images throughout, such as a combination of
    /// channels, does not: a document runs its step with the images as they are when it starts
    /// and keeps the result, never computing it again (starbench/history.h), and a replay of the
    /// step needs those images again.
    bool settles_images = true;
    /// For a process that reads other images (uses_images): whether it can be an adjustment
    /// layer with parameters that read none, such as an expression that names no other image.
    /// Then only parameters that read other images are refused for a layer
    /// (Process::needs_images).
    bool layer_without_images = false;
    /// For a process that reads other images (uses_images): whether they may have any width and
    /// height, such as the fields of a mosaic, which lie at different places of the sky.
    /// Process::check_images then leaves their size alone; Process::check_read_image still
    /// checks what else must fit.
    bool images_of_any_size = false;
    /// For a process that reads other images (uses_images): the identifier of its text parameter
    /// that names several of them (TextParameter::names_images), when the process is also meant
    /// to be applied to each of those images in turn, such as every field of a mosaic onto one
    /// sky grid. A user interface may then apply it to all of them at once, each image getting
    /// its own step, with the parameters settled (Process::settle) on each image against the
    /// named images as they all were before the first step, so that one step does not change
    /// what the next one is settled with. Empty for most.
    std::string applies_to_named_images{};
    /// Whether the process needs the astrometric solution of the image (starbench/
    /// world_coordinates.h), such as the reprojection onto a sky grid: it refuses an image whose
    /// header has none, saying how to get one. A document gives it the document's header for the
    /// masks and the selection of a whole-image step as well.
    bool needs_solution = false;
    /// Whether the process makes a selection: its result is a single-channel image of the
    /// input's width and height whose samples are weights from 0 to 1 (never NaN), such as the
    /// places of the stars. keeps_size is true for such a process; it cannot be an adjustment
    /// layer. Applied as a plain process (command line, Python) its result replaces the image;
    /// a document makes its selection from it (Document::select).
    bool makes_selection = false;
    /// Whether the process changes only the header of the image (its metadata), never a sample,
    /// such as image_header, which edits the header keywords. Process::apply leaves the samples
    /// as they are and copies none; a document records such a step as a change of its metadata
    /// that can be replayed, whatever layer is active, and copies no pixels for it. It is no
    /// pixel operation: it cannot be an adjustment layer, act on a mask or the selection, or
    /// make a selection. Requires keeps_size, and neither pointwise nor makes_selection.
    bool header_only = false;
    /// Whether the process always acts on the whole image, however a step of it is asked for: on
    /// the pixels of every pixel layer, hidden ones and those in groups included, whichever layer
    /// is active, and not limited by the selection. For a process whose result holds for the
    /// image only as a whole, because it changes the samples together with the metadata that
    /// explains them, which the image has once: a conversion of the colours by the image's ICC
    /// profile, which would leave a layer or an area it skipped without the profile it needs.
    /// Document::apply, with or without a target, is then Document::apply_to_all_layers without
    /// the selection, and every layer is computed with the metadata the image had before the
    /// step; masks and the selection stay. The process acts on no mask and no selection and
    /// cannot be an adjustment layer. Requires keeps_size, and neither header_only nor
    /// makes_selection. Process::apply, which sees one image, does nothing else for it.
    bool every_layer = false;
    /// Whether the defaults lack a value that only the user can give, such as the position of
    /// the star whose halo Halo Removal removes: Process::check refuses them, saying what to
    /// give, until it is given. The program and its MCP server do not offer such a process as an
    /// adjustment layer, which they make with the defaults before its window opens;
    /// Document::add_adjustment_layer does not check it.
    bool defaults_incomplete = false;
    /// Whether the samples of the result may depend on the image's metadata (its header
    /// keywords, ICC profile and display function), refusals included: the world coordinates
    /// and observation time of a colour calibration with the catalogue, the pattern of a colour
    /// filter array that a geometric process refuses to interpolate. A document computes the
    /// adjustment layer of such a process again when the metadata changes, and keeps the
    /// composites of every other one (see "Render cache" at Document::render). False for a
    /// pointwise process. The tests check, for every process that can be an adjustment layer and
    /// does not declare it, that its samples are the same whatever the metadata.
    bool reads_metadata = false;
    /// For a process whose parameters, or the header of the image it acts on, name files that
    /// it reads at each run, such as the imported spectral curves that Dual-Band Separation and
    /// Broadband Star Colour choose by identifier (processes/kept_curves.h): gives the
    /// parameters with what they read settled into them (a text parameter that is
    /// TextParameter::settled), so that the process gives the same result with them whatever
    /// the files come to hold and whether they are still there. The metadata is that of the
    /// image the process acts on, for the files its header names (the curves of the image's
    /// colour calibration). What is settled already stays as it is. A document settles so the
    /// parameters of every step and adjustment layer of the process (Document::apply,
    /// add_adjustment_layer, set_adjustment_parameters); a call that gives no document reads the
    /// files at the call. Meant for a set that passed the check; throws ProcessError for a file
    /// that is not there. Empty for every process that reads nothing but the image, its
    /// metadata, the parameters, the star catalogue and other images (those two are
    /// Process::settle's).
    std::function<ParameterSet(const ParameterSet& parameters, const ImageMetadata& metadata)>
        settle_files{};
    /// The GPU implementation and its tolerance; empty for a process that runs on the CPU only.
    std::optional<GpuImplementation> gpu;
    /// The fast GPU variant for previews (and steps, where it may be kept) and its tolerance;
    /// empty for a process without one, which previews compute as steps do.
    std::optional<FastGpuImplementation> fast_gpu{};
    /// Groups of parameters (ParameterDeclaration::group) whose sections a user interface shows
    /// folded at first although their parameters are not advanced: where the window would not
    /// fit a small screen with every section open, the group whose settings can also be reached
    /// another way, such as by the handles of a plot. Sections of advanced parameters start
    /// folded anyway.
    std::vector<std::string> folded_groups{};
    /// For a process that changes the size: values that a document gives these parameters when
    /// it applies the process to a layer mask or the selection in a whole-image step
    /// (Document::apply), in place of the step's own, such as a fill of 0 for the area that an
    /// expansion of the canvas adds, so that a layer above the bottom one does not cover it and
    /// it is not selected, whatever the pixels get there. Each value is valid for its parameter.
    /// Empty for most processes.
    std::vector<std::pair<std::string, ParameterValue>> mask_parameters{};
    /// The other free programs whose method, idea, defaults, code or data the process takes up, as
    /// its Sources comment and docs/provenance.md say (starbench/credit.h). Shown as a line of
    /// the process window, listed in the About window and given by the command line, Python and
    /// MCP. Empty for most.
    std::vector<Credit> credits{};

    /// The parameter with the given identifier, or nullptr.
    [[nodiscard]] const ParameterDeclaration*
    find_parameter(std::string_view parameter_identifier) const;
};

/// Name of a parameter type as used in messages and descriptions: "boolean", "integer", "real",
/// "choice", "point_list" or "text".
[[nodiscard]] std::string_view parameter_type_name(ParameterType type) noexcept;

/// Gives a text of a declaration in the language of a user interface: called with the identifier
/// of the process and the English text, it returns the translation, or the text itself where it
/// has none.
using DeclarationTranslator =
    std::function<std::string(std::string_view process, std::string_view text)>;

/// The declaration with every text it shows a user passed through translate: the label, summary
/// and description of the process; the label, help, group and unit of each parameter; the label,
/// help and group of each option of a fixed choice and the help for an unavailable one; the
/// groups and help of the reference of a text parameter; and the folded groups, so that they
/// still name the groups. Identifiers, values, defaults, examples and the usage of a reference
/// entry stay as they are, and so do the options a choice lists while the program runs
/// (current_options), which name things the user made.
[[nodiscard]] ProcessDeclaration translated_declaration(ProcessDeclaration declaration,
                                                        const DeclarationTranslator& translate);

} // namespace starbench
