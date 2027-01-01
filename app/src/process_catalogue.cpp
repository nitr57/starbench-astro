// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_catalogue.h"

#include "file_io.h"
#include "language.h"

#include <starbench/scripts.h>

#include <QCoreApplication>
#include <QSettings>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace starbench::app {

namespace {

constexpr const char* context = "starbench::app::ToolPanel";

struct GroupRow {
    const char* title;
    std::span<const std::string_view> identifiers;
};

// The grouping table: the groups in the order of the work from a stacked image to a finished
// photo, each with its processes and commands by identifier. The bridges to external tools
// follow in a group of their own; processes named nowhere are listed under "Other".
// Preprocessing comes first: it works on the frames of a night and makes the stacked image the
// other groups work on. Frame Review leads it: frames spoiled by cloud, trails or guiding are
// best left out before any work is spent on them, and it looks through raw, calibrated and
// aligned frames alike. Line Pattern Removal, for an open image, follows Cosmetic Correction,
// which removes the same pattern from frame files.
constexpr std::array<std::string_view, 9> preprocessing{
    "frame_review",         "calibration", "cosmetic_correction",
    "line_pattern_removal", "debayer",     "star_alignment",
    "local_normalisation",  "integration", "drizzle_integration"};
constexpr std::array<std::string_view, 3> geometry{"crop", "rotate", "resample"};
// Halo Removal follows the gradient removal: it fits its own background beyond the halo, which a
// gradient left in the image would tilt.
constexpr std::array<std::string_view, 4> background{
    "gradient_removal", "reference_gradient_removal", "halo_removal", "neutral_background"};
// The commands on channels come after the background, which is flattened on the stack of each
// filter, and before the colour, which needs the colour image they make. LRGB Combination, a
// process, stands beside Combine Channels: it combines channel images too, the luminance with the
// colour. Add Narrowband, a process, puts a one-channel image in a colour into a colour image,
// as Combine Channels gives a source a colour. Dual-Band Separation, a process too, takes the two
// lines of a dual-band image apart, as Split Channels takes the channels; Continuum Subtraction
// follows it, which keeps only the line of a narrowband channel before it joins the others.
constexpr std::array<std::string_view, 7> channels{
    "combine_channels",     "lrgb_combination",      "add_narrowband",   "split_channels",
    "dual_band_separation", "continuum_subtraction", "extract_luminance"};
// The astrometric solution comes before the colour, whose calibration with the spectra of the
// stars needs to know which stars the image shows. Annotation draws what the solution names.
constexpr std::array<std::string_view, 2> astrometry{"plate_solve", "annotate"};
// The mosaic follows the solutions of its fields and comes before the colour, which is
// calibrated on the joined image: the fields onto one sky grid, matched in brightness and
// background, then joined.
constexpr std::array<std::string_view, 3> mosaic{"sky_grid_reprojection", "field_match",
                                                 "field_join"};
// Linear Fit matches the levels of channels and images to each other, which they need before
// the colour is calibrated and balanced. Broadband Star Colour follows the calibration, whose
// white and curves it takes. Flux Calibration measures with the same curves what the samples
// stand for, once the colour is calibrated and before a later step changes their scale. Colour
// Ranges follows Saturation, which it extends to ranges of hues. Convert to sRGB comes first: a
// foreign colour profile is converted before anything else is done to the image.
constexpr std::array<std::string_view, 10> colour{"convert_to_srgb",
                                                  "linear_fit",
                                                  "spectrophotometric_colour_calibration",
                                                  "duo_narrowband_calibration",
                                                  "broadband_star_colour",
                                                  "flux_calibration",
                                                  "colour_balance",
                                                  "green_cast_removal",
                                                  "saturation",
                                                  "colour_ranges"};
// Display Stretch comes first, followed by the automatic stretches that measure the sky.
// The tools for working on stars alone come last.
constexpr std::array<std::string_view, 11> stretch{"display_stretch",
                                                   "auto_stretch",
                                                   "statistical_stretch",
                                                   "balanced_stretch",
                                                   "detail_preserving_stretch",
                                                   "masked_stretch",
                                                   "midtone_stretch",
                                                   "arcsinh_stretch",
                                                   "generalised_hyperbolic_stretch",
                                                   "star_stretch",
                                                   "faint_stars"};
// Invert is a tone curve too, the straight line from white to black, and is looked for with the
// curves rather than with the formulas of pixel math. Adaptive Histogram Equalisation follows
// Dynamic Range Compression: both give the tones a curve that depends on the place, the one to
// compress large bright areas, the other to bring out local contrast.
constexpr std::array<std::string_view, 4> tone{"curves", "dynamic_range_compression",
                                               "adaptive_histogram_equalisation", "invert"};
// Dark Structure Enhancement follows the sharpening: both bring out structure by scales, the
// one the fine detail, the other the dark lanes and nebulae of middle sizes. Multiscale Detail,
// which changes and denoises every scale on its own, follows them. Convolution, the general form
// of Gaussian Blur, follows it.
constexpr std::array<std::string_view, 7> detail{"wavelet_noise_reduction",
                                                 "wavelet_sharpening",
                                                 "dark_structure_enhancement",
                                                 "multiscale_detail",
                                                 "unsharp_mask",
                                                 "gaussian_blur",
                                                 "convolution"};
constexpr std::array<std::string_view, 3> selection{"star_selection", "brightness_selection",
                                                    "morphological_filter"};
constexpr std::array<std::string_view, 1> mathematics{"pixel_math"};
// The tools that tell about an image: Statistics, Line Profile, Star Measurement, Aberration
// Inspector and Field Illumination change nothing in it, Image Header shows the header and
// corrects what it says.
constexpr std::array<std::string_view, 6> information{"image_header",         "statistics",
                                                      "line_profile",         "star_measurement",
                                                      "aberration_inspector", "field_illumination"};
constexpr std::array<GroupRow, 13> table{{
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Preprocessing"), preprocessing},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Geometry"), geometry},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Background"), background},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Channels"), channels},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Astrometry"), astrometry},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Mosaic"), mosaic},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Colour"), colour},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Stretch"), stretch},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Tone"), tone},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Noise and Detail"), detail},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Selection"), selection},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Mathematics"), mathematics},
    {QT_TRANSLATE_NOOP("starbench::app::ToolPanel", "Information"), information},
}};

// The texts of the commands on channels in the context of File › Channels, whose status tips
// are the summaries, so that the menu and the list say the same; those of Plate Solve in the
// context of its window, and so those of Calibration, Cosmetic Correction, Debayer, Star
// Alignment, Local Normalisation, Integration, Drizzle Integration, Statistics, Line Profile,
// Frame Review and Display Stretch.
constexpr const char* channel_context = "starbench::app::ChannelCommands";
constexpr const char* plate_context = "starbench::app::PlateSolveWindow";
constexpr const char* calibration_context = "starbench::app::CalibrationWindow";
constexpr const char* star_alignment_context = "starbench::app::StarAlignmentWindow";
constexpr const char* integration_context = "starbench::app::IntegrationWindow";
constexpr const char* drizzle_context = "starbench::app::DrizzleWindow";
constexpr const char* statistics_context = "starbench::app::StatisticsWindow";
constexpr const char* line_profile_context = "starbench::app::LineProfileWindow";
constexpr const char* normalisation_context = "starbench::app::LocalNormalisationWindow";
constexpr const char* cosmetic_context = "starbench::app::CosmeticCorrectionWindow";
constexpr const char* debayer_context = "starbench::app::DebayerWindow";
constexpr const char* star_measurement_context = "starbench::app::StarMeasurementWindow";
constexpr const char* aberration_context = "starbench::app::AberrationInspectorWindow";
constexpr const char* illumination_context = "starbench::app::FieldIlluminationWindow";
constexpr const char* display_stretch_context = "starbench::app::DisplayStretchWindow";
constexpr const char* review_context = "starbench::app::FrameReviewWindow";
constexpr std::array<CatalogueCommand, 18> commands{{
    {"frame_review", QT_TRANSLATE_NOOP("starbench::app::FrameReviewWindow", "Frame Review"),
     QT_TRANSLATE_NOOP("starbench::app::FrameReviewWindow",
                       "Looks through many frames quickly before they are stacked, all at one "
                       "zoom, to reject those spoiled by cloud, trails, wind or guiding: on a list "
                       "of its own, or on the list of a window of frames."),
     review_context, false,
     // Another name of such a tool, found by the search; the label stays Frame Review.
     QT_TRANSLATE_NOOP("starbench::app::FrameReviewWindow", "blink")},
    {"calibration", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Calibration"),
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow",
                       "Calibrates light frames with master bias, dark, flat and flat-dark "
                       "frames into a folder."),
     calibration_context},
    {"cosmetic_correction",
     QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Cosmetic Correction"),
     QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow",
                       "Replaces the hot, cold and dead pixels and the defective columns of "
                       "frames, from a master dark, a defect map or list and what it finds in "
                       "each frame, into a folder."),
     cosmetic_context},
    {"debayer", QT_TRANSLATE_NOOP("starbench::app::DebayerWindow", "Debayer"),
     QT_TRANSLATE_NOOP("starbench::app::DebayerWindow",
                       "Makes the raw frames of a one-shot colour camera into colour images, "
                       "into a folder."),
     debayer_context},
    {"star_alignment", QT_TRANSLATE_NOOP("starbench::app::StarAlignmentWindow", "Star Alignment"),
     QT_TRANSLATE_NOOP("starbench::app::StarAlignmentWindow",
                       "Aligns frames onto a reference frame by their stars into a folder, ready "
                       "to be stacked."),
     star_alignment_context},
    {"local_normalisation",
     QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Local Normalisation"),
     QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow",
                       "Brings registered frames to a reference pixel by pixel, the brightness "
                       "of their stars and the gradients of their sky, before they are "
                       "stacked."),
     normalisation_context},
    {"integration", QT_TRANSLATE_NOOP("starbench::app::IntegrationWindow", "Integration"),
     QT_TRANSLATE_NOOP("starbench::app::IntegrationWindow",
                       "Integrates registered frames into one image, with the normalisation, "
                       "weights and rejection chosen."),
     integration_context},
    {"drizzle_integration",
     QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Drizzle Integration"),
     QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow",
                       "Drizzles the frames of a registration record onto a finer grid without "
                       "interpolating them, raw colour frames straight from their mosaic."),
     drizzle_context},
    {"combine_channels", QT_TRANSLATE_NOOP("starbench::app::ChannelCommands", "Combine Channels"),
     QT_TRANSLATE_NOOP("starbench::app::ChannelCommands",
                       "Makes a colour image from one-channel images, such as stacks taken "
                       "through red, green and blue or narrowband filters."),
     channel_context},
    {"split_channels", QT_TRANSLATE_NOOP("starbench::app::ChannelCommands", "Split Channels"),
     QT_TRANSLATE_NOOP("starbench::app::ChannelCommands",
                       "Opens the channels of the active colour image as new images: red, green "
                       "and blue, or the components of another colour space."),
     channel_context, true},
    {"extract_luminance", QT_TRANSLATE_NOOP("starbench::app::ChannelCommands", "Extract Luminance"),
     QT_TRANSLATE_NOOP("starbench::app::ChannelCommands",
                       "Opens the linear luminance of the active colour image as a new "
                       "one-channel image: for linear images."),
     channel_context, true},
    {"plate_solve", QT_TRANSLATE_NOOP("starbench::app::PlateSolveWindow", "Plate Solve"),
     QT_TRANSLATE_NOOP("starbench::app::PlateSolveWindow",
                       "Finds where on the sky the active image looks, from its stars and those "
                       "of the Gaia catalogue, and writes it into the header keywords."),
     plate_context, true},
    {"statistics", QT_TRANSLATE_NOOP("starbench::app::StatisticsWindow", "Statistics"),
     QT_TRANSLATE_NOOP("starbench::app::StatisticsWindow",
                       "Shows exact statistics of the data of an image, per channel: mean, "
                       "median, extremes, deviations, noise; changes nothing."),
     statistics_context, true},
    {"line_profile", QT_TRANSLATE_NOOP("starbench::app::LineProfileWindow", "Line Profile"),
     QT_TRANSLATE_NOOP("starbench::app::LineProfileWindow",
                       "Shows the values of an image along a line drawn on it, per channel: the "
                       "width of a filament, the course of a gradient, the step at a seam; changes "
                       "nothing."),
     line_profile_context, true},
    {"star_measurement",
     QT_TRANSLATE_NOOP("starbench::app::StarMeasurementWindow", "Star Measurement"),
     QT_TRANSLATE_NOOP("starbench::app::StarMeasurementWindow",
                       "Measures the stars of an image: FWHM, eccentricity and half flux "
                       "diameter with their spread, a map over the field, every star, and image "
                       "files compared; changes nothing."),
     star_measurement_context, true},
    {"aberration_inspector",
     QT_TRANSLATE_NOOP("starbench::app::AberrationInspectorWindow", "Aberration Inspector"),
     QT_TRANSLATE_NOOP("starbench::app::AberrationInspectorWindow",
                       "Shows the stars of the corners, edges and centre side by side and tells "
                       "tilt, field curvature and elongation apart; changes nothing."),
     aberration_context, true},
    {"field_illumination",
     QT_TRANSLATE_NOOP("starbench::app::FieldIlluminationWindow", "Field Illumination"),
     QT_TRANSLATE_NOOP("starbench::app::FieldIlluminationWindow",
                       "Measures how evenly an image is illuminated: the falloff towards the "
                       "corners (vignetting), its centre, dust shadows and a slope, of a light, "
                       "a flat, a flat-corrected image or a stack, and whether a flat corrected "
                       "too much or too little; changes nothing."),
     illumination_context, true},
    {"display_stretch",
     QT_TRANSLATE_NOOP("starbench::app::DisplayStretchWindow", "Display Stretch"),
     QT_TRANSLATE_NOOP("starbench::app::DisplayStretchWindow",
                       "Adjusts how an image window brightens the image for the screen, "
                       "automatically or by hand; changes no sample."),
     display_stretch_context, true},
}};

// The windows that serve more than one process. Gradient Removal and Gradient Removal by
// Reference answer one question, how the background of the image is found: from the image alone
// with a polynomial or a flexible surface, or against a reference of the same sky. One window
// with that choice at the top lets the user compare the ways without looking for another
// window, and the Background group lists the question once.
constexpr std::array<WindowMethod, 3> gradient_methods{{
    {"gradient_removal", "model", "polynomial",
     QT_TRANSLATE_NOOP("starbench::app::ProcessWindow", "Polynomial")},
    {"gradient_removal", "model", "flexible",
     QT_TRANSLATE_NOOP("starbench::app::ProcessWindow", "Flexible surface")},
    {"reference_gradient_removal", "", "",
     QT_TRANSLATE_NOOP("starbench::app::ProcessWindow", "By reference")},
}};
constexpr std::array<std::span<const WindowMethod>, 1> shared_windows{{gradient_methods}};
constexpr std::array<std::string_view, 1> shared_parameters{"result"};

const QString recent_key = QStringLiteral("tool_panel/recent");
const QString favourites_key = QStringLiteral("tool_panel/favourites");
const QString hidden_key = QStringLiteral("tool_panel/hidden");

/// The entry of a stored identifier, as it is listed (listed_entry); empty for one of neither a
/// process nor a command.
CatalogueEntry stored_entry(const QString& identifier) {
    const QByteArray bytes = identifier.toUtf8();
    return listed_entry(
        find_entry(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size()))));
}

/// An identifier stored in the settings, and its entry, empty for one that is unknown now.
struct Stored {
    QString identifier;
    CatalogueEntry entry;
};

/// What is stored under the key, each once.
std::vector<Stored> stored(const QSettings& store, const QString& key) {
    std::vector<Stored> list;
    for (const QString& identifier : store.value(key).toStringList()) {
        const CatalogueEntry entry = stored_entry(identifier);
        const bool again = std::any_of(list.begin(), list.end(), [&](const Stored& earlier) {
            return entry ? earlier.entry == entry : earlier.identifier == identifier;
        });
        if (!again) {
            list.push_back({entry ? to_qstring(entry.identifier()) : identifier, entry});
        }
    }
    return list;
}

/// The entries of the identifiers stored under the key, each once, as they are listed
/// (listed_entry); identifiers of neither a process nor a command are skipped.
std::vector<CatalogueEntry> stored_entries(const QSettings& store, const QString& key) {
    std::vector<CatalogueEntry> list;
    for (const Stored& one : stored(store, key)) {
        if (one.entry) {
            list.push_back(one.entry);
        }
    }
    return list;
}

/// Stores the identifiers of the list under the key; an empty list leaves none there.
void store_list(QSettings& store, const QString& key, const std::vector<Stored>& list) {
    if (list.empty()) {
        store.remove(key);
        return;
    }
    QStringList identifiers;
    for (const Stored& one : list) {
        identifiers << one.identifier;
    }
    store.setValue(key, identifiers);
}

} // namespace

std::span<const CatalogueCommand> catalogue_commands() { return commands; }

const CatalogueCommand* find_command(std::string_view identifier) {
    const auto found =
        std::find_if(commands.begin(), commands.end(), [&](const CatalogueCommand& command) {
            return command.identifier == identifier;
        });
    return found == commands.end() ? nullptr : &*found;
}

std::string_view CatalogueEntry::identifier() const {
    if (process_ != nullptr) {
        return process_->declaration().identifier;
    }
    return command_ != nullptr ? command_->identifier : std::string_view();
}

QString CatalogueEntry::label() const {
    if (process_ != nullptr) {
        return to_qstring(process_->declaration().label);
    }
    return command_ != nullptr ? QCoreApplication::translate(command_->context, command_->label)
                               : QString();
}

QString CatalogueEntry::search_words() const {
    if (process_ != nullptr) {
        // The names of the other processes of its window and of the window's methods.
        const std::string_view own = process_->declaration().identifier;
        QStringList words;
        for (const WindowMethod& method : window_methods(own)) {
            const Process* other = find_process(method.process);
            if (other != nullptr && method.process != own) {
                // Its name in English and translated, and its identifier, which is the same in
                // every language.
                const std::string& english = other->source_declaration().label;
                const QString identifier = to_qstring(method.process);
                for (const QString& word :
                     {to_qstring(english), to_qstring(other->declaration().label),
                      QCoreApplication::translate(engine_text_context(method.process).c_str(),
                                                  english.c_str()),
                      identifier,
                      QString(identifier).replace(QLatin1Char('_'), QLatin1Char(' '))}) {
                    if (!words.contains(word)) {
                        words << word;
                    }
                }
            }
            const QString given = QString::fromLatin1(method.label);
            const QString translated =
                QCoreApplication::translate("starbench::app::ProcessWindow", method.label);
            words << given;
            if (translated != given) {
                words << translated;
            }
        }
        return words.join(QLatin1Char(' '));
    }
    if (command_ == nullptr || command_->search_words == nullptr) {
        return {};
    }
    const QString given = QString::fromLatin1(command_->search_words);
    const QString translated =
        QCoreApplication::translate(command_->context, command_->search_words);
    return translated == given ? given : given + QLatin1Char(' ') + translated;
}

QString CatalogueEntry::summary() const {
    if (process_ != nullptr) {
        return to_qstring(process_->declaration().summary);
    }
    return command_ != nullptr ? QCoreApplication::translate(command_->context, command_->summary)
                               : QString();
}

CatalogueEntry find_entry(std::string_view identifier) {
    if (const Process* process = find_process(identifier)) {
        return *process;
    }
    if (const CatalogueCommand* command = find_command(identifier)) {
        return *command;
    }
    return {};
}

std::span<const WindowMethod> window_methods(std::string_view process) {
    for (const std::span<const WindowMethod> methods : shared_windows) {
        if (std::any_of(methods.begin(), methods.end(),
                        [&](const WindowMethod& method) { return method.process == process; })) {
            return methods;
        }
    }
    return {};
}

bool is_stretch_tool(std::string_view identifier) noexcept {
    return std::find(stretch.begin(), stretch.end(), identifier) != stretch.end();
}

std::string_view window_process(std::string_view process) {
    const std::span<const WindowMethod> methods = window_methods(process);
    return methods.empty() ? process : methods.front().process;
}

std::size_t method_of(const Process& process, const ParameterSet& parameters) {
    const std::string_view own = process.declaration().identifier;
    const std::span<const WindowMethod> methods = window_methods(own);
    std::optional<std::size_t> first;
    for (std::size_t i = 0; i < methods.size(); ++i) {
        if (methods[i].process != own) {
            continue;
        }
        if (!first) {
            first = i;
        }
        if (!methods[i].parameter.empty() &&
            process.declaration().find_parameter(methods[i].parameter) != nullptr &&
            parameters.choice(methods[i].parameter) == methods[i].option) {
            return i;
        }
    }
    return first.value_or(0);
}

std::span<const std::string_view> shared_window_parameters() { return shared_parameters; }

CatalogueEntry listed_entry(const CatalogueEntry& entry) {
    const Process* process = entry.process();
    if (process == nullptr) {
        return entry;
    }
    const std::string_view own = process->declaration().identifier;
    const std::string_view window = window_process(own);
    if (window == own) {
        return entry;
    }
    const Process* serving = find_process(window);
    return serving != nullptr ? CatalogueEntry(*serving) : entry;
}

std::vector<const Process*> listed_processes() {
    const std::span<const Process* const> own = all_processes();
    std::vector<const Process*> listed(own.begin(), own.end());
    const std::vector<const Process*> scripts = script_processes();
    listed.insert(listed.end(), scripts.begin(), scripts.end());
    return listed;
}

// The context is written out where a text stands in the call, since lupdate does not read it
// from the constant.
QString other_group_title() {
    return QCoreApplication::translate("starbench::app::ToolPanel", "Other");
}

std::vector<CatalogueGroup> catalogue_groups(std::span<const Process* const> processes,
                                             std::span<const CatalogueCommand> commands) {
    std::vector<CatalogueGroup> groups;
    // A process served by the window of another one given is listed as that one.
    std::vector<const Process*> named;
    for (const Process* process : processes) {
        const std::string_view own = process->declaration().identifier;
        const std::string_view window = window_process(own);
        if (window != own &&
            std::any_of(processes.begin(), processes.end(), [&](const Process* given) {
                return given->declaration().identifier == window;
            })) {
            named.push_back(process);
        }
    }
    for (const GroupRow& row : table) {
        CatalogueGroup group{
            QCoreApplication::translate(context, row.title), {}, QString::fromLatin1(row.title)};
        for (const std::string_view identifier : row.identifiers) {
            const auto process =
                std::find_if(processes.begin(), processes.end(), [&](const Process* given) {
                    return given->declaration().identifier == identifier;
                });
            if (process != processes.end() &&
                std::find(named.begin(), named.end(), *process) == named.end()) {
                group.entries.emplace_back(**process);
                named.push_back(*process);
                continue;
            }
            const auto command =
                std::find_if(commands.begin(), commands.end(), [&](const CatalogueCommand& given) {
                    return given.identifier == identifier;
                });
            if (command != commands.end()) {
                group.entries.emplace_back(*command);
            }
        }
        if (!group.entries.empty()) {
            groups.push_back(std::move(group));
        }
    }
    CatalogueGroup external{
        QCoreApplication::translate("starbench::app::ToolPanel", "External Tools"),
        {},
        QStringLiteral("External Tools")};
    for (const Process* process : processes) {
        if (!process->declaration().external_tool.empty() &&
            std::find(named.begin(), named.end(), process) == named.end()) {
            external.entries.emplace_back(*process);
            named.push_back(process);
        }
    }
    if (!external.entries.empty()) {
        groups.push_back(std::move(external));
    }
    CatalogueGroup scripts{
        QCoreApplication::translate(context, "Scripts"), {}, QStringLiteral("Scripts")};
    for (const Process* process : processes) {
        if (!process->declaration().script.empty() &&
            std::find(named.begin(), named.end(), process) == named.end()) {
            scripts.entries.emplace_back(*process);
            named.push_back(process);
        }
    }
    if (!scripts.entries.empty()) {
        groups.push_back(std::move(scripts));
    }
    CatalogueGroup other{other_group_title(), {}, QStringLiteral("Other")};
    for (const Process* process : processes) {
        if (std::find(named.begin(), named.end(), process) == named.end()) {
            other.entries.emplace_back(*process);
        }
    }
    if (!other.entries.empty()) {
        groups.push_back(std::move(other));
    }
    return groups;
}

bool entry_matches(const CatalogueEntry& entry, const QString& search) {
    const QString identifier = to_qstring(entry.identifier());
    const QStringList fields{entry.label(), identifier,
                             QString(identifier).replace(QLatin1Char('_'), QLatin1Char(' ')),
                             entry.summary(), entry.search_words()};
    const QStringList words = search.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return std::all_of(words.begin(), words.end(), [&](const QString& word) {
        return std::any_of(fields.begin(), fields.end(), [&](const QString& field) {
            return field.contains(word, Qt::CaseInsensitive);
        });
    });
}

std::vector<CatalogueGroup> filter_groups(const std::vector<CatalogueGroup>& groups,
                                          const QString& search) {
    std::vector<CatalogueGroup> filtered;
    for (const CatalogueGroup& group : groups) {
        CatalogueGroup kept{group.title, {}, group.key};
        for (const CatalogueEntry& entry : group.entries) {
            if (entry_matches(entry, search)) {
                kept.entries.push_back(entry);
            }
        }
        if (!kept.entries.empty()) {
            filtered.push_back(std::move(kept));
        }
    }
    return filtered;
}

RecentProcesses::RecentProcesses(QSettings& store) : store_(store) {}

std::vector<CatalogueEntry> RecentProcesses::all() const {
    return stored_entries(store_, recent_key);
}

std::vector<CatalogueEntry>
RecentProcesses::entries(const std::vector<CatalogueEntry>& left_out) const {
    std::vector<CatalogueEntry> list;
    for (const CatalogueEntry& entry : all()) {
        if (std::find(left_out.begin(), left_out.end(), entry) == left_out.end()) {
            list.push_back(entry);
        }
        if (static_cast<int>(list.size()) == limit) {
            break;
        }
    }
    return list;
}

void RecentProcesses::note(const CatalogueEntry& used) {
    const CatalogueEntry entry = listed_entry(used);
    QStringList identifiers{to_qstring(entry.identifier())};
    for (const CatalogueEntry& earlier : all()) {
        if (earlier != entry && identifiers.size() < kept) {
            identifiers << to_qstring(earlier.identifier());
        }
    }
    store_.setValue(recent_key, identifiers);
}

void RecentProcesses::clear() { store_.remove(recent_key); }

FavouriteProcesses::FavouriteProcesses(QSettings& store) : store_(store) {}

std::vector<CatalogueEntry> FavouriteProcesses::entries() const {
    return stored_entries(store_, favourites_key);
}

bool FavouriteProcesses::contains(const CatalogueEntry& entry) const {
    const std::vector<CatalogueEntry> list = entries();
    return std::find(list.begin(), list.end(), listed_entry(entry)) != list.end();
}

void FavouriteProcesses::add(const CatalogueEntry& given, int place,
                             const std::vector<CatalogueEntry>& uncounted) {
    const CatalogueEntry entry = listed_entry(given);
    if (!entry) {
        return;
    }
    std::vector<Stored> list = stored(store_, favourites_key);
    const auto is_entry = [&](const Stored& one) { return one.entry == entry; };
    // Where it was, behind all for a new one.
    const auto earlier = std::find_if(list.begin(), list.end(), is_entry) - list.begin();
    std::erase_if(list, is_entry);
    // Where those that the place counts are among all.
    std::vector<std::ptrdiff_t> counted;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].entry &&
            std::find(uncounted.begin(), uncounted.end(), list[i].entry) == uncounted.end()) {
            counted.push_back(static_cast<std::ptrdiff_t>(i));
        }
    }
    const std::size_t at =
        place < 0 ? counted.size() : std::min(static_cast<std::size_t>(place), counted.size());
    const std::ptrdiff_t first = at == 0 ? 0 : counted[at - 1] + 1;
    const std::ptrdiff_t last =
        at == counted.size() ? static_cast<std::ptrdiff_t>(list.size()) : counted[at];
    list.insert(list.begin() + std::clamp(earlier, first, last),
                {to_qstring(entry.identifier()), entry});
    store_list(store_, favourites_key, list);
}

void FavouriteProcesses::remove(const CatalogueEntry& given) {
    const CatalogueEntry entry = listed_entry(given);
    if (!entry) {
        return;
    }
    std::vector<Stored> list = stored(store_, favourites_key);
    std::erase_if(list, [&](const Stored& one) { return one.entry == entry; });
    store_list(store_, favourites_key, list);
}

HiddenProcesses::HiddenProcesses(QSettings& store) : store_(store) {}

std::vector<CatalogueEntry> HiddenProcesses::entries() const {
    return stored_entries(store_, hidden_key);
}

bool HiddenProcesses::contains(const CatalogueEntry& entry) const {
    const std::vector<CatalogueEntry> list = entries();
    return std::find(list.begin(), list.end(), listed_entry(entry)) != list.end();
}

void HiddenProcesses::set_hidden(const CatalogueEntry& given, bool hidden) {
    const CatalogueEntry entry = listed_entry(given);
    if (!entry || contains(entry) == hidden) {
        return;
    }
    // The identifiers as stored, also those unknown now.
    QStringList identifiers = store_.value(hidden_key).toStringList();
    if (hidden) {
        identifiers << to_qstring(entry.identifier());
    } else {
        identifiers.removeIf(
            [&](const QString& identifier) { return stored_entry(identifier) == entry; });
    }
    if (identifiers.isEmpty()) {
        store_.remove(hidden_key);
    } else {
        store_.setValue(hidden_key, identifiers);
    }
}

} // namespace starbench::app
