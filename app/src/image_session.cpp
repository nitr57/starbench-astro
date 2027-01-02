// SPDX-License-Identifier: GPL-3.0-or-later

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/flux_scale.h>

#include "image_session.h"
#include <starbench/pixel_metadata.h>

#include "colour_calibration_panel.h"
#include "colour_profiles.h"
#include "file_io.h"
#include "file_writes.h"
#include "history_text.h"
#include "log.h"
#include "numbers.h"
#include "object_catalogue_panel.h"
#include "save_losses.h"
#include "saved_samples_text.h"
#include "source_texts.h"

#include <starbench/channels.h>
#include <starbench/gpu.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/result_metadata.h>
#include <starbench/sample_range.h>
#include <starbench/world_coordinates.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QStringList>
#include <QTimer>

#include <algorithm>
#include <any>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::app {

namespace {

using Clock = std::chrono::steady_clock;

/// The label of a process for a message: in the English of the source inside a SourceTexts
/// scope (an MCP call's step), as the program shows it otherwise.
QString message_label(const Process& process) {
    return to_qstring(SourceTexts::active() ? process.source_declaration().label
                                            : process.declaration().label);
}

/// What a process said while a step ran in the background, for the console after the step:
/// what a user should not miss (ExecutionContext::cautions) in texts, which the console shows as
/// warnings, and what the process measured or fitted (ExecutionContext::messages) in reports,
/// which it shows as plain lines. Processes may report from any thread.
struct StepNotes {
    std::mutex mutex;
    std::vector<std::string> texts;
    std::vector<std::string> reports;

    static auto collect(const std::shared_ptr<StepNotes>& notes,
                        std::vector<std::string> StepNotes::*lines) {
        return [notes, lines](std::string_view message) {
            const std::lock_guard lock(notes->mutex);
            ((*notes).*lines).emplace_back(message);
        };
    }

    /// Takes the cautions of a context: each text once, whichever thread reports it.
    [[nodiscard]] static std::function<void(std::string_view)>
    collector(const std::shared_ptr<StepNotes>& notes) {
        return [notes](std::string_view message) {
            const std::lock_guard lock(notes->mutex);
            if (std::find(notes->texts.begin(), notes->texts.end(), message) ==
                notes->texts.end()) {
                notes->texts.emplace_back(message);
            }
        };
    }
};

/// A document whose layers were rendered on the render device, as work on a worker thread hands
/// it to the GUI thread.
struct LayerRender {
    RenderedDocument rendered;
    /// Whether the process of an adjustment layer ran, so that the console says where.
    bool processed = false;
    /// Why the work left the device for the CPU (run_on_device); empty if it did not.
    std::optional<std::string> fallback;
    /// Where the processes of the work computed on the device, where it did not leave it.
    ComputedOn computed;
};

/// Sets the message of a step in the language its owner asks for, and in English
/// (StepResult::english_message): message words it in the language of the thread's texts.
void set_messages(StepResult& result, bool owner_english, const std::function<QString()>& message) {
    {
        const SourceTexts scope(owner_english);
        result.message = message();
    }
    if (owner_english) {
        result.english_message = result.message;
    } else {
        const SourceTexts english;
        result.english_message = message();
    }
}

/// Adds what the integer samples of a file limited (saved_samples_message) to the message of the
/// step that wrote it, in the owner's language and in English, and gives it as the step's
/// findings (SampleRangeFindings::Kind::stored, with the engine's caution in English). Returns
/// the sentence in the owner's language; empty where nothing was limited.
QString add_limited(StepResult& result, bool owner_english, const QString& file_path,
                    std::string_view sample_format, const SampleRangeCount& limited) {
    if (limited.empty()) {
        return {};
    }
    QString caution;
    {
        const SourceTexts scope(owner_english);
        caution = saved_samples_message(limited);
    }
    result.message += QLatin1Char(' ') + caution;
    {
        const SourceTexts english;
        result.english_message += QLatin1Char(' ') + saved_samples_message(limited);
    }
    SampleRangeFindings findings;
    findings.kind = SampleRangeFindings::Kind::stored;
    findings.file = QFileInfo(file_path).fileName().toStdString();
    findings.sample_format = std::string(sample_format);
    findings.count = limited;
    findings.warnings.push_back(
        stored_range_caution(findings.file, findings.sample_format, limited));
    result.findings = std::make_shared<const SampleRangeFindings>(std::move(findings));
    return caution;
}

/// Adds that the exported file's colours are wrong because the image has another profile than
/// sRGB (export_profile_text) to the message of the step, in the owner's language and in English,
/// and gives it as a note (StepResult::notes). Returns it in the owner's language, for the log.
QString add_profile_note(StepResult& result, bool owner_english, const ColourProfile& profile) {
    QString note;
    {
        const SourceTexts scope(owner_english);
        note = export_profile_text(profile);
    }
    result.message += QLatin1Char(' ') + note;
    result.notes << note;
    const SourceTexts english;
    result.english_message += QLatin1Char(' ') + export_profile_text(profile);
    return note;
}

/// Gives the step that saved an image what the format lost and what the replaced file held besides
/// (StepResult::notes), and adds it to the message in the owner's language and in English, the
/// losses of the format only with tell_losses. Returns what was added in the owner's language, as
/// lines for the log: the losses of the format in one, what the file held in another.
QStringList add_notes(StepResult& result, bool owner_english, FileFormat format,
                      const std::vector<FormatLoss>& losses, const std::vector<LeftOut>& replaced,
                      bool tell_losses) {
    const auto texts = [&] {
        return std::pair(format_loss_texts(format, losses), replaced_contents_text(replaced));
    };
    const auto lines = [tell_losses](const std::pair<QStringList, QString>& notes) {
        QStringList told;
        if (tell_losses && !notes.first.isEmpty()) {
            told << notes.first.join(QLatin1Char(' '));
        }
        if (!notes.second.isEmpty()) {
            told << notes.second;
        }
        return told;
    };
    QStringList added;
    {
        const SourceTexts scope(owner_english);
        const auto notes = texts();
        result.notes = notes.first;
        if (!notes.second.isEmpty()) {
            result.notes << notes.second;
        }
        added = lines(notes);
    }
    const SourceTexts english;
    const QStringList added_english = lines(texts());
    for (const QString& line : added) {
        result.message += QLatin1Char(' ') + line;
    }
    for (const QString& line : added_english) {
        result.english_message += QLatin1Char(' ') + line;
    }
    return added;
}

/// Share of the progress of a step taken by the process; rendering and the statistics of the
/// result take the rest.
constexpr double process_share = 0.9;

/// Share of the progress of a render taken by the document's render; the statistics take the
/// rest.
constexpr double render_share = 0.5;

/// The history storage of the small documents of the quick pass: they keep nothing of their
/// histories, since they are dropped or copied before every step.
HistoryStorage quick_history_storage() {
    HistorySettings settings;
    settings.memory_budget = 0;
    return HistoryStorage(settings);
}

/// "black_point=0, midtone=0.01, white_point=1": the parameters as the command line takes them.
QString parameters_text(const ParameterSet& parameters) {
    QStringList items;
    for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
        items << QString::fromStdString(parameter.identifier) + QLatin1Char('=') +
                     QString::fromStdString(parameters.to_text(parameter.identifier));
    }
    return items.join(QStringLiteral(", "));
}

QString seconds_text(double seconds) { return QString::number(seconds, 'f', 2); }

ImageSize size_of(const Document& document) {
    return ImageSize{document.width(), document.height(), document.channels()};
}

double seconds_since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::ImageSession)
};

LayerLook look_of(const Layer& layer) {
    return LayerLook{.visible = layer.visible(), .mask_enabled = layer.mask_enabled()};
}

/// Whether each layer of the document is visible and has its mask on, by its identifier.
std::map<LayerId, LayerLook> visibility_of(const Document& document) {
    std::map<LayerId, LayerLook> visibility;
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        const Layer& layer = document.layer_at(position);
        visibility.emplace(layer.id(), look_of(layer));
    }
    return visibility;
}

/// Whether a layer that both documents hold is shown in one and hidden in the other, or has its
/// mask on in one and off in the other.
bool visibility_differs(const Document& a, const Document& b) {
    for (std::size_t position = 0; position < a.layer_count(); ++position) {
        const Layer& layer = a.layer_at(position);
        if (b.contains(layer.id()) && look_of(b.layer(layer.id())) != look_of(layer)) {
            return true;
        }
    }
    return false;
}

/// Whether a render of the layers on the device with the accuracy asks for the fast variants that
/// may be kept (ImageSession::requested_fast_). Which device does not matter: the render cache
/// names no device for a composite of a fast variant, so one computed on one device serves a
/// render on another, as the variant's tolerance holds on each.
bool asks_fast_variants(std::optional<std::size_t> gpu_index, GpuAccuracy accuracy) {
    return gpu_index && accuracy == GpuAccuracy::fast;
}

} // namespace

bool suits_adjustment_layer(const ProcessDeclaration& declaration) {
    return declaration.keeps_size && declaration.repeatable && !declaration.makes_selection &&
           !declaration.uses_catalogue &&
           (!declaration.uses_images || declaration.layer_without_images) &&
           declaration.external_tool.empty() && !declaration.header_only &&
           !declaration.every_layer && !declaration.defaults_incomplete;
}

std::optional<QString> target_name(const Document& document) {
    try {
        const Target target = document.target();
        const QString layer = to_qstring(document.layer(target.layer).name());
        return target.part == TargetPart::mask ? Texts::tr("%1 › mask").arg(layer) : layer;
    } catch (const DocumentError&) {
        return std::nullopt;
    }
}

QString no_target_reason(const Document& document) {
    if (target_name(document)) {
        return {};
    }
    const Layer& active = document.layer(document.active_layer());
    if (active.kind() == LayerKind::group) {
        return Texts::tr("The active layer %1 is a group with no pixel layer in it or below it "
                         "to act on. Choose a pixel layer in the layers panel.")
            .arg(to_qstring(active.name()));
    }
    return Texts::tr("The active layer %1 is an adjustment layer with no pixel layer below it "
                     "to act on. Choose a pixel layer in the layers panel.")
        .arg(to_qstring(active.name()));
}

QString all_layers_problem(const Document& document, const Process& process) {
    const QString label = message_label(process);
    switch (all_layers_exclusion(process.declaration())) {
    case AllLayersExclusion::makes_selection:
        return Texts::tr("%1 makes a selection from what the image shows, not a change of its "
                         "layers, so it does not act on all layers.")
            .arg(label);
    case AllLayersExclusion::header_only:
        return Texts::tr("%1 changes only the header, which the image has once, so it does not "
                         "act on layers.")
            .arg(label);
    case AllLayersExclusion::changes_size:
        return Texts::tr("%1 changes the size, so it acts on every layer, every mask and the "
                         "selection already.")
            .arg(label);
    case AllLayersExclusion::none:
        break;
    }
    if (document.mask_selected() && process.declaration().every_layer) {
        return Texts::tr("%1 acts on the pixels of every layer, never on a mask, and Edit Mask is "
                         "selected for %2. Click the layer’s pixel thumbnail first.")
            .arg(label, to_qstring(document.layer(document.active_layer()).name()));
    }
    if (document.mask_selected()) {
        return Texts::tr("Edit Mask is selected for %1. To process all layers, click the "
                         "layer’s pixel thumbnail first.")
            .arg(to_qstring(document.layer(document.active_layer()).name()));
    }
    return {};
}

QString all_layers_text(const Document& document, bool lower_case) {
    const auto count = static_cast<int>(document.pixel_layers().size());
    // The choice is offered for more than one layer; a sentence of one layer names it so.
    if (lower_case) {
        return count == 1 ? Texts::tr("all layers (1)") : Texts::tr("all %1 layers").arg(count);
    }
    return Texts::tr("All layers (%1)").arg(count);
}

std::optional<LayerId> hidden_group_of(const Document& document, LayerId layer) {
    for (LayerId group = document.layer(layer).parent(); group != LayerId{};) {
        const Layer& entry = document.layer(group);
        if (!entry.visible()) {
            return group;
        }
        group = entry.parent();
    }
    return std::nullopt;
}

std::size_t group_depth(const Document& document, LayerId layer) {
    std::size_t depth = 0;
    for (LayerId group = document.layer(layer).parent(); group != LayerId{};
         group = document.layer(group).parent()) {
        ++depth;
    }
    return depth;
}

bool removes_every_pixel_layer(const Document& document, const std::vector<LayerId>& layers) {
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        const Layer* entry = &document.layer_at(i);
        if (entry->kind() != LayerKind::pixel) {
            continue;
        }
        bool removed = std::ranges::find(layers, entry->id()) != layers.end();
        while (!removed && entry->parent() != LayerId{}) {
            entry = &document.layer(entry->parent());
            removed = std::ranges::find(layers, entry->id()) != layers.end();
        }
        if (!removed) {
            return false;
        }
    }
    return true;
}

std::size_t index_in_group(const Document& document, LayerId layer) {
    const std::vector<LayerId> siblings = document.children(document.layer(layer).parent());
    return static_cast<std::size_t>(std::find(siblings.begin(), siblings.end(), layer) -
                                    siblings.begin());
}

namespace {

/// The position of the bottom of the layer's block: the lowest layer in it for a group, the
/// layer's own position otherwise.
std::size_t block_bottom(const Document& document, LayerId layer) {
    std::size_t bottom = document.position_of(layer);
    if (document.layer(layer).kind() == LayerKind::group) {
        for (const LayerId child : document.children(layer)) {
            bottom = std::min(bottom, block_bottom(document, child));
        }
    }
    return bottom;
}

/// Why a stroke cannot go onto a layer in a hidden group, for the user; empty if it can.
QString hidden_group_problem(const Document& document, LayerId layer) {
    if (const auto group = hidden_group_of(document, layer)) {
        return Texts::tr("The layer '%1' is in the hidden group '%2'; show the group to paint "
                         "on it.")
            .arg(to_qstring(document.layer(layer).name()),
                 to_qstring(document.layer(*group).name()));
    }
    return {};
}

} // namespace

Target paint_target(const Document& document) {
    return Target{document.active_layer(),
                  document.mask_selected() ? TargetPart::mask : TargetPart::pixels};
}

QString paint_problem(const Document& document, bool erase) {
    const Target target = paint_target(document);
    const Layer& layer = document.layer(target.layer);
    const QString name = to_qstring(layer.name());
    if (!layer.visible()) {
        return erase ? Texts::tr("The layer '%1' is hidden; show it to erase on it.").arg(name)
                     : Texts::tr("The layer '%1' is hidden; show it to paint on it.").arg(name);
    }
    if (QString problem = hidden_group_problem(document, target.layer); !problem.isEmpty()) {
        return problem;
    }
    if (target.part == TargetPart::mask) {
        return {};
    }
    if (!erase && layer.kind() == LayerKind::adjustment) {
        return Texts::tr("The layer '%1' is an adjustment layer and has no pixels to paint on; "
                         "choose its mask to paint on it.")
            .arg(name);
    }
    if (!erase && layer.kind() == LayerKind::group) {
        return Texts::tr("'%1' is a group and has no pixels to paint on; choose a layer in it, "
                         "or the group's mask to paint on that.")
            .arg(name);
    }
    if (erase && block_bottom(document, target.layer) == 0) {
        return layer.kind() == LayerKind::group
                   ? Texts::tr("The group '%1' starts at the bottom of the stack: with no "
                               "transparency in the image, erasing it would show black. Paint "
                               "on its mask instead.")
                         .arg(name)
                   : Texts::tr("The layer '%1' is the bottom layer: with no transparency in "
                               "the image, erasing it would show black. Paint on its mask, or "
                               "over it with the brush.")
                         .arg(name);
    }
    if (erase && layer.mask() && !layer.mask_enabled()) {
        return Texts::tr("The mask of '%1' is switched off, so erasing, which hides the layer "
                         "through its mask, would hide nothing; switch the mask on to erase.")
            .arg(name);
    }
    return {};
}

QString clone_problem(const Document& document, CloneMode mode) {
    const Target target = paint_target(document);
    const Layer& layer = document.layer(target.layer);
    const QString name = to_qstring(layer.name());
    if (!layer.visible()) {
        return Texts::tr("The layer '%1' is hidden; show it to paint on it.").arg(name);
    }
    if (QString problem = hidden_group_problem(document, target.layer); !problem.isEmpty()) {
        return problem;
    }
    if (target.part == TargetPart::mask) {
        if (mode != CloneMode::copy) {
            return Texts::tr("Choose the pixels of layer '%1' to use the healing brush.").arg(name);
        }
        return Texts::tr("The clone stamp paints pixels, not masks; choose the layer '%1' "
                         "rather than its mask.")
            .arg(name);
    }
    if (layer.kind() == LayerKind::adjustment) {
        return Texts::tr("The layer '%1' is an adjustment layer and has no pixels to paint on; "
                         "choose a pixel layer.")
            .arg(name);
    }
    if (layer.kind() == LayerKind::group) {
        return Texts::tr("'%1' is a group and has no pixels to paint on; choose a pixel layer "
                         "in it.")
            .arg(name);
    }
    return {};
}

QString new_layer_name(const Document& document, const QString& base) {
    QStringList names;
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        names << to_qstring(document.layer_at(position).name());
    }
    if (!names.contains(base)) {
        return base;
    }
    for (int number = 2;; ++number) {
        const QString candidate = base + QLatin1Char(' ') + QString::number(number);
        if (!names.contains(candidate)) {
            return candidate;
        }
    }
}

bool saving_flattens(const Document& document) {
    if (document.layer_count() != 1) {
        return true;
    }
    const Layer& layer = document.layer_at(0);
    return layer.mask() != nullptr || layer.opacity() < 1.0 || !layer.visible() ||
           layer.blend_mode() != BlendMode::normal;
}

QString blend_mode_text(BlendMode mode) {
    switch (mode) {
    case BlendMode::normal:
        return QCoreApplication::translate("starbench::app::BlendModes", "Normal");
    case BlendMode::multiply:
        return QCoreApplication::translate("starbench::app::BlendModes", "Multiply");
    case BlendMode::screen:
        return QCoreApplication::translate("starbench::app::BlendModes", "Screen");
    case BlendMode::overlay:
        return QCoreApplication::translate("starbench::app::BlendModes", "Overlay");
    case BlendMode::soft_light:
        return QCoreApplication::translate("starbench::app::BlendModes", "Soft light");
    case BlendMode::hard_light:
        return QCoreApplication::translate("starbench::app::BlendModes", "Hard light");
    case BlendMode::darken:
        return QCoreApplication::translate("starbench::app::BlendModes", "Darken");
    case BlendMode::lighten:
        return QCoreApplication::translate("starbench::app::BlendModes", "Lighten");
    case BlendMode::add:
        return QCoreApplication::translate("starbench::app::BlendModes", "Add");
    case BlendMode::subtract:
        return QCoreApplication::translate("starbench::app::BlendModes", "Subtract");
    case BlendMode::divide:
        return QCoreApplication::translate("starbench::app::BlendModes", "Divide");
    case BlendMode::difference:
        return QCoreApplication::translate("starbench::app::BlendModes", "Difference");
    case BlendMode::colour:
        return QCoreApplication::translate("starbench::app::BlendModes", "Colour");
    case BlendMode::luminosity:
        return QCoreApplication::translate("starbench::app::BlendModes", "Luminosity");
    case BlendMode::colour_dodge:
        return QCoreApplication::translate("starbench::app::BlendModes", "Colour dodge");
    case BlendMode::colour_burn:
        return QCoreApplication::translate("starbench::app::BlendModes", "Colour burn");
    case BlendMode::linear_burn:
        return QCoreApplication::translate("starbench::app::BlendModes", "Linear burn");
    case BlendMode::linear_light:
        return QCoreApplication::translate("starbench::app::BlendModes", "Linear light");
    case BlendMode::vivid_light:
        return QCoreApplication::translate("starbench::app::BlendModes", "Vivid light");
    case BlendMode::pin_light:
        return QCoreApplication::translate("starbench::app::BlendModes", "Pin light");
    case BlendMode::exclusion:
        return QCoreApplication::translate("starbench::app::BlendModes", "Exclusion");
    case BlendMode::hue:
        return QCoreApplication::translate("starbench::app::BlendModes", "Hue");
    case BlendMode::saturation:
        return QCoreApplication::translate("starbench::app::BlendModes", "Saturation");
    }
    return QString();
}

std::optional<double> image_pixel_scale(const ImageMetadata& metadata) {
    const auto usable = [](double scale) {
        return std::isfinite(scale) && scale > 0.0 ? std::optional<double>(scale) : std::nullopt;
    };
    if (const auto solution = read_world_coordinates(metadata).solution) {
        if (const auto scale = usable(solution->pixel_scale())) {
            return scale;
        }
    }
    const std::optional<double> scale = approximate_pointing(metadata).pixel_scale;
    return scale ? usable(*scale) : std::nullopt;
}

bool pixel_scales_differ(double a, double b) {
    return std::max(a, b) > std::min(a, b) * (1.0 + pixel_scale_tolerance);
}

QString layer_from_image_problem(const Document& document, const QString& target,
                                 const Image& image, const ImageMetadata& source_metadata,
                                 const QString& source) {
    if (image.empty()) {
        return ImageSession::tr("%1 has no pixels to take as a layer.").arg(source);
    }
    // The engine can place an image of another size centred, pixel for pixel
    // (Document::add_image_layer), but the program does not offer it: pixels of another size or
    // scale do not lie on the same sky, so such a layer would only mislead.
    if (image.width() != document.width() || image.height() != document.height()) {
        return ImageSession::tr("%1 is %2 × %3 pixels and %4 is %5 × %6; a layer from another "
                                "image needs the same size.")
            .arg(source)
            .arg(image.width())
            .arg(image.height())
            .arg(target)
            .arg(document.width())
            .arg(document.height());
    }
    const std::optional<double> source_scale = image_pixel_scale(source_metadata);
    const std::optional<double> target_scale = image_pixel_scale(document.metadata());
    if (source_scale && target_scale && pixel_scales_differ(*source_scale, *target_scale)) {
        return ImageSession::tr("%1 has %2″ per pixel and %3 has %4″; a layer from another image "
                                "needs the same pixel scale: register the two images to each other "
                                "first.")
            .arg(source, QString::number(*source_scale, 'f', 3), target,
                 QString::number(*target_scale, 'f', 3));
    }
    if (image.channels() == document.channels() || image.channels() == 1 ||
        (document.channels() == 1 && image.channels() == colour_channel_count)) {
        return {};
    }
    if (document.channels() == 1) {
        return ImageSession::tr("%1 has %2 channels and %3 is a grey image: only a colour image "
                                "of three channels has a luminance to take as grey.")
            .arg(source)
            .arg(image.channels())
            .arg(target);
    }
    return ImageSession::tr("%1 has %2 channels and %3 has %4; a layer from another image needs "
                            "the same number of channels, or a single one.")
        .arg(source)
        .arg(image.channels())
        .arg(target)
        .arg(document.channels());
}

QString layer_from_image_conversion(const Document& document, const Image& image) {
    if (document.channels() == 1 && image.channels() == colour_channel_count) {
        return ImageSession::tr("as grey by its luminance");
    }
    return {};
}

QString layer_image_problem(const Document& document, LayerId layer) {
    const Layer& found = document.layer(layer);
    if (found.kind() == LayerKind::adjustment) {
        return ImageSession::tr("The adjustment layer '%1' has no pixels of its own: it changes "
                                "what lies below it. Flatten it into the layer below, or put it "
                                "into a group and make an image of the group.")
            .arg(to_qstring(found.name()));
    }
    if (found.kind() == LayerKind::group && document.children(layer).empty()) {
        return ImageSession::tr("The group '%1' is empty: it has nothing to show.")
            .arg(to_qstring(found.name()));
    }
    return {};
}

Image layer_image(Document& document, LayerId layer, const ExecutionContext& context) {
    const Layer& found = document.layer(layer);
    if (found.kind() == LayerKind::pixel) {
        Image image = *found.pixels();
        image.metadata() = metadata_for_pixels(image, document.metadata());
        return image;
    }
    // A group on its own: every layer outside its block hidden, the groups it is in shown, so
    // that its composite starts from black and holds only what its layers make.
    const std::size_t bottom = block_bottom(document, layer);
    const std::size_t top = document.position_of(layer);
    std::vector<LayerId> around;
    for (LayerId parent = found.parent(); parent != LayerId{};
         parent = document.layer(parent).parent()) {
        around.push_back(parent);
    }
    for (const LayerId id : document.layer_ids()) {
        const std::size_t position = document.position_of(id);
        if (position >= bottom && position <= top) {
            continue;
        }
        document.set_layer_visible(id, std::find(around.begin(), around.end(), id) != around.end());
    }
    const LayerId merged = document.merge_group(layer, context);
    Image image = *document.layer(merged).pixels();
    image.metadata() = metadata_for_pixels(image, document.metadata());
    return image;
}

namespace {

/// What to do about a mask or selection from an image of another size: one made before the
/// target was cropped, rotated or resampled is made again.
QString size_advice(const QString& target, const QString& source) {
    return ImageSession::tr("If %1 was cropped, rotated or resampled after %2 was made from it, "
                            "make %2 again from %1 as it is now.")
        .arg(target, source);
}

} // namespace

QString mask_from_image_problem(const Document& document, const QString& target, const Image& image,
                                const QString& source) {
    if (image.width() != document.width() || image.height() != document.height()) {
        return ImageSession::tr("%1 is %2 × %3 pixels and %4 is %5 × %6; a mask from another "
                                "image needs the same size.")
                   .arg(source)
                   .arg(image.width())
                   .arg(image.height())
                   .arg(target)
                   .arg(document.width())
                   .arg(document.height()) +
               QLatin1Char(' ') + size_advice(target, source);
    }
    return {};
}

QString selection_from_image_problem(const Document& document, const QString& target,
                                     const Image& image, const QString& source) {
    if (image.width() != document.width() || image.height() != document.height()) {
        return ImageSession::tr("%1 is %2 × %3 pixels and %4 is %5 × %6; a selection from "
                                "another image needs the same size.")
                   .arg(source)
                   .arg(image.width())
                   .arg(image.height())
                   .arg(target)
                   .arg(document.width())
                   .arg(document.height()) +
               QLatin1Char(' ') + size_advice(target, source);
    }
    return {};
}

std::shared_ptr<const Image> chosen_mask(const Document& document) {
    try {
        const Target target = document.target();
        return target.part == TargetPart::mask ? document.layer(target.layer).mask() : nullptr;
    } catch (const DocumentError&) {
        // No target: an adjustment layer without a pixel layer below it.
        return nullptr;
    }
}

SelectionView selection_view(const Document& document) {
    const std::optional<Selection>& selection = document.selection();
    if (!selection) {
        return {};
    }
    return SelectionView{selection->image(), selection->inverted(), selection->enabled()};
}

bool render_is_exact(const Document& document) {
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        if (document.layer_at(position).kind() == LayerKind::adjustment) {
            return false;
        }
    }
    return true;
}

Rendition render_document(Document& document, const ExecutionContext& context,
                          std::span<const KnownStatistics> known,
                          std::shared_ptr<const Statistics> of_state) {
    const auto start = Clock::now();
    // What the adjustment layers measured, each with what its input depended on (LayerFindings
    // name the layer); the render calls this on this thread.
    std::vector<LayerFindings> measured;
    ExecutionContext rendering = context.part(0.0, render_share);
    rendering.measurements = [&measured, &context](const std::any& measurement) {
        if (const auto* of_layer = std::any_cast<LayerFindings>(&measurement)) {
            measured.push_back(*of_layer);
        }
        context.report_measurement(measurement);
    };
    GpuUse use;
    if (!rendering.gpu.use) {
        rendering.gpu.use = &use;
    }
    std::shared_ptr<const Image> image = document.render(rendering);
    if (rendering.gpu.use->fast_fallback.load()) {
        // The requested keys need not describe the inputs the layers actually measured.
        measured.clear();
    }
    std::vector<LayerMeasurement> measurements;
    const bool fast = context.gpu.device != nullptr && context.gpu.accuracy == GpuAccuracy::fast;
    for (LayerFindings& found : measured) {
        measurements.push_back(LayerMeasurement{
            found.layer, document.adjustment_input_key(found.layer, fast), std::move(found.found)});
    }
    std::shared_ptr<const Statistics> statistics;
    for (const KnownStatistics& entry : known) {
        if (const auto held = entry.image.lock(); held && held.get() == image.get()) {
            statistics = entry.statistics;
            break;
        }
    }
    if (!statistics && of_state && render_is_exact(document)) {
        // The history restored the images of the state exactly, so the render has the samples
        // of the render that these statistics were measured from.
        statistics = std::move(of_state);
    }
    if (statistics) {
        context.report_progress(1.0);
    } else {
        statistics = std::make_shared<const Statistics>(
            image_statistics(*image, context.part(render_share, 1.0)));
    }
    Rendition rendition{std::move(image),
                        std::move(statistics),
                        seconds_since(start),
                        selection_view(document),
                        document.layer(document.active_layer()).mask(),
                        std::nullopt};
    rendition.measurements = std::move(measurements);
    if (fast) {
        rendition.variant = rendering.gpu.use->fast_fallback.load() ? Rendition::Variant::fallback
                                                                    : Rendition::Variant::fast;
    }
    return rendition;
}

namespace {

/// The end of a step's message that waited for memory of the GPU device, in the language of the
/// scope it is called in.
QString device_memory_wait_text(const QString& seconds) {
    return QLatin1Char(' ') + ImageSession::tr("It waited %1 s for memory of the GPU device, "
                                               "which other runs of this program held.")
                                  .arg(seconds);
}

} // namespace

struct ImageSession::PreparedStep {
    QuickSource source;
    std::shared_ptr<Document> document;
    std::shared_ptr<StepNotes> notes = std::make_shared<StepNotes>();
    std::uint64_t revision = 0;
    QString name;
    std::size_t extra_bytes = 0;

    // Additional images in the new state, apart from the render already being shown.
    // Charge composites conservatively even where the live document shares them.
    std::size_t additional_memory(const Rendition& shown) const {
        std::vector<const Image*> held{shown.image.get(), shown.mask.get(),
                                       shown.selection.weights.get()};
        for (std::size_t i = 0; i < source.document->layer_count(); ++i) {
            const auto& layer = source.document->layer_at(i);
            held.push_back(layer.pixels().get());
            held.push_back(layer.mask().get());
        }
        std::size_t bytes = document->render_cache_memory();
        for (std::size_t i = 0; i < document->layer_count(); ++i) {
            const auto& layer = document->layer_at(i);
            for (const Image* image : {layer.pixels().get(), layer.mask().get()}) {
                if (image && std::find(held.begin(), held.end(), image) == held.end()) {
                    bytes += image->sample_count() * sizeof(float);
                    held.push_back(image);
                }
            }
        }
        return bytes;
    }
};

QString computed_where(const QString& device, ComputedOn computed) {
    if (!computed.processor) {
        return device;
    }
    const QString cpu = ComputeDevices::cpu().name;
    return computed.device ? ImageSession::tr("%1 and %2").arg(device, cpu) : cpu;
}

Rendition apply_to_document(
    Document& document, const Process& process, const ParameterSet& parameters,
    std::optional<std::size_t> gpu_index, GpuDevicePool& devices, const std::atomic<bool>* cancel,
    const std::function<void(double)>& progress, SelectionCombination combination,
    std::span<const KnownStatistics> known, GpuAccuracy accuracy,
    const std::optional<KeptPart>& kept, std::optional<Image>* separate,
    const StarCatalogue* catalogue, std::any* findings,
    const std::function<void(std::string_view)>& messages,
    const std::function<std::shared_ptr<const Image>(std::string_view)>& images, ModelKept model,
    const std::function<void(std::string_view)>& cautions,
    const std::function<std::shared_ptr<const OtherImageHeader>(std::string_view)>& headers,
    GpuAccuracy layers, const std::string& own_name,
    const std::function<void(const std::optional<ExecutionWait>&)>& waiting, bool all_layers) {
    const auto start = Clock::now();
    std::shared_ptr<GpuDevice> gpu;
    if (gpu_index) {
        gpu = devices.device(*gpu_index);
    }
    // Where the step's process computed, apart from the adjustment layers rendered after it.
    GpuUse process_use;
    ExecutionContext context;
    context.cancel = cancel;
    context.progress = progress;
    context.messages = messages;
    context.cautions = cautions;
    context.gpu.device = gpu.get();
    context.gpu.accuracy = accuracy;
    context.gpu.use = gpu ? &process_use : nullptr;
    context.catalogue = catalogue;
    context.images = images;
    context.headers = headers;
    context.target_name = own_name;
    context.waiting = waiting;
    if (findings != nullptr) {
        context.findings = [findings](const std::any& found) { *findings = found; };
    }
    // An image of its own lies where the image does: it gets the document's header (a layer
    // has none), the astrometric solution too.
    const auto header_of = [&document](Image& image) {
        const MetadataSource header{&document.metadata(), {}, document.width(), document.height()};
        image.metadata() =
            result_metadata(std::span(&header, 1), image.width(), image.height()).metadata;
    };
    if (process.declaration().makes_selection) {
        document.select(process, parameters, combination, context.part(0.0, process_share));
    } else if (all_layers) {
        document.apply_to_all_layers(process, parameters, context.part(0.0, process_share));
    } else if (model != ModelKept::none && process.declaration().keeps_size &&
               document.target().part == TargetPart::pixels &&
               process.fitted_model(parameters).has_value() &&
               (model == ModelKept::layer || separate != nullptr)) {
        std::optional<Image> image = document.apply_keeping_model(process, parameters, model,
                                                                  context.part(0.0, process_share));
        if (image) {
            header_of(*image);
            *separate = std::move(*image);
        }
    } else if (kept && process.declaration().keeps_size &&
               document.target().part == TargetPart::pixels) {
        const LayerId layer = document.target().layer;
        // Shared with the document, which never changes an image it holds.
        const std::shared_ptr<const Image> before = document.layer(layer).pixels();
        document.apply(process, parameters, context.part(0.0, process_share));
        ExecutionContext quiet;
        quiet.cancel = cancel;
        Image part = removed_part(*before, *document.layer(layer).pixels(), kept->form, quiet);
        if (separate != nullptr) {
            header_of(part);
            *separate = std::move(part);
        } else {
            const LayerId part_layer = document.add_pixel_layer(std::move(part), kept->layer_name,
                                                                document.position_of(layer) + 1);
            document.set_layer_blend_mode(part_layer, kept->form == RemovedPartForm::added
                                                          ? BlendMode::add
                                                          : BlendMode::screen);
            document.set_active_layer(layer);
        }
    } else {
        document.apply(process, parameters, context.part(0.0, process_share));
    }
    // The adjustment layers render with the session's accuracy whatever the step used, as every
    // render of the session does: the render cache keeps their composites of that variant, and a
    // preview shows what the step will show.
    ExecutionContext rendering = context.part(process_share, 1.0);
    rendering.gpu.accuracy = layers;
    rendering.gpu.use = nullptr;
    // The findings are those of the step's process: the adjustment layers that render after it
    // keep theirs, as at every other render.
    rendering.findings = nullptr;
    std::optional<std::string> fallback;
    Rendition rendition;
    try {
        rendition = render_document(document, rendering, known);
    } catch (const GpuError& error) {
        // A layer that fails on the device, with either accuracy, leaves the layers to the CPU
        // with the reference, as every other render of the session does (run_on_device): the
        // step itself has succeeded. The composites the device completed stay valid.
        if (rendering.gpu.device == nullptr) {
            throw;
        }
        fallback = error.what();
        rendering.gpu = {};
        rendition = render_document(document, rendering, known);
    }
    rendition.layers_fallback = std::move(fallback);
    rendition.process_computed = ComputedOn::of(process_use);
    if (process_use.fast_fallback.load()) {
        rendition.variant = Rendition::Variant::fallback;
    }
    rendition.seconds = seconds_since(start);
    return rendition;
}

std::optional<std::string> run_on_device(std::optional<std::size_t> gpu_index, GpuAccuracy accuracy,
                                         GpuDevicePool& devices, const ExecutionContext& base,
                                         const std::function<void(const ExecutionContext&)>& work) {
    ExecutionContext on_cpu = base;
    on_cpu.gpu = {};
    if (!gpu_index) {
        work(on_cpu);
        return std::nullopt;
    }
    std::string reason;
    try {
        const std::shared_ptr<GpuDevice> device = devices.device(*gpu_index);
        ExecutionContext on_device = on_cpu;
        on_device.gpu.device = device.get();
        on_device.gpu.accuracy = accuracy;
        work(on_device);
        return std::nullopt;
    } catch (const GpuError& error) {
        reason = error.what();
    }
    // The device failed (or could not be opened): the same work on the CPU.
    work(on_cpu);
    return reason;
}

QString render_fallback_text(const QString& image, const QString& device,
                             const std::string& reason) {
    return ImageSession::tr("The layers of %1 failed on the GPU device %2: %3 They were computed "
                            "on the CPU instead.")
        .arg(image, device, QString::fromStdString(reason));
}

RenderedDocument make_rendered_document(Image image) {
    auto document = std::make_shared<Document>(std::move(image));
    Rendition rendition = render_document(*document, {});
    return RenderedDocument{std::move(document), std::move(rendition)};
}

namespace {

// Older projects can still bind a workflow to an identifier absent from the layer stack.
// The engine deliberately treats the workflow JSON as opaque.
void reserve_workflow_layers(Document& document) {
    const auto& workflow = document.archive().workflow;
    if (workflow.empty())
        return;
    const auto saved = QJsonDocument::fromJson(QByteArray::fromStdString(workflow));
    for (const auto& step : saved.object().value(QStringLiteral("steps")).toArray()) {
        const auto id = step.toObject().value(QStringLiteral("layer")).toString().toULongLong();
        if (id && id <= largest_layer_id)
            document.reserve_layer_ids_through(LayerId{static_cast<std::uint64_t>(id)});
    }
}

} // namespace

ImageSession::ImageSession(const QString& file_path, RenderedDocument opened,
                           std::shared_ptr<GpuDevicePool> devices, QThreadPool& pool, Log& log,
                           QObject* parent)
    : QObject(parent), file_path_(file_path),
      name_(name_without_extension(QFileInfo(file_path).fileName())),
      document_(std::move(*opened.document)), image_(std::move(opened.rendition)),
      devices_(std::move(devices)), pool_(pool), log_(log),
      quick_storage_(quick_history_storage()) {
    reserve_workflow_layers(document_);
    saved_visibility_ = visibility_of(document_);
    file_display_function_ = document_.metadata().display_function;
    opened_visibility_ = saved_visibility_;
    remember_statistics(image_);
    keep_measurements(image_);
    exact_timer_.setSingleShot(true);
    connect(&exact_timer_, &QTimer::timeout, this, &ImageSession::start_exact);
    // A new choice in the Device menu while a step or render ran is followed once it has ended,
    // after the handlers of its end.
    connect(this, &ImageSession::busy_changed, this, &ImageSession::follow_render_device,
            Qt::QueuedConnection);
}

ImageSession::ImageSession(const ImageSession& source, const QString& name, bool with_history)
    : QObject(nullptr), name_(name), copied_from_{source.name_, source.name_},
      history_copied_(with_history),
      document_(with_history ? source.document_ : source.document_.copy_of_current_state()),
      image_(source.image_), saved_position_(std::nullopt), devices_(source.devices_),
      pool_(source.pool_), log_(source.log_), catalogue_source_(source.catalogue_source_),
      image_source_(source.image_source_), header_source_(source.header_source_),
      device_source_(source.device_source_), modified_(true),
      quick_storage_(quick_history_storage()) {
    if (with_history) {
        // The same first state, the same renders of the states: the file's display function
        // describes the first state as it does for the source.
        start_origin_ = source.history_copied_ ? source.start_origin_ : source.copied_from_;
        file_display_function_ = source.file_display_function_;
        opened_visibility_ = source.opened_visibility_;
        known_statistics_ = source.known_statistics_;
        state_statistics_ = source.state_statistics_;
        selections_ = source.selections_;
        variant_histories_ = source.variant_histories_;
        if (source.restored_variant_revision_ == source.document_revision_)
            restored_variant_revision_ = document_revision_;
        // The same history: undoing the stretch that switched the display stretch off brings
        // it back in the copy's window too, which takes the look of the source's.
        stretch_position_ = source.stretch_position_;
    } else {
        // A copy of the state the file holds is the same picture; of any other state, the
        // file's display function says nothing.
        if (source.at_opened_state()) {
            file_display_function_ = source.file_display_function_;
        }
        opened_visibility_ = visibility_of(document_);
    }
    requested_fast_ = source.requested_fast_;
    // Keyed by what the inputs depended on, which the copy's layers keep.
    measurements_ = source.measurements_;
    measurement_count_ = source.measurement_count_;
    remember_statistics(image_);
    exact_timer_.setSingleShot(true);
    connect(&exact_timer_, &QTimer::timeout, this, &ImageSession::start_exact);
    connect(this, &ImageSession::busy_changed, this, &ImageSession::follow_render_device,
            Qt::QueuedConnection);
    // The source's render may be of an earlier device choice whose render for the new one has
    // not ended yet: the copy, which hears neither that choice nor the source's end, follows the
    // choice on its own, once its owner has connected to it.
    QTimer::singleShot(0, this, [this] { follow_render_device(); });
}

ComputeChoice ImageSession::render_device() const {
    return device_source_ ? device_source_() : ComputeDevices::cpu();
}

ImageSession* ImageSession::make_copy(const QString& name, bool with_history) const {
    return new ImageSession(*this, name, with_history);
}

ImageSession* ImageSession::make_derived(const QString& name, const ImageOrigin& origin) const {
    ImageSession* derived = make_copy(name);
    derived->copied_from_ = origin;
    return derived;
}

void ImageSession::project_changed() {
    ++document_revision_;
    prepared_.reset();
    saved_position_.reset();
    forget_filed_states();
    update_modified();
    emit history_changed();
}

namespace {

std::string next_snapshot_name(const Document& document) {
    const auto& saved = document.archive().snapshots;
    for (auto number = saved.size() + 1;; ++number) {
        const auto candidate = ImageSession::tr("Snapshot %1").arg(number).toStdString();
        if (std::ranges::none_of(saved, [&](const auto& entry) { return entry.name == candidate; }))
            return candidate;
    }
}

} // namespace

bool ImageSession::adjustment_pending() const {
    bool pending = false;
    emit check_pending_adjustments(pending);
    if (pending)
        log_.warning(tr("Finish editing the adjustment layer before switching images."));
    return pending;
}

void ImageSession::prepare_snapshot(std::size_t index, std::function<void(RenderedDocument)> ready,
                                    bool replace) {
    if (busy() || index >= document_.archive().snapshots.size() ||
        (replace && adjustment_pending()))
        return;
    const auto snapshot = document_.archive().snapshots[index];
    auto complete = [ready = std::move(ready)](const ProjectSnapshot& saved,
                                               std::shared_ptr<const Statistics> statistics) {
        auto doc = std::make_shared<Document>(*saved.document);
        Rendition shown{saved.composite,
                        std::move(statistics),
                        0.0,
                        selection_view(*doc),
                        doc->layer(doc->active_layer()).mask(),
                        std::nullopt};
        ready({doc, std::move(shown)});
    };
    if (snapshot.composite) {
        for (const auto& known : known_statistics_) {
            if (known.image.lock() == snapshot.composite) {
                complete(snapshot, known.statistics);
                return;
            }
        }
    }
    // Read stored pixels and measure them on the worker before changing the current image.
    // It is lost with the image, so closing cancels it like any other step.
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    step_ = Step{this, tr("Snapshot %1").arg(index + 1), cancel, ++step_count_};
    emit busy_changed(true);
    emit step_started(this, step_->text);
    using Prepared = std::pair<ProjectSnapshot, std::shared_ptr<const Statistics>>;
    run_in_background<Prepared>(
        pool_, this,
        [snapshot, cancel](const auto& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            const double split = snapshot.source ? 0.7 : 0.0;
            auto saved = snapshot.loaded(context.part(0.0, split));
            auto statistics = image_statistics(*saved.composite, context.part(split, 1.0));
            return Prepared{std::move(saved),
                            std::make_shared<const Statistics>(std::move(statistics))};
        },
        [this, replace, complete = std::move(complete)](Outcome<Prepared> result) {
            StepResult end;
            if (replace && adjustment_pending()) {
                end.kind = StepResult::Kind::cancelled;
            } else if (auto* measured = std::get_if<Prepared>(&result)) {
                end.kind = StepResult::Kind::moved;
                end.message = step_->text;
                complete(measured->first, std::move(measured->second));
            } else {
                const Failure& failure = std::get<Failure>(result);
                if (failure.kind == Failure::Kind::cancelled) {
                    end.kind = StepResult::Kind::cancelled;
                    end.message = tr("%1 was cancelled. The image is unchanged.").arg(step_->text);
                    log_.info(end.message);
                } else {
                    end.kind = StepResult::Kind::failed;
                    end.message = failure_message(failure);
                    log_.error(end.message);
                }
            }
            step_.reset();
            emit busy_changed(false);
            emit step_finished(this, end);
        });
}

void ImageSession::save_snapshot(const QString& name) {
    if (busy())
        return;
    const auto label = name.trimmed();
    document_.add_snapshot(label.isEmpty() ? next_snapshot_name(document_) : label.toStdString(),
                           image_.image);
    project_changed();
}

void ImageSession::rename_snapshot(std::size_t index, const QString& name) {
    const auto label = name.trimmed().toStdString();
    if (busy() || index >= document_.archive().snapshots.size() ||
        document_.archive().snapshots[index].variant || label.empty() ||
        document_.archive().snapshots[index].name == label)
        return;
    auto archive = document_.archive();
    archive.snapshots[index].name = label;
    document_.set_archive(std::move(archive));
    project_changed();
}

void ImageSession::restore_snapshot(std::size_t index) {
    if (index >= document_.archive().snapshots.size() ||
        document_.archive().snapshots[index].variant)
        return;
    prepare_snapshot(index, [this](RenderedDocument state) { adopt_snapshot(std::move(state)); });
}

void ImageSession::adopt_snapshot(RenderedDocument restored, bool keep_current) {
    // Keep both branches as independent snapshots, without nesting their archives.
    if (keep_current) {
        document_.add_snapshot(next_snapshot_name(document_), image_.image);
        auto archive = restored.document->archive();
        archive.snapshots = document_.archive().snapshots;
        archive.active_variant = document_.archive().active_variant;
        restored.document->set_archive(std::move(archive));
    }
    restored.document->set_render_cache_limit(document_.render_cache_limit());
    restored.document->reserve_layer_ids_through(LayerId{document_.next_layer_id() - 1});
    reserve_workflow_layers(*restored.document);
    clear_preview();
    workflow_owner_.clear();
    saved_position_.reset();
    forget_filed_states();
    file_display_function_.reset();
    opened_visibility_.clear();
    known_statistics_.clear();
    state_statistics_.clear();
    selections_.clear();
    measurements_.clear();
    // Another history: the stretch that switched the display stretch off is not in it.
    stretch_position_.reset();
    adopt(std::move(restored), Adoption::move);
    emit active_layer_changed();
    emit shown_changed();
}

void ImageSession::remove_snapshot(std::size_t index) {
    if (busy() || index >= document_.archive().snapshots.size() ||
        document_.archive().snapshots[index].variant)
        return;
    auto archive = document_.archive();
    archive.snapshots.erase(archive.snapshots.begin() + static_cast<std::ptrdiff_t>(index));
    document_.set_archive(std::move(archive));
    project_changed();
}

void ImageSession::open_snapshot(std::size_t index, std::function<void(ImageSession*)> ready) {
    prepare_snapshot(
        index,
        [this, ready = std::move(ready)](RenderedDocument state) {
            auto* opened = new ImageSession({}, std::move(state), devices_, pool_, log_);
            opened->project_changed();
            ready(opened);
        },
        false);
}

bool ImageSession::recompute_steps(QObject* owner, std::vector<HistoryStep> steps) {
    if (steps.empty())
        return false;
    return change_document(
        owner, tr("Cannot recompute the steps."), tr("recomputing steps from a snapshot"),
        tr("Recomputed the steps from the snapshot."),
        [steps = std::move(steps)](Document& document, const ExecutionContext& context) {
            replay_steps(document, context, steps);
        });
}

void ImageSession::replay_steps(Document& document, const ExecutionContext& context,
                                const std::vector<HistoryStep>& steps) {
    const double count = static_cast<double>(steps.size());
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        const auto part =
            context.part(static_cast<double>(i) / count, static_cast<double>(i + 1) / count);
        if (step.visibility) {
            const auto& look = *step.visibility;
            for (std::size_t n = 0; n < document.layer_count(); ++n) {
                const auto id = document.layer_at(n).id();
                const bool visible = std::ranges::find(look.hidden, id) == look.hidden.end();
                document.set_layer_visible(id, visible);
                if (document.layer(id).mask()) {
                    const bool enabled =
                        std::ranges::find(look.disabled_masks, id) == look.disabled_masks.end();
                    document.set_layer_mask_enabled(id, enabled);
                }
            }
        }
        const ProcessSequence sequence{{step.process.value()}};
        if (step.target)
            document.replay(sequence, *step.target, part);
        else
            document.replay(sequence, part);
        const auto index = document.history_position() - 1;
        document.link_step(index, step.workflow_step);
        document.comment_step(document.archive().steps.size() + index, step.comment);
    }
}

void ImageSession::set_step_comment(std::size_t index, const QString& text) {
    if (busy() || index >= document_.archive().steps.size() + document_.history_position())
        return;
    document_.comment_step(index, text.toStdString());
    project_changed();
}

void ImageSession::set_workflow(std::string json, bool draft) {
    if (busy() || json == document_.archive().workflow)
        return;
    auto archive = document_.archive();
    archive.workflow = std::move(json);
    document_.set_archive(std::move(archive));
    workflow_owner_.clear();
    if (draft) {
        ++document_revision_;
        prepared_.reset();
        saved_position_.reset();
        forget_filed_states();
        update_modified();
    } else {
        project_changed();
    }
}

void ImageSession::guide_step(QObject* owner, std::string process, std::string id,
                              std::optional<Target> target) {
    workflow_owner_ = owner;
    workflow_process_ = std::move(process);
    workflow_id_ = std::move(id);
    workflow_target_ = target;
}

bool ImageSession::has_project_data() const {
    const auto& archive = document_.archive();
    return document_.selection() || !archive.steps.empty() || !archive.workflow.empty() ||
           !archive.snapshots.empty() || document_.history_position() != 0;
}

void ImageSession::set_name(const QString& name, bool chosen) {
    name_chosen_ = chosen;
    if (name != name_) {
        name_ = name;
        emit name_changed();
    }
}

QString ImageSession::file_name() const {
    return file_path_.isEmpty() ? QString() : QFileInfo(file_path_).fileName();
}

bool ImageSession::is_own_file(const QString& path) const {
    const QString own =
        file_path_.isEmpty() ? QString() : QFileInfo(file_path_).canonicalFilePath();
    return !own.isEmpty() && own == QFileInfo(path).canonicalFilePath();
}

QString ImageSession::default_name() const { return name_without_extension(file_name()); }

QString ImageSession::file_text() const {
    return file_path_.isEmpty() ? tr("No file: not saved yet")
                                : QDir::toNativeSeparators(file_path_);
}

void ImageSession::set_file_written(const QString& written) {
    if (file_written_ != written) {
        file_written_ = written;
        emit file_path_changed();
    }
}

void ImageSession::set_file_contents(FileContents contents, std::optional<std::string> identity,
                                     std::optional<std::string> digest) {
    saved_digest_ = std::move(digest);
    saved_identity_ = std::move(identity);
    if (!modified_) {
        note_filed_state(true, document_.history_position(), visibility_of(document_));
    } else if (saved_identity_) {
        // The same content under a new identity.
        for (FiledState& state : filed_states_) {
            if (state.path == file_path_) {
                state.identity = *saved_identity_;
            }
        }
    }
    if (file_contents_ != contents) {
        file_contents_ = contents;
        emit file_path_changed();
    }
}

QString ImageSession::file_contents_text() const {
    if (file_path_.isEmpty()) {
        return {};
    }
    switch (file_contents_) {
    case FileContents::project:
        return tr("Starbench project (XISF with layers)");
    case FileContents::unread_project:
        return tr("Starbench project opened as a flat picture; its layers are not kept if it is "
                  "saved here");
    case FileContents::picture:
        break;
    }
    return format_from_extension(to_path(file_path_)) == FileFormat::xisf ? tr("XISF, flat picture")
                                                                          : QString();
}

QString ImageSession::start_text() const {
    const ImageOrigin& first = history_copied_ ? start_origin_ : copied_from_;
    const QString& origin = SourceTexts::active() ? first.english : first.shown;
    const QString start = origin.isEmpty() ? tr("Opened") : tr("Copy of %1").arg(origin);
    return history_copied_ ? tr("%1 (history of %2)").arg(start, copied_from()) : start;
}

QString ImageSession::start_explanation() const {
    const ImageOrigin& first = history_copied_ ? start_origin_ : copied_from_;
    const QString& origin = SourceTexts::active() ? first.english : first.shown;
    const QString start =
        origin.isEmpty()
            ? tr("The image as it was opened.")
            : tr("The image as it was copied from %1, with its layers and selection.").arg(origin);
    return history_copied_ ? tr("%1 This copy took the history of %2 along: its steps, with undo "
                                "and redo, independent of %2 from then on.")
                                 .arg(start, copied_from())
                           : start;
}

ImageSession::~ImageSession() {
    // Work still running keeps its copy of the document alive and ends quickly; nothing is
    // delivered any more, because the watchers are children of this object.
    if (preview_cancel_) {
        preview_cancel_->store(true);
    }
    if (quick_cancel_) {
        quick_cancel_->store(true);
    }
    if (step_ && step_->cancel) {
        step_->cancel->store(true);
    }
}

namespace {

// Displaying the active layer's mask never changes the target of an edit (chosen_mask).
// A selection takes priority on pixels. A preview of a new selection always wins.
void show_layer_mask(ImageSession::Shown& shown, const Document& document,
                     const Rendition* preview = nullptr) {
    if (shown.selection_preview || (shown.selection.weights && !document.mask_selected()))
        return;
    const auto& layer = document.layer(document.active_layer());
    shown.mask = preview ? preview->mask : layer.mask();
    if (shown.mask) {
        shown.mask_layer = to_qstring(layer.name());
        shown.mask_off = !layer.mask_enabled();
    }
}

} // namespace

const ImageMetadata& ImageSession::shown_sky_grid() const {
    const auto& rendition = preview_owner_ && preview_.image ? preview_ : image_;
    if (rendition.image && !rendition.image->metadata().keywords.empty()) {
        return rendition.image->metadata();
    }
    return rendition.preview_header ? *rendition.preview_header : document_.metadata();
}

ImageSession::Shown ImageSession::shown() const {
    const bool layer = preview_request_ && preview_request_->adjustment.has_value();
    // A stretch previewed on the image itself is shown as it will leave it.
    const bool stretch = preview_request_ && !layer && !document_.mask_selected() &&
                         preview_request_->process->declaration().stretches;
    const bool size =
        preview_request_ && !layer && !preview_request_->process->declaration().keeps_size;
    const bool whole = size || (preview_request_ && !layer &&
                                preview_request_->process->declaration().every_layer);
    if (quick_preview()) {
        // Over the last exact result, or the document's render before the first one.
        const Rendition& under = preview_.image ? preview_ : image_;
        Shown shown{under.image,
                    under.statistics,
                    true,
                    preview_.image != nullptr,
                    false,
                    {},
                    image_.selection,
                    false,
                    layer,
                    true};
        shown.stretch_preview = stretch;
        shown.whole_image_preview = whole;
        shown.size_preview = size;
        show_layer_mask(shown, document_);
        return shown;
    }
    if (preview_owner_ != nullptr && preview_.image) {
        const bool selects =
            preview_request_ && preview_request_->process->declaration().makes_selection;
        Shown shown{
            preview_.image, preview_.statistics, true, true, false, {}, preview_.selection, selects,
            layer};
        shown.stretch_preview = stretch;
        shown.whole_image_preview = whole;
        shown.size_preview = size;
        // A process preview may have cropped or edited the mask. An adjustment preview
        // survives a layer change, so use the currently active layer for its overlay.
        show_layer_mask(shown, document_, layer ? nullptr : &preview_);
        return shown;
    }
    const bool failed = preview_owner_ != nullptr && preview_failed_;
    Shown shown = document_shown();
    shown.preview = preview_owner_ != nullptr;
    shown.preview_failed = failed;
    shown.preview_problem = failed ? preview_problem_ : QString();
    shown.layer_preview = preview_owner_ != nullptr && layer;
    shown.whole_image_preview = preview_owner_ != nullptr && whole;
    shown.size_preview = preview_owner_ != nullptr && size;
    return shown;
}

ImageSession::Shown ImageSession::document_shown() const {
    Shown shown;
    shown.image = image_.image;
    shown.statistics = image_.statistics;
    shown.selection = image_.selection;
    shown.opened_state = at_opened_state();
    show_layer_mask(shown, document_);
    return shown;
}

bool ImageSession::at_opened_state() const {
    return file_display_function_ && document_.history_position() == 0 &&
           visibility_of(document_) == opened_visibility_;
}

// --- Preview ----------------------------------------------------------------------------------

bool ImageSession::preview_busy() const noexcept {
    return preview_owner_ != nullptr &&
           (preview_cancel_ != nullptr || preview_pending_ || (exact_waiting_ && !full_waits_));
}

void ImageSession::take_preview(QObject* owner) {
    if (owner != preview_owner_) {
        // The new owner is announced at once, without a moment of no owner in between, so that
        // the windows see the preview move from one to the other.
        clear_preview(false);
        preview_owner_ = owner;
        preview_owner_destroyed_ =
            connect(owner, &QObject::destroyed, this, [this, owner] { end_preview(owner); });
        emit preview_owner_changed(owner);
        emit shown_changed();
    }
}

void ImageSession::clear_preview_failure(bool notify) {
    if (!preview_failed_) {
        return;
    }
    preview_failed_ = false;
    preview_problem_.clear();
    if (notify && preview_owner_ != nullptr) {
        emit shown_changed();
    }
}

void ImageSession::show_preview(QObject* owner, const Process& process,
                                const ParameterSet& parameters, const PreviewChoice& choice,
                                SelectionCombination combination, bool all_layers) {
    PreviewRequest request{&process, without_other_objects(process, parameters),
                           choice.device.gpu_index, combination, choice.fast_gpu_index,
                           std::nullopt, preview_images(process, parameters),
                           render_device().accuracy, choice.device.name,
                           // As apply does.
                           all_layers || process.declaration().every_layer};
    if (show_kept_preview(owner, request)) {
        return;
    }
    take_preview(owner);
    clear_preview_failure(true);
    prepared_.reset();
    ++preview_generation_;
    preview_findings_.reset();
    preview_request_ = std::move(request);
    request_passes();
}

std::function<std::shared_ptr<const Image>(std::string_view)>
ImageSession::preview_images(const Process& process, const ParameterSet& parameters) const {
    if (process.declaration().settles_images || !image_source_) {
        return {};
    }
    const std::vector<std::string> names = process.images_read(parameters);
    if (names.empty()) {
        return {};
    }
    auto images = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    for (const std::string& image_name : names) {
        if (std::shared_ptr<const Image> read = image_source_(to_qstring(image_name))) {
            images->emplace(image_name, std::move(read));
        }
    }
    return [images](std::string_view image_name) -> std::shared_ptr<const Image> {
        const auto found = images->find(std::string(image_name));
        return found == images->end() ? nullptr : found->second;
    };
}

void ImageSession::show_adjustment_preview(QObject* owner, LayerId layer,
                                           const ParameterSet& parameters,
                                           const PreviewChoice& choice) {
    if (!document_.contains(layer) || document_.layer(layer).kind() != LayerKind::adjustment) {
        refuse_preview(owner, tr("%1 has no such adjustment layer any more.").arg(name()));
        return;
    }
    // The layer is computed as the document renders it after the change: with the fast variant
    // of a process that may keep it where the session's accuracy says so (render_device).
    PreviewRequest request{document_.layer(layer).process(),
                           without_other_objects(*document_.layer(layer).process(), parameters),
                           choice.device.gpu_index,
                           SelectionCombination::replace,
                           std::nullopt,
                           layer,
                           {},
                           render_device().accuracy,
                           choice.device.name,
                           false};
    if (show_kept_preview(owner, request)) {
        return;
    }
    take_preview(owner);
    clear_preview_failure(true);
    prepared_.reset();
    ++preview_generation_;
    preview_findings_.reset();
    preview_request_ = std::move(request);
    request_passes();
}

void ImageSession::refuse_preview(QObject* owner, const QString& reason) {
    if (owner == preview_owner_ && preview_failed_ && preview_problem_ == reason &&
        !preview_request_) {
        return;
    }
    take_preview(owner);
    // Nothing is computed; a running computation stops and its result is not shown.
    prepared_.reset();
    ++preview_generation_;
    preview_request_.reset();
    preview_pending_ = false;
    if (preview_cancel_) {
        preview_cancel_->store(true);
    }
    clear_quick(true);
    preview_ = {};
    preview_findings_.reset();
    preview_failed_ = true;
    preview_problem_ = reason;
    update_preview_busy();
    emit shown_changed();
    emit preview_failed(owner, Failure{Failure::Kind::failed, reason});
}

void ImageSession::end_preview(QObject* owner) {
    if (owner == nullptr || owner != preview_owner_) {
        return;
    }
    clear_preview(true, true);
}

void ImageSession::clear_preview(bool notify, bool keep) {
    if (preview_owner_ == nullptr) {
        return;
    }
    if (keep) {
        keep_preview();
    } else {
        drop_kept_preview();
    }
    prepared_.reset();
    ++preview_generation_;
    preview_pending_ = false;
    preview_request_.reset();
    if (preview_cancel_) {
        preview_cancel_->store(true);
    }
    clear_quick(notify);
    // The reduced copy serves only this preview.
    quick_document_.reset();
    preview_ = {};
    preview_findings_.reset();
    preview_failed_ = false;
    preview_problem_.clear();
    disconnect(preview_owner_destroyed_);
    preview_owner_ = nullptr;
    update_preview_busy();
    if (notify) {
        emit preview_owner_changed(nullptr);
        emit shown_changed();
    }
}

void ImageSession::keep_preview() {
    // Only the exact result of the latest request is the result of the request and of the
    // document as they are: a result of an earlier request, shown while a newer one computes, a
    // quick result and a failure are not.
    if (!preview_request_ || !preview_.image || preview_failed_ ||
        exact_generation_ != preview_generation_ || preview_request_->images ||
        preview_.variant == Rendition::Variant::fallback || preview_.layers_fallback ||
        (asks_fast_variants(preview_request_->gpu_index, preview_request_->layers) &&
         preview_.variant != Rendition::Variant::fast)) {
        return;
    }
    const std::size_t bytes = kept_bytes(preview_) + (prepared_ ? prepared_->extra_bytes : 0);
    // It gives way to the composites: kept only if the limit holds it beside them.
    if (document_.render_cache_memory() + bytes > document_.render_cache_limit()) {
        drop_kept_preview();
        return;
    }
    kept_preview_ = KeptPreview{*preview_request_,
                                prepared_ ? prepared_->source
                                          : QuickSource{std::make_shared<const Document>(
                                                document_.copy_of_current_state())},
                                prepared_,
                                preview_,
                                preview_findings_,
                                bytes};
    // It counts in the render cache's memory: the budget of all images is shared out anew, as
    // when composites are taken (take_preview_composites).
    emit render_cache_grown();
}

bool ImageSession::show_kept_preview(QObject* owner, PreviewRequest& request) {
    if (!kept_preview_) {
        return false;
    }
    if (!same_request(kept_preview_->request, request) || !kept_preview_->source.same(document_)) {
        // Another preview computes on the image: the kept result is no longer worth its memory.
        drop_kept_preview();
        return false;
    }
    KeptPreview kept = std::move(*kept_preview_);
    drop_kept_preview();
    take_preview(owner);
    clear_preview_failure(true);
    ++preview_generation_;
    // Nothing is computed: the result is at hand, so neither pass is needed.
    preview_pending_ = false;
    if (preview_cancel_) {
        preview_cancel_->store(true);
    }
    clear_quick(true);
    preview_request_ = std::move(request);
    prepared_ = std::move(kept.step);
    preview_ = std::move(kept.rendition);
    preview_findings_ = std::move(kept.findings);
    exact_generation_ = preview_generation_;
    update_preview_busy();
    emit shown_changed();
    return true;
}

bool ImageSession::same_request(const PreviewRequest& a, const PreviewRequest& b) {
    return a.process == b.process && a.parameters == b.parameters && a.gpu_index == b.gpu_index &&
           a.combination == b.combination && a.fast_gpu_index == b.fast_gpu_index &&
           a.adjustment == b.adjustment && a.layers == b.layers && a.all_layers == b.all_layers &&
           !a.images && !b.images;
}

std::size_t ImageSession::kept_bytes(const Rendition& rendition) const {
    std::vector<const Image*> counted{image_.image.get(), image_.selection.weights.get(),
                                      image_.mask.get()};
    std::size_t bytes = 0;
    for (const Image* image :
         {rendition.image.get(), rendition.selection.weights.get(), rendition.mask.get()}) {
        if (image != nullptr && std::find(counted.begin(), counted.end(), image) == counted.end()) {
            bytes += image->sample_count() * sizeof(float);
            counted.push_back(image);
        }
    }
    return bytes;
}

void ImageSession::set_render_cache_limit(std::size_t bytes) {
    document_.set_render_cache_limit(bytes);
    if (prepared_ && document_.render_cache_memory() + prepared_->extra_bytes > bytes) {
        prepared_.reset();
    }
    if (kept_preview_ && document_.render_cache_memory() + kept_preview_->bytes > bytes) {
        drop_kept_preview();
    }
}

void ImageSession::restart_preview() {
    if (preview_owner_ == nullptr || !preview_request_) {
        return;
    }
    // A result of the earlier state, shown or still computing, no longer belongs to the image.
    // The result of a process that changes the size stays shown, marked as updating, until the
    // new one is there: the view would otherwise show the full size for a moment and change back.
    if (preview_request_->process->declaration().keeps_size) {
        preview_ = {};
    }
    // Once the layer holds the previewed settings the document already shows the result.
    // A newer change made while storing still needs its own preview.
    if (const auto layer = preview_request_->adjustment;
        layer && document_.contains(*layer) &&
        document_.layer(*layer).parameters() == preview_request_->parameters) {
        clear_preview();
        return;
    }
    prepared_.reset();
    ++preview_generation_;
    clear_preview_failure(false);
    preview_findings_.reset();
    clear_quick(true);
    request_passes();
}

void ImageSession::start_preview(PreviewRequest request) {
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    preview_cancel_ = cancel;
    const std::uint64_t generation = preview_generation_;
    // Why the preview of an adjustment layer left the device, read once the work has ended.
    auto fallback = std::make_shared<std::optional<std::string>>();
    // Whether the render computed an adjustment layer on the device without failing, which ends
    // a failure episode (report_render_fallback).
    auto worked = std::make_shared<bool>(false);
    // What the process found, read once the work has ended (preview_findings).
    auto found = std::make_shared<std::any>();
    const QString device_name = request.device_name;
    // The copy the preview renders; the composites it computes below what the request changes
    // come back to the document once the work has ended (take_preview_composites).
    auto copy = std::make_shared<Document>(document_);
    const auto started = Clock::now();
    const std::string identifier = request.process->declaration().identifier;
    const bool all_layers = request.all_layers;
    const auto& declaration = request.process->declaration();
    std::shared_ptr<PreparedStep> prepared;
    if (!request.adjustment && !request.fast_gpu_index && !request.images &&
        declaration.repeatable && !declaration.settle_files && !declaration.uses_catalogue &&
        !declaration.uses_images && declaration.external_tool.empty() &&
        !(asks_fast_variants(request.gpu_index, request.layers) &&
          document_.depends_on_accuracy())) {
        prepared = std::make_shared<PreparedStep>();
        auto source = std::make_shared<Document>(document_.copy_of_current_state());
        source->drop_render_cache();
        prepared->source = QuickSource{std::move(source)};
        prepared->revision = document_revision_;
        prepared->name = name_;
        prepared->document = copy;
    }
    run_in_background<Rendition>(
        pool_, this,
        [document = copy, request = std::move(request), devices = devices_, cancel,
         known = known_statistics_, fallback, worked, found,
         prepared](const std::function<void(double)>& /*progress*/) {
            const auto on_device = [&worked](const Rendition& rendition, const Document& rendered,
                                             std::optional<std::size_t> gpu_index) {
                *worked = gpu_index && !rendition.layers_fallback &&
                          rendered.last_render_statistics().device_layers > 0;
            };
            if (request.adjustment) {
                // The layer's parameters change on the copy; the render computes only the layer
                // and what lies above it, since the composite below it is in the render cache.
                // It renders as a change of the parameters does (change_document): on the
                // device with the session's accuracy, and on the CPU if the device fails.
                ExecutionContext base;
                base.cancel = cancel.get();
                const auto start = Clock::now();
                document->set_adjustment_parameters(*request.adjustment, request.parameters);
                Rendition rendition;
                *fallback = run_on_device(request.gpu_index, request.layers, *devices, base,
                                          [&](const ExecutionContext& context) {
                                              rendition =
                                                  render_document(*document, context, known);
                                          });
                rendition.seconds = seconds_since(start);
                on_device(rendition, *document, *fallback ? std::nullopt : request.gpu_index);
                return rendition;
            }
            if (request.fast_gpu_index) {
                // On a copy: the fast variant may fail with a GpuError on a device that cannot
                // run it (or cannot be opened); the preview is then computed as the step.
                Document fast = *document;
                try {
                    Rendition rendition = apply_to_document(
                        fast, *request.process, request.parameters, request.fast_gpu_index,
                        *devices, cancel.get(), {}, request.combination, known, GpuAccuracy::fast,
                        std::nullopt, nullptr, nullptr, found.get(), {}, request.images,
                        ModelKept::none, {}, {}, request.layers, {}, {}, request.all_layers);
                    on_device(rendition, fast, request.fast_gpu_index);
                    // Its composites come back to the document as those of the copy would.
                    *document = std::move(fast);
                    return rendition;
                } catch (const GpuError&) {
                }
            }
            std::function<void(std::string_view)> reports;
            std::function<void(std::string_view)> warnings;
            if (prepared) {
                reports = StepNotes::collect(prepared->notes, &StepNotes::reports);
                warnings = StepNotes::collect(prepared->notes, &StepNotes::texts);
            }
            Rendition rendition = apply_to_document(
                *document, *request.process, request.parameters, request.gpu_index, *devices,
                cancel.get(), {}, request.combination, known, GpuAccuracy::reference, std::nullopt,
                nullptr, nullptr, found.get(), reports, request.images, ModelKept::none, warnings,
                {}, request.layers, prepared ? prepared->name.toStdString() : std::string{}, {},
                request.all_layers);
            if (request.fast_gpu_index) {
                // The fast variant failed: the same request tries it again (keep_preview).
                rendition.variant = Rendition::Variant::fallback;
            }
            on_device(rendition, *document, request.gpu_index);
            return rendition;
        },
        [this, generation, fallback, worked, found, device_name, copy, started, identifier,
         all_layers, prepared, cancel](Outcome<Rendition> outcome) {
            if (const auto* failure = std::get_if<Failure>(&outcome);
                failure != nullptr && failure->kind == Failure::Kind::cancelled) {
                exact_cancelled(identifier, all_layers, seconds_since(started));
            }
            if (auto* result = std::get_if<Rendition>(&outcome);
                result && copy->metadata() != document_.metadata()) {
                result->preview_header = std::make_shared<const ImageMetadata>(copy->metadata());
            }
            take_preview_composites(*copy);
            report_render_fallback(device_name, *fallback);
            if (const auto* rendition = std::get_if<Rendition>(&outcome)) {
                report_render_fallback(device_name, rendition->layers_fallback, *worked);
            }
            if (const auto* result = std::get_if<Rendition>(&outcome);
                result && prepared && generation == preview_generation_ &&
                prepared->revision == document_revision_ && !result->layers_fallback &&
                result->variant != Rendition::Variant::fallback && !cancel->load() &&
                !(result->process_computed.processor && preview_request_ &&
                  preview_request_->process->computes_on_gpu(preview_request_->parameters))) {
                prepared->extra_bytes = prepared->additional_memory(*result);
                if (document_.render_cache_memory() + prepared->extra_bytes >
                    document_.render_cache_limit()) {
                    // The step needs the changed layers, but can give up its render cache.
                    prepared->document->drop_render_cache();
                    prepared->extra_bytes = prepared->additional_memory(*result);
                }
                if (document_.render_cache_memory() + prepared->extra_bytes <=
                    document_.render_cache_limit()) {
                    prepared_ = prepared;
                    if (prepared->extra_bytes != 0) {
                        emit render_cache_grown();
                    }
                }
            }
            preview_done(generation, std::move(outcome), std::move(*found));
        });
}

void ImageSession::exact_cancelled(const std::string& process, bool all_layers, double seconds) {
    // Only a time already known grows: a stopped pass says nothing of a quick one, and without a
    // time kept the quick pass gives the estimate (full_preview_costly).
    if (exact_time_ &&
        exact_time_->of(process, document_.width(), document_.height(), all_layers) &&
        seconds > exact_time_->seconds) {
        exact_time_->seconds = seconds;
    }
}

void ImageSession::take_preview_composites(const Document& rendered) {
    const std::size_t before = document_.render_cache_memory();
    document_.take_composites(rendered);
    if (kept_preview_ &&
        document_.render_cache_memory() + kept_preview_->bytes > document_.render_cache_limit()) {
        // The composites come first: the kept result gives way to them.
        drop_kept_preview();
    }
    if (document_.render_cache_memory() > before) {
        emit render_cache_grown();
    }
}

void ImageSession::preview_done(std::uint64_t generation, Outcome<Rendition> outcome,
                                std::any findings) {
    preview_cancel_.reset();
    const bool latest = generation == preview_generation_;
    if (const auto* rendition = std::get_if<Rendition>(&outcome);
        rendition != nullptr && preview_request_) {
        // What the next exact pass of the process on this image may be expected to take, on
        // all layers or on one.
        exact_time_ =
            ExactTime{request_process()->declaration().identifier, document_.width(),
                      document_.height(), rendition->seconds, preview_request_->all_layers};
    }
    if (preview_pending_) {
        preview_pending_ = false;
        if (preview_request_) {
            start_preview(*preview_request_);
        }
    }
    if (latest && preview_owner_ != nullptr) {
        // A step can cancel the exact pass to store these same settings. Keep the quick
        // picture until there is a replacement, including while that step is rendering.
        if (auto* result = std::get_if<Rendition>(&outcome)) {
            preview_ = std::move(*result);
            preview_findings_ = std::move(findings);
            exact_generation_ = generation;
            clear_quick(true);
            preview_failed_ = false;
            preview_problem_.clear();
            emit shown_changed();
        } else {
            const Failure& failure = std::get<Failure>(outcome);
            if (failure.kind != Failure::Kind::cancelled) {
                clear_quick(true);
                preview_ = {};
                preview_findings_.reset();
                preview_failed_ = true;
                preview_problem_ = failure.message;
                emit shown_changed();
                emit preview_failed(preview_owner_, failure);
            }
        }
    }
    update_preview_busy();
}

// --- Quick pass --------------------------------------------------------------------------------

void ImageSession::request_passes() {
    if (step_ && step_->paused_preview) {
        // The step that paused the preview starts it again once it has ended, with the latest
        // request (end_failed_step, or the new state of the image); nothing starts before.
        update_preview_busy();
        return;
    }
    const std::optional<QuickPlan> plan = quick_plan();
    quick_pass_ = plan.has_value();
    set_full_waits(false);
    if (quick_pass_) {
        quick_scaled_ = plan->kind == ReducedPreview::scaled;
        quick_largest_ = plan->largest_reduction;
        quick_approximate_ = plan->approximate;
        if (plan->measured != quick_measured_choice_ ||
            (!plan->measured.empty() && !quick_measured_)) {
            // Another choice of kept measurements: made once, so that the reduced copy computed
            // with them is kept while they stay.
            quick_measured_choice_ = plan->measured;
            quick_measured_.reset();
            if (!plan->measured.empty()) {
                auto measured = std::make_shared<LayerMeasurements>();
                for (const auto& [layer, serial] : plan->measured) {
                    for (const KeptMeasurement& kept : measurements_.at(layer)) {
                        if (kept.serial == serial) {
                            measured->layers.emplace(layer, kept.measurement);
                        }
                    }
                }
                quick_measured_ = std::move(measured);
            }
        }
        // The running exact computation is of an earlier request; it stops, and the exact pass
        // of this one starts once the parameters have rested.
        if (preview_cancel_) {
            preview_cancel_->store(true);
        }
        preview_pending_ = false;
        exact_waiting_ = true;
        exact_timer_.start(exact_delay_);
        request_quick();
    } else {
        clear_quick(true);
        if (preview_cancel_) {
            // Latest wins: the running computation stops, and only this request waits for it.
            preview_cancel_->store(true);
            preview_pending_ = true;
        } else {
            start_preview(*preview_request_);
        }
    }
    update_preview_busy();
}

void ImageSession::start_exact() {
    if (!exact_waiting_ || exact_held_ || exact_timer_.isActive() || !preview_request_ ||
        preview_owner_ == nullptr || full_waits_) {
        return;
    }
    if (QGuiApplication::mouseButtons() != Qt::NoButton) {
        // A slider or a curve point is held: the exact pass would only take the time of the quick
        // passes that follow it. It is asked for again once the button is up.
        exact_timer_.start(exact_delay_);
        return;
    }
    const std::optional<bool> costly = full_preview_costly();
    if (!costly) {
        // Decided once the quick result of the request is there (quick_done).
        return;
    }
    if (*costly) {
        // The quick result stays shown until the exact pass is asked for.
        set_full_waits(true);
        update_preview_busy();
        return;
    }
    begin_exact();
}

void ImageSession::begin_exact() {
    exact_waiting_ = false;
    exact_timer_.stop();
    if (step_ && step_->paused_preview) {
        // Asked for while a step has paused the preview: it computes once the step has ended
        // (request_passes).
        update_preview_busy();
        return;
    }
    if (preview_cancel_) {
        preview_cancel_->store(true);
        preview_pending_ = true;
    } else {
        start_preview(*preview_request_);
    }
    update_preview_busy();
}

void ImageSession::set_exact_preview_delay(std::chrono::milliseconds delay) {
    exact_delay_ = delay;
}

void ImageSession::hold_exact_preview(bool hold) {
    exact_held_ = hold;
    if (!hold) {
        start_exact();
    }
}

void ImageSession::set_preview_resolution(PreviewResolution resolution) {
    if (resolution == preview_resolution_) {
        return;
    }
    preview_resolution_ = resolution;
    quick_document_.reset();
    if (preview_owner_ != nullptr && preview_request_ && !preview_failed_) {
        prepared_.reset();
        ++preview_generation_;
        preview_findings_.reset();
        request_passes();
    }
}

const std::any& ImageSession::preview_findings() const noexcept {
    // Every new request clears them; a result of an earlier generation is never handed out.
    static const std::any none;
    return exact_generation_ == preview_generation_ ? preview_findings_ : none;
}

bool ImageSession::full_preview_on_request() const noexcept {
    return preview_owner_ != nullptr && quick_pass_ && full_waits_;
}

void ImageSession::compute_full_preview(QObject* owner) {
    if (owner == nullptr || owner != preview_owner_ || !full_waits_) {
        return;
    }
    // The pass was asked for: see full_preview_waits for what that means for the next ones.
    full_asked_ = ExactTime{request_process()->declaration().identifier, document_.width(),
                            document_.height(), 0.0, preview_request_->all_layers};
    set_full_waits(false);
    begin_exact();
}

void ImageSession::set_full_waits(bool waits) {
    if (waits == full_waits_) {
        return;
    }
    full_waits_ = waits;
    emit full_preview_waits_changed(waits);
}

const Process* ImageSession::request_process() const {
    return preview_request_ ? preview_request_->process : nullptr;
}

std::optional<bool> ImageSession::full_preview_costly() const {
    if (!quick_pass_ || !preview_request_) {
        return false;
    }
    const double budget = std::chrono::duration<double>(full_budget_).count();
    const std::string& identifier = request_process()->declaration().identifier;
    const bool all = preview_request_->all_layers;
    if (exact_time_ && exact_time_->of(identifier, document_.width(), document_.height(), all)) {
        const bool asked =
            full_asked_ && full_asked_->of(identifier, document_.width(), document_.height(), all);
        return full_preview_waits(exact_time_->seconds, budget, asked);
    }
    if (!quick_ || quick_->generation != preview_generation_ || quick_pixels_ == 0) {
        return std::nullopt;
    }
    // Without an exact pass of the process yet: the quick pass's time per pixel.
    const auto pixels = static_cast<double>(document_.width() * document_.height());
    return quick_seconds_ * pixels / static_cast<double>(quick_pixels_) > budget;
}

std::size_t ImageSession::render_cache_memory() const {
    std::size_t bytes = document_.render_cache_memory();
    if (prepared_) {
        bytes += prepared_->extra_bytes;
    }
    if (kept_preview_) {
        bytes += kept_preview_->bytes;
    }
    if (quick_document_) {
        bytes += quick_document_->bytes;
    }
    if (quick_ && quick_->result) {
        bytes += quick_->result->sample_count() * sizeof(float);
    }
    return bytes + measurement_memory();
}

std::size_t ImageSession::measurement_memory() const noexcept {
    std::size_t bytes = 0;
    for (const auto& [layer, kept] : measurements_) {
        for (const KeptMeasurement& measurement : kept) {
            bytes += measurement.input_key.size() * sizeof(std::uint64_t) + measurement_bytes;
        }
    }
    return bytes;
}

void ImageSession::keep_measurements(const Rendition& rendition) {
    for (const LayerMeasurement& measured : rendition.measurements) {
        std::vector<KeptMeasurement>& kept = measurements_[measured.layer];
        // One for each input: the newer replaces one of the same input.
        std::erase_if(kept, [&](const KeptMeasurement& entry) {
            return entry.input_key == measured.input_key;
        });
        kept.insert(kept.begin(), KeptMeasurement{measured.input_key, measured.measurement,
                                                  ++measurement_count_});
        if (kept.size() > kept_measurements_per_layer) {
            kept.resize(kept_measurements_per_layer);
        }
    }
    std::erase_if(measurements_, [this](const auto& entry) {
        return !document_.contains(entry.first) ||
               document_.layer(entry.first).kind() != LayerKind::adjustment;
    });
}

const ImageSession::KeptMeasurement*
ImageSession::kept_measurement(LayerId layer, const Process& process,
                               const ParameterSet& parameters) const {
    const auto found = measurements_.find(layer);
    if (found == measurements_.end()) {
        return nullptr;
    }
    const ComputeChoice device = render_device();
    const std::vector<std::uint64_t> key = document_.adjustment_input_key(
        layer, asks_fast_variants(device.gpu_index, device.accuracy));
    for (const KeptMeasurement& kept : found->second) {
        if (kept.input_key == key && process.runs_measured(parameters, kept.measurement)) {
            return &kept;
        }
    }
    return nullptr;
}

std::optional<ImageSession::QuickPlan> ImageSession::quick_plan() const {
    if (preview_owner_ == nullptr || !preview_request_ || !view_area_ ||
        preview_resolution_ == PreviewResolution::full) {
        return std::nullopt;
    }
    const PreviewRequest& request = *preview_request_;
    const ProcessDeclaration& declaration = request.process->declaration();
    if (!declaration.keeps_size || declaration.makes_selection) {
        return std::nullopt;
    }
    QuickPlan plan;
    try {
        // The request's own reduction. A setting found from the image
        // (ProcessDeclaration::measures_image_when) needs the whole image: reduced_preview_with
        // is full then. New settings of an adjustment layer that measures run with what it
        // measured on its input, which they do not change, where its process can run so with
        // them: exactly, as a pointwise layer.
        ReducedPreview own = reduced_preview_with(request.parameters);
        if (own == ReducedPreview::full && request.adjustment) {
            if (const KeptMeasurement* kept =
                    kept_measurement(*request.adjustment, *request.process, request.parameters)) {
                plan.measured.emplace_back(*request.adjustment, kept->serial);
                own = ReducedPreview::exact;
            }
        }
        if (own == ReducedPreview::full) {
            return std::nullopt;
        }
        bool scaled = own == ReducedPreview::scaled;
        if (scaled) {
            plan.largest_reduction = largest_reduction(request.parameters);
        }
        // What the request changes: whether it can reach the input of a layer.
        std::vector<LayerId> changed;
        if (request.adjustment) {
            changed.push_back(*request.adjustment);
        } else if (request.all_layers) {
            if (!all_layers_problem(document_, *request.process).isEmpty()) {
                return std::nullopt;
            }
            changed = document_.pixel_layers();
        } else {
            changed.push_back(document_.target().layer);
        }
        // Every other adjustment layer whose process the render runs: one that is pointwise
        // with its parameters is computed on the reduced copy exactly; one that scales makes the
        // whole quick result one that scales; one that measures runs with what it measured on
        // its input as it is, kept from the last render that computed it, where its process can
        // run so: exactly where the request cannot reach its input, an approximation where it
        // can. One that the render does not run (hidden, in a hidden group, clipped to a hidden
        // base, below a layer that covers everything below it: the render's own plan,
        // Document::adjustment_runs_in_render) is not computed and so decides nothing. The
        // request changes pixels or parameters, never what the plan depends on. The adjustment
        // layer whose new settings are previewed takes part with the settings it has: the
        // comparison with the state before the edit (compare_preview) renders it so on the
        // same copy, which must serve those settings as well; where it cannot (they need the
        // whole image, or a measurement other than the one the new settings run with), the
        // preview stays full.
        for (std::size_t i = 0; i < document_.layer_count(); ++i) {
            const Layer& layer = document_.layer_at(i);
            if (layer.kind() != LayerKind::adjustment || !document_.adjustment_runs_in_render(i)) {
                continue;
            }
            if (layer.process() == nullptr || !layer.parameters()) {
                return std::nullopt;
            }
            const bool edited = request.adjustment && layer.id() == *request.adjustment;
            switch (reduced_preview_with(*layer.parameters())) {
            case ReducedPreview::exact:
                break;
            case ReducedPreview::scaled:
                scaled = true;
                plan.largest_reduction =
                    std::min(plan.largest_reduction, largest_reduction(*layer.parameters()));
                break;
            default: {
                const KeptMeasurement* kept =
                    kept_measurement(layer.id(), *layer.process(), *layer.parameters());
                if (kept == nullptr) {
                    return std::nullopt;
                }
                if (edited) {
                    if (std::find(plan.measured.begin(), plan.measured.end(),
                                  std::pair{layer.id(), kept->serial}) == plan.measured.end()) {
                        return std::nullopt;
                    }
                    break;
                }
                plan.measured.emplace_back(layer.id(), kept->serial);
                for (const LayerId id : changed) {
                    if (document_.adjustment_input_depends_on(layer.id(), id)) {
                        plan.approximate = true;
                        break;
                    }
                }
                break;
            }
            }
        }
        plan.kind = scaled ? ReducedPreview::scaled : ReducedPreview::exact;
    } catch (const std::exception&) {
        // No target to act on, or parameters a process refuses: the exact pass says so.
        return std::nullopt;
    }
    std::sort(plan.measured.begin(), plan.measured.end());
    if (!quick_serves(*view_area_, plan.kind, plan.largest_reduction)) {
        return std::nullopt;
    }
    return plan;
}

bool ImageSession::quick_serves(const ViewArea& area, ReducedPreview kind, double largest) const {
    // A copy that scales must be smaller than the image, and no more reduced than its lengths
    // allow.
    if (kind == ReducedPreview::scaled && quick_stride_for(area, kind, largest) < 2) {
        return false;
    }
    return !quick_grid_for(area, kind, largest).empty();
}

std::size_t ImageSession::quick_stride_for(const ViewArea& area, ReducedPreview kind,
                                           double largest) const {
    const std::size_t stride = reduced_stride(preview_resolution_, area.scale);
    if (kind != ReducedPreview::scaled || stride < 2) {
        return stride;
    }
    return limited_stride(stride, largest);
}

QuickGrid ImageSession::quick_grid_for(const ViewArea& area, ReducedPreview kind,
                                       double largest) const {
    const std::size_t stride = quick_stride_for(area, kind, largest);
    if (kind == ReducedPreview::scaled) {
        return block_grid(document_.width(), document_.height(), std::max<std::size_t>(2, stride));
    }
    return quick_grid(area, document_.width(), document_.height(), stride);
}

void ImageSession::show_view_area(const ViewArea& area) {
    if (view_area_ == area) {
        return;
    }
    view_area_ = area;
    if (!quick_pass_ || preview_owner_ == nullptr || !preview_request_ ||
        exact_generation_ == preview_generation_) {
        return;
    }
    const std::size_t width = document_.width();
    const std::size_t height = document_.height();
    const ReducedPreview kind = quick_scaled_ ? ReducedPreview::scaled : ReducedPreview::exact;
    if (!quick_serves(area, kind, quick_largest_)) {
        if (quick_ && quick_->generation == preview_generation_) {
            // Zoomed in on the copy of a process that scales: it stays until the exact result.
            return;
        }
        // No quick result of the request yet: as a request made at this view, it is computed
        // only in full (quick_plan). The quick computation stops, and the exact pass starts now
        // unless it has.
        const bool waiting = exact_waiting_;
        clear_quick(true);
        if (waiting) {
            begin_exact();
        }
        return;
    }
    const QuickGrid wanted = quick_grid_for(area, kind, quick_largest_);
    if (quick_ && quick_->generation == preview_generation_ &&
        grid_serves(quick_->grid, area, width, height, wanted.stride)) {
        if ((quick_cancel_ || quick_pending_) &&
            !grid_serves(quick_grid_, area, width, height, wanted.stride)) {
            // Back from an area still being computed: its result would replace the one that
            // serves this view. The grid is that of the result kept, so that going there once
            // more computes it anew.
            ++quick_count_;
            quick_pending_ = false;
            if (quick_cancel_) {
                quick_cancel_->store(true);
            }
            quick_grid_ = quick_->grid;
        }
        return;
    }
    if ((quick_cancel_ || quick_pending_) &&
        grid_serves(quick_grid_, area, width, height, wanted.stride)) {
        return;
    }
    request_quick();
}

std::shared_ptr<const QuickPreview> ImageSession::quick_preview() const {
    if (preview_owner_ == nullptr || !quick_pass_) {
        return nullptr;
    }
    return quick_;
}

ImageSession::SamplePreview ImageSession::sample_preview() const {
    if (!quick_readout_ || !quick_preview() || quick_->kind != ReducedPreview::exact) {
        return {};
    }
    return [readout = *quick_readout_, storage = quick_storage_](
               std::span<const std::size_t> columns, std::span<const std::size_t> rows) {
        const auto& [source, request, measured] = readout;
        Document work(*quick_document(source, columns, rows, storage));
        ExecutionContext context;
        context.thread_limit = 1;
        return quick_result(work, *request.process, request.parameters,
                            QuickRequest{request.adjustment, request.all_layers, measured.get()},
                            context);
    };
}

ImageSession::ComparePreview
ImageSession::compare_preview(const std::shared_ptr<const ComparisonGrid>& cached) const {
    if (!quick_preview() || !quick_readout_ || !quick_document_ ||
        quick_document_->source.document != quick_readout_->source.document) {
        return {};
    }
    const auto& reduced = *quick_document_;
    if (cached && cached->reduction.lock() == reduced.document) {
        return [cached] { return cached; };
    }
    // The GUI thread can update the reduction's render cache while this worker runs.
    // Copy it here, before applying any preview parameters, just as start_quick does.
    return [work = std::make_shared<Document>(*reduced.document),
            key = std::weak_ptr<const Document>(reduced.document), measured = reduced.measured,
            fractions = reduced.fractions, approximate = reduced.grid.stride > 1] {
        ExecutionContext context;
        context.thread_limit = 1;
        context.approximate = approximate;
        if (measured) {
            context.measured = *measured;
        }
        auto blocks = work->render(context);
        if (fractions) {
            blocks = std::make_shared<const Image>(combine_adjustment_blocks(*blocks, *fractions));
        }
        return std::make_shared<const ComparisonGrid>(ComparisonGrid{key, std::move(blocks)});
    };
}

Image ImageSession::shown_samples(QRect area) const {
    const Shown shown = this->shown();
    area = area.intersected(QRect(0, 0, static_cast<int>(shown.image->width()),
                                  static_cast<int>(shown.image->height())));
    const auto columns_of = [](int first, int count) {
        std::vector<std::size_t> values(static_cast<std::size_t>(std::max(0, count)));
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<std::size_t>(first) + i;
        }
        return values;
    };
    const std::vector<std::size_t> columns = columns_of(area.x(), area.width());
    const std::vector<std::size_t> rows = columns_of(area.y(), area.height());
    const std::shared_ptr<const QuickPreview> quick = quick_preview();
    if (shown.quick && quick && !area.isEmpty()) {
        const auto& grid = quick->grid;
        const QRect covered(static_cast<int>(grid.left), static_cast<int>(grid.top),
                            static_cast<int>(grid.right - grid.left),
                            static_cast<int>(grid.bottom - grid.top));
        const QRect overlap = area.intersected(covered);
        if (overlap != area) {
            Image samples = pick_pixels(*shown.image, columns, rows);
            if (!overlap.isEmpty()) {
                // Only the covered rectangle goes through the quick readout below.
                const Image part = shown_samples(overlap);
                const auto left = static_cast<std::size_t>(overlap.left() - area.left());
                const auto top = static_cast<std::size_t>(overlap.top() - area.top());
                for (std::size_t c = 0; c < samples.channels(); ++c) {
                    for (std::size_t y = 0; y < part.height(); ++y) {
                        for (std::size_t x = 0; x < part.width(); ++x) {
                            samples.at(left + x, top + y, c) = part.at(x, y, c);
                        }
                    }
                }
            }
            return samples;
        }
    }
    if (shown.quick && quick && quick->kind == ReducedPreview::scaled) {
        // The sample of the block each pixel lies in: the reduced preview's, not the step's.
        const auto blocks_of = [](const std::vector<std::size_t>& values,
                                  const std::vector<std::size_t>& grid) {
            std::vector<std::size_t> indices(values.size());
            for (std::size_t i = 0; i < values.size(); ++i) {
                const auto after = std::upper_bound(grid.begin(), grid.end(), values[i]);
                indices[i] =
                    after == grid.begin() ? 0 : static_cast<std::size_t>(after - grid.begin()) - 1;
            }
            return indices;
        };
        return pick_pixels(*quick->result, blocks_of(columns, quick->grid.columns),
                           blocks_of(rows, quick->grid.rows));
    }
    if (shown.quick && quick_readout_) {
        // The pixels computed as the exact pass computes them; a process that is exact on a
        // reduced copy gives exactly the samples of the exact result there. Adjustment layers
        // that run with kept measurements run with them here too, so that the values are those
        // shown; where those may differ from what the exact pass measures (approximate), the
        // readout says so.
        try {
            return *sample_preview()(columns, rows);
        } catch (const std::exception&) {
            // The exact pass reports the problem; the values of the image shown stand in.
        }
    }
    return pick_pixels(*shown.image, columns, rows);
}

void ImageSession::request_quick() {
    ++quick_count_;
    quick_grid_ =
        quick_grid_for(*view_area_, quick_scaled_ ? ReducedPreview::scaled : ReducedPreview::exact,
                       quick_largest_);
    if (quick_cancel_) {
        // Latest wins, as in the exact pass.
        quick_cancel_->store(true);
        quick_pending_ = true;
    } else {
        start_quick();
    }
}

void ImageSession::start_quick() {
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    quick_cancel_ = cancel;
    const std::uint64_t number = quick_count_;
    const std::uint64_t generation = preview_generation_;
    const bool scaled = quick_scaled_;
    const bool approximate = quick_approximate_;
    const std::shared_ptr<const LayerMeasurements> measured = quick_measured_;
    // The reduced copy of a grid is made once for the grid, the state of the document and the
    // measurements its layers run with; each request applies the process to a copy of it, made
    // here.
    std::shared_ptr<Document> copy;
    QuickSource source;
    auto copies = std::make_shared<QuickCopies>();
    const bool split = preview_request_->adjustment && !scaled && quick_grid_.stride > 1;
    if (quick_document_ && quick_document_->grid == quick_grid_ &&
        split == (quick_document_->fractions != nullptr) && quick_document_->measured == measured &&
        quick_document_->source.same(document_)) {
        source = quick_document_->source;
        copy = std::make_shared<Document>(*quick_document_->document);
        copies->fractions = quick_document_->fractions;
    } else {
        source.document = std::make_shared<const Document>(document_.copy_of_current_state());
    }
    // A process that scales acts on the means of blocks of stride pixels with its lengths
    // scaled alike; a pointwise one keeps its parameters.
    ParameterSet parameters = scaled ? reduced_parameters(preview_request_->parameters,
                                                          static_cast<double>(quick_grid_.stride))
                                     : preview_request_->parameters;
    // The reduced copy made for this request, if any, and the copy the request computes on,
    // read once the work has ended: the composites it computed below what the request changes
    // go to the reduced copy that is kept, also when a newer request cancelled the work, so
    // that the next requests compute only the changed layer and what lies above it.
    std::shared_ptr<Document> reused = copy ? quick_document_->document : nullptr;
    run_in_background<QuickWork>(
        pool_, this,
        [copy, source, grid = quick_grid_, scaled, approximate, measured,
         guide = split && !copy ? image_.image : nullptr, process = preview_request_->process,
         parameters = std::move(parameters), adjustment = preview_request_->adjustment,
         all_layers = preview_request_->all_layers, storage = quick_storage_, cancel, generation,
         width = document_.width(), height = document_.height(),
         copies](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            // The exact pass replaces this result: a search may stop at float resolution.
            context.approximate = grid.stride > 1;
            std::shared_ptr<Document> work = copy;
            if (!work) {
                if (guide) {
                    copies->fractions = std::make_shared<std::vector<float>>();
                    copies->made = std::make_shared<Document>(split_adjustment_blocks(
                        *source.document, grid, storage, *guide, *copies->fractions, context));
                } else {
                    copies->made =
                        std::make_shared<Document>(*quick_document(source, grid, storage, context));
                }
                work = std::make_shared<Document>(*copies->made);
            }
            copies->work = work;
            const auto start = Clock::now();
            auto result =
                quick_result(*work, *process, parameters,
                             QuickRequest{adjustment, all_layers, measured.get()}, context);
            if (copies->fractions) {
                result = std::make_shared<const Image>(
                    combine_adjustment_blocks(*result, *copies->fractions, context));
            }
            QuickPreview quick{grid,       width,
                               height,     std::move(result),
                               generation, scaled ? ReducedPreview::scaled : ReducedPreview::exact,
                               approximate};
            return QuickWork{std::move(quick), seconds_since(start)};
        },
        [this, number, generation, source, measured, copies, grid = quick_grid_,
         reused = std::move(reused)](Outcome<QuickWork> outcome) {
            if (copies->made && copies->work && quick_pass_ && grid == quick_grid_ &&
                source.same(document_)) {
                // A slider move may have cancelled the render. The reduction itself is
                // complete and the next request can use it immediately.
                quick_document_ =
                    QuickDocument{source, grid, measured, copies->fractions, copies->made};
            }
            if (quick_document_ && copies->work &&
                (quick_document_->document == copies->made ||
                 quick_document_->document == reused)) {
                Document& kept = *quick_document_->document;
                kept.take_composites(*copies->work);
                quick_document_->bytes = quick_document_memory(kept) + kept.render_cache_memory();
                if (copies->fractions) {
                    quick_document_->bytes += copies->fractions->size() * sizeof(float);
                }
            }
            quick_done(number, generation, source, std::move(outcome));
        });
}

void ImageSession::quick_done(std::uint64_t number, std::uint64_t generation, QuickSource source,
                              Outcome<QuickWork> outcome) {
    quick_cancel_.reset();
    if (quick_pending_) {
        quick_pending_ = false;
        if (quick_pass_ && preview_request_) {
            start_quick();
        }
    }
    const bool latest = number == quick_count_ && generation == preview_generation_ &&
                        quick_pass_ && preview_owner_ != nullptr &&
                        exact_generation_ != preview_generation_;
    if (!latest) {
        return;
    }
    if (auto* result = std::get_if<0>(&outcome)) {
        quick_seconds_ = result->seconds;
        quick_pixels_ = result->quick.grid.columns.size() * result->quick.grid.rows.size();
        if (quick_document_ && quick_document_->fractions) {
            quick_pixels_ *= 2;
        }
        quick_readout_.emplace(QuickReadout{std::move(source), *preview_request_, quick_measured_});
        quick_ = std::make_shared<const QuickPreview>(std::move(result->quick));
        emit quick_preview_changed();
        // An exact pass that waited for the quick pass's time is decided now.
        start_exact();
        return;
    }
    if (std::get<1>(outcome).kind != Failure::Kind::cancelled) {
        // The exact pass says what went wrong; it starts now (once released, if held), whatever
        // it costs.
        quick_pass_ = false;
        quick_.reset();
        quick_readout_.reset();
        emit quick_preview_changed();
        set_full_waits(false);
        exact_timer_.stop();
        start_exact();
    }
}

void ImageSession::clear_quick(bool notify) {
    quick_pass_ = false;
    exact_waiting_ = false;
    exact_timer_.stop();
    quick_pending_ = false;
    set_full_waits(false);
    if (quick_cancel_) {
        quick_cancel_->store(true);
    }
    if (quick_) {
        quick_.reset();
        quick_readout_.reset();
        if (notify) {
            emit quick_preview_changed();
        }
    }
}

void ImageSession::update_preview_busy() {
    const bool now = preview_busy();
    if (now != preview_busy_reported_) {
        preview_busy_reported_ = now;
        emit preview_busy_changed(now);
    }
}

// --- Steps ------------------------------------------------------------------------------------

QString ImageSession::busy_text() const { return step_ ? step_->text : QString(); }

std::optional<RunningStep> ImageSession::running_step() const {
    if (!step_) {
        return std::nullopt;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto seconds = [now](std::chrono::steady_clock::time_point since) {
        return std::chrono::duration<double>(now - since).count();
    };
    RunningStep running;
    running.text = step_->text;
    if (!step_->english_text.isEmpty()) {
        running.english_text = step_->english_text;
    } else if (wants_source_texts(step_->owner.data())) {
        running.english_text = step_->text;
    }
    running.device = step_->device;
    running.tool_device = step_->tool_device;
    running.started = step_->started;
    running.seconds = seconds(step_->since);
    running.can_cancel = step_->cancel != nullptr;
    if (step_->cancel_asked) {
        running.cancel_asked = seconds(*step_->cancel_asked);
    }
    if (step_->waiting) {
        running.waiting = step_->waiting;
        running.waiting->seconds = seconds(step_->holder_since);
        running.waiting->total_seconds = seconds(step_->waiting_since);
    }
    running.progress = step_->progress;
    running.owner = step_->owner.data();
    return running;
}

void ImageSession::show_step_text(std::uint64_t number, const QString& text,
                                  const QString& english) {
    if (step_ && step_->number == number) {
        step_->text = text;
        step_->english_text = english;
        emit step_text_changed(step_->owner.data(), step_->text);
    }
}

void ImageSession::note_progress(std::uint64_t number, double fraction) {
    if (step_ && step_->number == number) {
        step_->progress = std::clamp(fraction, 0.0, 1.0);
    }
}

std::function<void(const std::optional<ExecutionWait>&)>
ImageSession::step_wait_reporter(std::uint64_t number) {
    // Delivered through the application object, which outlives the session: the work may still
    // run when the session has gone.
    return
        [session = QPointer<ImageSession>(this), number](const std::optional<ExecutionWait>& run) {
            // The time the work saw the change, not when the GUI thread hears of it.
            const auto at = std::chrono::steady_clock::now();
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [session, number, run, at] {
                    if (session != nullptr) {
                        session->step_waits(number, run, at);
                    }
                },
                Qt::QueuedConnection);
        };
}

void ImageSession::pause_preview_for_step() {
    // The result of an exact preview that runs now is of the state before the step: a step that
    // changes the image computes a new one (restart_preview), and one that applies a process
    // ends the preview. Stopped now, it gives the step the device's memory it holds; one that
    // waits to start does not start while the step runs.
    if (!step_ || preview_owner_ == nullptr ||
        (!preview_cancel_ && !preview_pending_ && !exact_waiting_)) {
        return;
    }
    if (preview_cancel_) {
        preview_cancel_->store(true);
    }
    preview_pending_ = false;
    exact_waiting_ = false;
    exact_timer_.stop();
    step_->paused_preview = true;
    update_preview_busy();
}

void ImageSession::end_failed_step() {
    const bool paused = step_ && step_->paused_preview;
    step_.reset();
    if (paused) {
        restart_preview();
    }
}

void ImageSession::step_waits(std::uint64_t number, const std::optional<ExecutionWait>& run,
                              std::chrono::steady_clock::time_point at) {
    if (!step_ || step_->number != number) {
        return;
    }
    const auto now = at;
    const auto since = [now](std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double>(now - start).count();
    };
    if (!run) {
        if (step_->waiting) {
            step_->waited = step_->waiting;
            step_->waited->seconds = since(step_->holder_since);
            step_->waited->total_seconds = since(step_->waiting_since);
            step_->waiting.reset();
            step_->text = step_->text_before_wait;
            step_->english_text = step_->english_before_wait;
            emit step_text_changed(step_->owner.data(), step_->text);
        }
        return;
    }
    StepWait wait;
    wait.device_memory = run->device_memory;
    if (wait.device_memory) {
        // Memory of the GPU device that other runs of this program hold: no run of its own.
    } else if (const Process* process = find_process(run->process); process != nullptr) {
        wait.process = to_qstring(process->declaration().label);
        wait.english_process = to_qstring(process->source_declaration().label);
    } else {
        wait.process = wait.english_process = to_qstring(run->process);
    }
    wait.image = to_qstring(run->target);
    if (!step_->waiting) {
        step_->text_before_wait = step_->text;
        step_->english_before_wait = step_->english_text;
        step_->waiting_since = now;
        wait.runs = 1;
    } else {
        // Another run holds the turn now: the time for this one starts anew.
        wait.runs = step_->waiting->runs + 1;
    }
    step_->holder_since = now;
    step_->waiting = wait;
    // In the language of the step's messages (English for an assistant, source_texts.h), and
    // in English for the MCP server.
    const auto text = [this, &wait](bool english) {
        const SourceTexts scope(english);
        const QString& process = english ? step_->english_process : step_->process;
        const QString& other = english ? wait.english_process : wait.process;
        if (wait.device_memory) {
            if (!process.isEmpty()) {
                return tr("%1 waits for memory of the GPU device %2, which other runs of this "
                          "program hold")
                    .arg(process, step_->device);
            }
            const QString& before = english && !step_->english_before_wait.isEmpty()
                                        ? step_->english_before_wait
                                        : step_->text_before_wait;
            return tr("%1: waiting for memory of the GPU device %2, which other runs of this "
                      "program hold")
                .arg(before, step_->device);
        }
        return wait.image.isEmpty()
                   ? tr("%1 waits for %2 to finish: one external tool that uses the graphics "
                        "card runs at a time")
                         .arg(process, other)
                   : tr("%1 waits for %2 on %3 to finish: one external tool that uses the "
                        "graphics card runs at a time")
                         .arg(process, other, wait.image);
    };
    const bool english = wants_source_texts(step_->owner.data());
    step_->text = text(english);
    step_->english_text = english ? step_->text : text(true);
    log_.info(tr("%1: %2.").arg(name(), step_->text));
    emit step_text_changed(step_->owner.data(), step_->text);
}

bool ImageSession::may_start_step(QObject* owner, const QString& refused) {
    if (!step_) {
        return true;
    }
    // An owner that asks for source texts gets the running step in English too, where it is
    // known (RunningStep::english_text).
    QString running = step_->text;
    if (wants_source_texts(owner)) {
        const std::optional<RunningStep> now = running_step();
        running =
            now && now->english_text ? *now->english_text : tr("a step started in the program");
    }
    const QString reason =
        tr("%1 is busy: %2. Wait until it has finished, or cancel it.").arg(name(), running);
    log_.warning(refused + QLatin1Char(' ') + reason);
    emit step_refused(owner, reason);
    return false;
}

bool ImageSession::apply(QObject* owner, const Process& process, const ParameterSet& given,
                         const ComputeChoice& device, SelectionCombination combination,
                         RemovedPart removed, ModelKept model, bool all_layers) {
    const SourceTexts english(wants_source_texts(owner));
    const QString label = message_label(process);
    if (!may_start_step(owner, tr("%1 was not applied.").arg(label))) {
        return false;
    }
    // A process that always acts on every layer takes them all, whatever was chosen.
    const bool every_layer = process.declaration().every_layer;
    all_layers = all_layers || every_layer;
    // Annotation keeps the objects it draws with the step (object_catalogue_panel.h).
    ParameterSet parameters = given;
    try {
        parameters = with_field_objects(process, given, document_.metadata(), document_.width(),
                                        document_.height());
    } catch (const std::exception& error) {
        refuse(owner,
               tr("%1 was not applied.").arg(label) + QLatin1Char(' ') + to_qstring(error.what()));
        return false;
    }
    if (const auto problem = process.check(parameters)) {
        const QString reason = QString::fromStdString(*problem);
        log_.warning(tr("%1 was not applied to %2: %3").arg(label, name(), reason));
        emit step_refused(owner, reason);
        return false;
    }
    // With more than one layer, the messages name what the process acts on.
    // A process that changes only the header acts on the image's header, whatever the layers.
    const bool header_only = process.declaration().header_only;
    const auto place = [&] {
        QString text;
        if (all_layers) {
            // Nobody chose the layers of a process that always takes them all: with one there is
            // nothing to tell apart.
            if (!every_layer || document_.pixel_layers().size() > 1) {
                text = all_layers_text(document_, true);
            }
        } else if (!process.declaration().makes_selection && !header_only &&
                   document_.layer_count() > 1) {
            if (!process.declaration().keeps_size) {
                text = tr("all layers");
            } else if (const auto target = target_name(document_)) {
                text = *target;
            }
        }
        return text;
    };
    const QString where = place();
    // And in English, for the MCP server (StepResult::english_message).
    const QString english_where = [&] {
        const SourceTexts in_english;
        return place();
    }();
    if (all_layers) {
        if (const QString problem = all_layers_problem(document_, process); !problem.isEmpty()) {
            refuse(owner, tr("%1 was not applied.").arg(label) + QLatin1Char(' ') + problem);
            return false;
        }
        // The part a process takes out and the model it fits are kept beside one layer only.
        removed = RemovedPart::discarded;
        model = ModelKept::none;
    } else if (process.declaration().keeps_size && !process.declaration().makes_selection &&
               !header_only && !target_name(document_)) {
        refuse(owner, tr("%1 was not applied.").arg(label) + QLatin1Char(' ') +
                          no_target_reason(document_));
        return false;
    }
    // The part the process takes out, kept as a layer or as an image of its own: only beside
    // the pixels of a layer.
    std::optional<KeptPart> kept;
    QString kept_name;
    QString part_name;
    std::shared_ptr<std::optional<RenderedDocument>> separate;
    if (removed != RemovedPart::discarded && process.declaration().keeps_size &&
        !process.declaration().makes_selection && document_.target().part == TargetPart::pixels) {
        if (const auto part = process.takes_out(parameters)) {
            const bool added = removed == RemovedPart::added || removed == RemovedPart::image_added;
            if (removed == RemovedPart::image_added || removed == RemovedPart::image_screened) {
                part_name = to_qstring(*part);
                separate = std::make_shared<std::optional<RenderedDocument>>();
            } else {
                kept_name = new_layer_name(document_, to_qstring(*part));
            }
            kept = KeptPart{.form = added ? RemovedPartForm::added : RemovedPartForm::screened,
                            .layer_name = kept_name.toStdString()};
        }
    }
    // The model the process fits, kept as an image of its own or as a layer that corrects: as
    // the part above, only beside the pixels of a layer.
    ModelKept model_kept = ModelKept::none;
    if (!kept && model != ModelKept::none && process.declaration().keeps_size &&
        !process.declaration().makes_selection && document_.target().part == TargetPart::pixels) {
        if (const auto fitted = process.fitted_model(parameters)) {
            model_kept = model;
            part_name = to_qstring(fitted->name);
            if (model == ModelKept::separate_image) {
                separate = std::make_shared<std::optional<RenderedDocument>>();
            }
        }
    }
    // The star catalogue, for parameters that ask it; opening it may ask the user.
    std::shared_ptr<const StarCatalogue> catalogue;
    // A process that reads another image with other settings, and with these fetches its
    // reference through the catalogue's access instead: the map of a survey.
    const bool surveyed = process.declaration().uses_images && !process.needs_images(parameters);
    if (process.needs_catalogue(parameters)) {
        const QString refused =
            surveyed
                ? tr("%1 was not applied: it fetches its reference through the access of the star "
                     "catalogue,")
                      .arg(label)
                : tr("%1 was not applied: it asks the star catalogue for the stars of the image,")
                      .arg(label);
        if (!catalogue_source_) {
            refuse(owner, refused + QLatin1Char(' ') + tr("which is not at hand here."));
            return false;
        }
        try {
            catalogue = catalogue_source_();
        } catch (const std::exception& error) {
            refuse(owner, refused + QLatin1Char(' ') +
                              tr("which cannot be used: %1").arg(to_qstring(error.what())));
            return false;
        }
        if (catalogue == nullptr || !may_start_step(owner, tr("%1 was not applied.").arg(label))) {
            // A step that another window started while the user was asked.
            return false;
        }
    }
    // The other images the parameters read, as they are now: the step reads these renders.
    auto images = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    for (const std::string& image_name : process.images_read(parameters)) {
        if (image_name.empty()) {
            refuse(owner,
                   tr("%1 was not applied: choose the image it reads in its settings.").arg(label));
            return false;
        }
        std::shared_ptr<const Image> read =
            image_source_ ? image_source_(to_qstring(image_name)) : nullptr;
        if (read == nullptr) {
            refuse(owner, tr("%1 was not applied: it reads the image %2, which is not open.")
                              .arg(label, to_qstring(image_name)));
            return false;
        }
        images->emplace(image_name, std::move(read));
    }
    std::function<std::shared_ptr<const Image>(std::string_view)> read_image;
    if (!images->empty()) {
        read_image = [images](std::string_view image_name) -> std::shared_ptr<const Image> {
            const auto found = images->find(std::string(image_name));
            return found == images->end() ? nullptr : found->second;
        };
    }
    // Their headers, for a process that reads their solutions: a render has none.
    std::function<std::shared_ptr<const OtherImageHeader>(std::string_view)> read_header;
    if (!images->empty() && process.declaration().needs_solution && header_source_) {
        auto headers =
            std::make_shared<std::map<std::string, std::shared_ptr<const OtherImageHeader>>>();
        for (const auto& [image_name, image] : *images) {
            if (auto header = header_source_(to_qstring(image_name))) {
                headers->emplace(image_name, std::move(header));
            }
        }
        read_header =
            [headers](std::string_view image_name) -> std::shared_ptr<const OtherImageHeader> {
            const auto found = headers->find(std::string(image_name));
            return found == headers->end() ? nullptr : found->second;
        };
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    // An external tool runs its model where it chooses (external_tools.h), whatever the device
    // chosen here: its step names no device but the processor, where the tool runs it there.
    const std::optional<ExternalToolDevice> tool_device = external_tool_device(process, parameters);
    // The device that computes the process: the CPU for a process without a GPU implementation
    // or parameters that its implementation leaves to the CPU (Process::computes_on_gpu), also
    // where a GPU device is chosen; the adjustment layers above render on the chosen one.
    const QString computed_on = device.gpu_index && !process.computes_on_gpu(parameters)
                                    ? ComputeDevices::cpu().name
                                    : device.name;
    const auto running_text = [&](bool in_english) {
        const SourceTexts scope(in_english);
        const QString shown = in_english ? to_qstring(process.source_declaration().label) : label;
        return tool_device ? tr("%1 is running").arg(shown)
                           : tr("%1 is running on %2").arg(shown, computed_on);
    };
    step_ = Step{owner, running_text(false), cancel, ++step_count_};
    step_->english_text = running_text(true);
    step_->tool_device = tool_device;
    step_->device = !tool_device                                    ? computed_on
                    : *tool_device == ExternalToolDevice::processor ? ComputeDevices::cpu().name
                                                                    : QString();
    step_->process = label;
    step_->english_process = to_qstring(process.source_declaration().label);
    pause_preview_for_step();
    auto shared_parameters = std::make_shared<const ParameterSet>(parameters);
    auto findings = std::make_shared<std::any>();
    const ImageSize before = size_of(document_);
    const QPointer<QObject> guarded_owner(owner);
    // What a process that asks the star catalogue says while it waits for it (which request of
    // how many, down to which magnitude) becomes the text of the step, which its window shows.
    // What another process says goes to the console when the step has ended: what it measured
    // or fitted as plain lines, and what a user should not miss (such as that it ran on the
    // processor instead of the GPU device, or left the image as it was) as warnings.
    std::function<void(std::string_view)> messages;
    auto notes = std::make_shared<StepNotes>();
    // A caution is a line of the console whatever the step asks: a flux calibration that the
    // step removed from the header, for one.
    std::function<void(std::string_view)> cautions = StepNotes::collect(notes, &StepNotes::texts);
    if (catalogue == nullptr) {
        messages = StepNotes::collect(notes, &StepNotes::reports);
    } else {
        // A process that fetches its reference (surveyed) reports its fit as with an open
        // image: to the console as well, where the line of its request says what was sent.
        const bool reports = surveyed;
        // Delivered through the application object, which outlives the session, as waiting
        // below: the work may still report when the session has gone.
        messages = [session = QPointer<ImageSession>(this), number = step_->number, label,
                    english_label = step_->english_process, notes,
                    reports](std::string_view message) {
            if (reports) {
                const std::lock_guard lock(notes->mutex);
                notes->reports.emplace_back(message);
            }
            // The engine's message is English; the English text takes the English label.
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [session, number, text = tr("%1: %2").arg(label, to_qstring(message)),
                 english = QStringLiteral("%1: %2").arg(english_label, to_qstring(message))] {
                    if (session != nullptr) {
                        session->show_step_text(number, text, english);
                    }
                },
                Qt::QueuedConnection);
        };
    }
    // A run that waits for its turn (an external tool that uses the graphics card) says for
    // which run in the text of the step, and one that waits for device memory says so.
    std::function<void(const std::optional<ExecutionWait>&)> waiting =
        step_wait_reporter(step_->number);
    // A quick pass never produces a PreparedStep. Recheck the request after settlement
    // and the live document, including edits that did not cause a new render.
    std::optional<RenderedDocument> ready;
    const PreviewRequest wanted{.process = &process,
                                .parameters = parameters,
                                .gpu_index = device.gpu_index,
                                .combination = combination,
                                .fast_gpu_index = std::nullopt,
                                .adjustment = std::nullopt,
                                .layers = render_device().accuracy,
                                .device_name = device.name,
                                .all_layers = all_layers};
    const bool active = prepared_ && preview_request_ && !preview_failed_ &&
                        exact_generation_ == preview_generation_ &&
                        same_request(*preview_request_, wanted);
    const bool kept_result =
        kept_preview_ && kept_preview_->step && same_request(kept_preview_->request, wanted);
    auto prepared = active ? prepared_ : kept_result ? kept_preview_->step : nullptr;
    if (prepared && step_accuracy(process, device) == GpuAccuracy::reference && !catalogue &&
        !read_image && !read_header && !kept && !separate && model_kept == ModelKept::none &&
        prepared->revision == document_revision_ && prepared->name == name_ &&
        prepared->source.same(document_)) {
        prepared->document->set_render_cache_limit(document_.render_cache_limit());
        ready.emplace(
            RenderedDocument{prepared->document, active ? preview_ : kept_preview_->rendition});
        ready->rendition.seconds = 0.0;
        *findings = active ? preview_findings_ : kept_preview_->findings;
        notes = prepared->notes;
    }
    auto work = ready ? nullptr : std::make_shared<Document>(document_);
    const TranslatedTexts translated;
    emit busy_changed(true);
    emit step_started(owner, step_->text);
    run_in_background<RenderedDocument>(
        pool_, this,
        [document = std::move(work), ready = std::move(ready), process = &process,
         parameters = shared_parameters, gpu_index = device.gpu_index, devices = devices_, cancel,
         combination, kept = std::move(kept), separate, catalogue, findings,
         known = known_statistics_, messages = std::move(messages), cautions = std::move(cautions),
         read_image = std::move(read_image), read_header = std::move(read_header), model_kept,
         waiting = std::move(waiting), own_name = name_.toStdString(),
         accuracy = step_accuracy(process, device), layers = render_device().accuracy,
         all_layers](const std::function<void(double)>& progress) mutable {
            if (ready) {
                if (cancel->load()) {
                    throw ProcessCancelled();
                }
                progress(1.0);
                return std::move(*ready);
            }
            // With the reference, or the fast variant of a process that lets a step keep it
            // (step_accuracy), as the preview on this device computed it: on a copy first, and
            // as the step would be otherwise if the variant fails with a GpuError, as the
            // preview does.
            std::optional<Image> part;
            const auto run = [&](Document& target, GpuAccuracy with) {
                return apply_to_document(target, *process, *parameters, gpu_index, *devices,
                                         cancel.get(), progress, combination, known, with, kept,
                                         separate ? &part : nullptr, catalogue.get(),
                                         findings.get(), messages, read_image, model_kept, cautions,
                                         read_header, layers, own_name, waiting, all_layers);
            };
            std::optional<Rendition> fast;
            if (accuracy == GpuAccuracy::fast) {
                Document attempt = *document;
                try {
                    fast = run(attempt, GpuAccuracy::fast);
                    *document = std::move(attempt);
                } catch (const GpuError&) {
                    part.reset();
                }
            }
            Rendition rendition = fast ? std::move(*fast) : run(*document, GpuAccuracy::reference);
            if (part) {
                // Read on the GUI thread only after this work has ended.
                *separate = make_rendered_document(std::move(*part));
            }
            // Handed over: this thread does not use the document any more.
            return RenderedDocument{std::move(document), std::move(rendition)};
        },
        [this, guarded_owner, process = &process, shared_parameters, device, combination, before,
         where, english_where, kept_name, part_name, separate,
         settled =
             catalogue != nullptr || (!images->empty() && process.declaration().settles_images),
         findings, notes, label, model_kept, all_layers,
         layers = render_device().accuracy](Outcome<RenderedDocument> outcome) {
            if (const auto* rendered = std::get_if<RenderedDocument>(&outcome)) {
                const std::optional<std::string>& fallback = rendered->rendition.layers_fallback;
                report_render_fallback(device.name, fallback,
                                       worked_on_device(device, fallback, *rendered->document));
                requested_fast_ = asks_fast_variants(device.gpu_index, layers);
            }
            // What a step that did not change the image said about the samples of its result
            // (starbench/sample_range.h) does not hold: the document refused the result (a mask
            // outside 0 to 1) or the step was cancelled after the process had reported it.
            std::vector<std::string> withheld;
            if (!std::holds_alternative<RenderedDocument>(outcome)) {
                if (const auto* range =
                        std::any_cast<std::shared_ptr<const SampleRangeFindings>>(findings.get());
                    range != nullptr && *range != nullptr) {
                    withheld = (*range)->warnings;
                }
                // Nor does it hold that the flux calibration was removed from the header.
                withheld.push_back(flux_scale_removed_message(process->source_declaration().label));
                withheld.push_back(flux_scale_removed_message(process->declaration().label));
            }
            // What the process said of a layer it had finished before another one failed: the
            // document took none of them.
            const bool rolled_back =
                all_layers && !std::holds_alternative<RenderedDocument>(outcome);
            step_done(guarded_owner, *process, shared_parameters, device, combination, before,
                      where, english_where, kept_name, part_name, separate, settled, model_kept,
                      std::move(*findings), std::move(outcome));
            // The work has ended: nothing adds to the notes any more. A note that does not name
            // the process is preceded by its name. What the process measured or fitted is
            // information; what it could not do as asked is a warning.
            const auto line = [&label](const std::string& note) {
                const QString text = to_qstring(note);
                return text.startsWith(label) ? text : tr("%1: %2").arg(label, text);
            };
            if (!rolled_back) {
                for (const std::string& note : notes->reports) {
                    log_.info(line(note));
                }
            }
            for (const std::string& note : notes->texts) {
                if (std::find(withheld.begin(), withheld.end(), note) == withheld.end()) {
                    log_.warning(line(note));
                }
            }
        },
        [this, guarded_owner, number = step_->number](double fraction) {
            note_progress(number, fraction);
            emit step_progress(guarded_owner.data(), fraction);
        });
    return true;
}

void ImageSession::step_done(const QPointer<QObject>& owner, const Process& process,
                             const std::shared_ptr<const ParameterSet>& parameters,
                             const ComputeChoice& device, SelectionCombination combination,
                             ImageSize before, const QString& where, const QString& english_where,
                             const QString& kept, const QString& part,
                             const std::shared_ptr<std::optional<RenderedDocument>>& separate,
                             bool settled, ModelKept model, std::any findings,
                             Outcome<RenderedDocument> outcome) {
    StepResult result;
    result.process = &process;
    result.parameters = parameters;
    result.combination = combination;
    // Where the process computed: the CPU for a process the device does not compute with these
    // parameters (as the text of the running step named it), else the device, or the CPU where
    // the process left it by itself (for want of its memory, or for the image), in the language of
    // the scope it is called in.
    ComputedOn process_computed;
    if (const auto* changed = std::get_if<RenderedDocument>(&outcome)) {
        process_computed = changed->rendition.process_computed;
    }
    const auto computed_on = [&] {
        return device.gpu_index && !process.computes_on_gpu(*parameters)
                   ? ComputeDevices::cpu().name
                   : computed_where(device.name, process_computed);
    };
    // The run it waited for, also when it ended while it waited (cancelled).
    if (step_) {
        result.waited = step_->waited;
        if (step_->waiting) {
            const auto now = std::chrono::steady_clock::now();
            result.waited = step_->waiting;
            result.waited->seconds =
                std::chrono::duration<double>(now - step_->holder_since).count();
            result.waited->total_seconds =
                std::chrono::duration<double>(now - step_->waiting_since).count();
        }
    }
    // In the language of the scope it is called in.
    const auto waited_text = [&result] {
        if (!result.waited) {
            return QString();
        }
        const StepWait& wait = *result.waited;
        const QString& other = SourceTexts::active() ? wait.english_process : wait.process;
        const QString seconds = seconds_text(wait.total_seconds);
        if (wait.device_memory) {
            return device_memory_wait_text(seconds);
        }
        if (wait.runs > 1) {
            // The time is that of the whole wait, not of the last run alone.
            return QLatin1Char(' ') +
                   (wait.image.isEmpty()
                        ? tr("It waited %1 s for its turn behind %2 runs, the last %3: one "
                             "external tool that uses the graphics card runs at a time.")
                              .arg(seconds, QString::number(wait.runs), other)
                        : tr("It waited %1 s for its turn behind %2 runs, the last %3 on %4: one "
                             "external tool that uses the graphics card runs at a time.")
                              .arg(seconds, QString::number(wait.runs), other, wait.image));
        }
        return QLatin1Char(' ') +
               (wait.image.isEmpty()
                    ? tr("It waited %1 s for %2: one external tool that uses the graphics card "
                         "runs at a time.")
                          .arg(seconds, other)
                    : tr("It waited %1 s for %2 on %3: one external tool that uses the graphics "
                         "card runs at a time.")
                          .arg(seconds, other, wait.image));
    };
    // The message in the language its owner asks for (source_texts.h), and in English for the
    // MCP server: message(true) and message(false) make it in English and in that language.
    const bool owner_english = wants_source_texts(owner.data());
    const auto both = [&](const std::function<QString()>& message) {
        set_messages(result, owner_english, message);
    };
    if (auto* changed = std::get_if<RenderedDocument>(&outcome)) {
        const double seconds = changed->rendition.seconds;
        // The document changes before the step ends, so that whatever reacts to the end of the
        // step sees the new state.
        adopt(std::move(*changed), Adoption::new_step);
        clear_preview();
        step_.reset();
        emit busy_changed(false);
        emit shown_changed();
        // The image is now as the stretch left it, which the display stretch would brighten
        // again (set_display_stretch_switch).
        const bool display_stretch_ended =
            process.declaration().stretches && end_display_stretch_for_stretch();
        result.kind = StepResult::Kind::applied;
        result.findings = std::move(findings);
        {
            const SourceTexts in_english(true);
            result.computed_on = computed_on();
        }
        if (const std::size_t position = document_.history_position(); settled && position > 0) {
            // The parameters the history keeps: those the catalogue or the images settled.
            if (const auto& recorded = document_.history()[position - 1].process) {
                result.parameters =
                    std::make_shared<const ParameterSet>(recorded->parameter_set(process));
            }
        }
        if (!kept.isEmpty()) {
            // The last steps are those of the kept part; the process acted on the active layer.
            result.layer = document_.active_layer();
        } else if (const std::size_t position = document_.history_position(); position > 0) {
            if (const auto& target = document_.history()[position - 1].target) {
                result.layer = target->layer;
            }
        }
        both([&] {
            const QString label = message_label(process);
            const QString& place = SourceTexts::active() ? english_where : where;
            const QString subject = place.isEmpty() ? name() : tr("%1 › %2").arg(name(), place);
            // An external tool runs its model where it chooses (external_tools.h): its message
            // names no device of Starbench's.
            const bool external = external_tool_device(process, *result.parameters).has_value();
            QString message = process.declaration().header_only
                                  ? tr("%1 changed the header of %2: %3.")
                                        .arg(label, name(),
                                             to_qstring(process.change_summary(*result.parameters)))
                              : process.declaration().makes_selection
                                  ? tr("%1 made the selection of %2 on %3 in %4 s (%5).")
                                        .arg(label, name(), computed_on(), seconds_text(seconds),
                                             parameters_text(*result.parameters))
                              : external
                                  ? tr("%1 applied to %2 in %3 s (%4).")
                                        .arg(label, subject, seconds_text(seconds),
                                             parameters_text(*result.parameters))
                                  : tr("%1 applied to %2 on %3 in %4 s (%5).")
                                        .arg(label, subject, computed_on(), seconds_text(seconds),
                                             parameters_text(*result.parameters));
            if (const ImageSize after = size_of(document_); after != before) {
                // A process that changes the size says so plainly: a second Apply would change
                // it again, and undo is one click away.
                message += QLatin1Char(' ') + tr("The image is now %1 × %2 pixels; it was "
                                                 "%3 × %4.")
                                                  .arg(after.width)
                                                  .arg(after.height)
                                                  .arg(before.width)
                                                  .arg(before.height);
            }
            if (!kept.isEmpty()) {
                message +=
                    QLatin1Char(' ') + tr("What it took out is the layer '%1' above it.").arg(kept);
            }
            if (model == ModelKept::layer && result.layer) {
                const std::size_t above = document_.position_of(*result.layer) + 1;
                if (above < document_.layer_count()) {
                    message += QLatin1Char(' ') +
                               tr("The layer stays as it was; the layer '%1' above it does the "
                                  "correction. Merge it down before going on.")
                                   .arg(to_qstring(document_.layer_at(above).name()));
                }
            } else if (model == ModelKept::separate_image && separate && separate->has_value()) {
                message += QLatin1Char(' ') +
                           tr("The fitted %1 is an image of its own.").arg(part.toLower());
            } else if (separate && separate->has_value()) {
                message += QLatin1Char(' ') + tr("What it took out is an image of its own.");
            }
            if (const QString stars = colour_fit_sentence(result.findings); !stars.isEmpty()) {
                message += QLatin1Char(' ') + stars;
            }
            if (display_stretch_ended) {
                message += QLatin1Char(' ') + tr("The display stretch is off now, so that the "
                                                 "image shows as the stretch left it; undoing "
                                                 "the step brings it back.");
            }
            return message + waited_text();
        });
        log_.info(result.message);
    } else {
        end_failed_step();
        emit busy_changed(false);
        const Failure& failure = std::get<Failure>(outcome);
        switch (failure.kind) {
        case Failure::Kind::cancelled:
            result.kind = StepResult::Kind::cancelled;
            both([&] {
                return tr("%1 on %2 was cancelled. The image is unchanged.")
                           .arg(message_label(process), name()) +
                       waited_text();
            });
            log_.info(result.message);
            break;
        case Failure::Kind::gpu_failed:
            result.kind = StepResult::Kind::gpu_failed;
            both([&] {
                return tr("%1 failed on the GPU device %2: %3 The image is unchanged.")
                           .arg(message_label(process), device.name, failure.message) +
                       waited_text();
            });
            log_.error(result.message);
            break;
        case Failure::Kind::failed:
        case Failure::Kind::out_of_memory:
            result.kind = StepResult::Kind::failed;
            both([&] {
                // The words for want of memory are the program's own: made again in the scope.
                return tr("%1 failed on %2: %3 The image is unchanged.")
                           .arg(message_label(process), name(),
                                failure.kind == Failure::Kind::out_of_memory ? out_of_memory_text()
                                                                             : failure.message) +
                       waited_text();
            });
            log_.error(result.message);
            break;
        }
    }
    emit step_finished(owner.data(), result);
    if (result.kind == StepResult::Kind::applied && separate && separate->has_value()) {
        // Last, when all that follows the step has heard of its end: the image may open in a
        // window that becomes the active one.
        emit part_taken_out(std::make_shared<RenderedDocument>(std::move(separate->value())), part);
    }
}

// --- Selection --------------------------------------------------------------------------------

bool ImageSession::has_selection_or_refuse(QObject* owner, const QString& refused) {
    if (document_.selection()) {
        return true;
    }
    refuse(owner, refused + QLatin1Char(' ') + tr("%1 has no selection.").arg(name()));
    return false;
}

bool ImageSession::change_document(QObject* owner, const QString& refused, const QString& text,
                                   const QString& done,
                                   std::function<void(Document&, const ExecutionContext&)> change,
                                   std::optional<LayerId> in_place, ChangeCompute compute,
                                   bool follows_device) {
    if (!may_start_step(owner, refused)) {
        return false;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    step_ = Step{owner, text, cancel, ++step_count_};
    step_->follows_device = follows_device;
    pause_preview_for_step();
    const QPointer<QObject> guarded_owner(owner);
    const ComputeChoice device = render_device();
    // A change on the CPU whose render needs no device (no adjustment layer) uses none.
    const bool keep_render = compute == ChangeCompute::keep_render;
    step_->device = keep_render || (compute == ChangeCompute::cpu && render_is_exact(document_))
                        ? ComputeDevices::cpu().name
                        : device.name;
    // A change that computes composites computes adjustment layers if the image has any.
    const bool composites = compute == ChangeCompute::render_device && !render_is_exact(document_);
    auto notes = std::make_shared<StepNotes>();
    // What the processes found (a layer of Pixel Math whose result leaves 0 to 1), in the order
    // they found it; read on the GUI thread only after the work has ended.
    auto findings = std::make_shared<std::vector<std::any>>();
    const TranslatedTexts translated;
    emit busy_changed(true);
    if (!follows_device) {
        emit step_started(owner, step_->text);
    }
    run_in_background<LayerRender>(
        pool_, this,
        [document = std::make_shared<Document>(document_), change = std::move(change), cancel,
         known = known_statistics_, gpu_index = device.gpu_index, accuracy = device.accuracy,
         devices = devices_, compute, composites, cautions = StepNotes::collector(notes),
         waiting = step_wait_reporter(step_->number),
         findings](const std::function<void(double)>& progress) mutable {
            const auto start = Clock::now();
            ExecutionContext base;
            base.cancel = cancel.get();
            base.progress = progress;
            base.waiting = waiting;
            // What the processes of adjustment layers measured is not repeated at every render;
            // what a user should not miss is.
            base.cautions = cautions;
            base.findings = [findings,
                             mutex = std::make_shared<std::mutex>()](const std::any& found) {
                const std::lock_guard lock(*mutex);
                findings->push_back(found);
            };
            LayerRender result;
            if (compute == ChangeCompute::keep_render) {
                // Even with a zero cache budget the session still holds the displayed image.
                if (base.cancel_requested()) {
                    throw ProcessCancelled();
                }
                change(*document, base);
                if (base.cancel_requested()) {
                    throw ProcessCancelled();
                }
                result.rendered.document = std::move(document);
                result.rendered.rendition.seconds = seconds_since(start);
                return result;
            }
            // Where the processes computed, such as that of an adjustment layer that left the
            // device for want of its memory.
            GpuUse use;
            result.fallback = run_on_device(
                gpu_index, accuracy, *devices, base, [&](const ExecutionContext& given) {
                    ExecutionContext context = given;
                    if (context.gpu.device != nullptr) {
                        context.gpu.use = &use;
                    }
                    // On the device the change goes to a copy, so that the CPU starts from the
                    // document as it was if the device fails.
                    std::shared_ptr<Document> work = context.gpu.device != nullptr
                                                         ? std::make_shared<Document>(*document)
                                                         : document;
                    ExecutionContext changing = context.part(0.0, process_share);
                    if (compute == ChangeCompute::cpu) {
                        changing.gpu = {};
                    }
                    change(*work, changing);
                    Rendition rendition =
                        render_document(*work, context.part(process_share, 1.0), known);
                    result.processed =
                        composites || work->last_render_statistics().processed_layers > 0;
                    result.rendered = RenderedDocument{std::move(work), std::move(rendition)};
                });
            result.rendered.rendition.seconds = seconds_since(start);
            result.computed = ComputedOn::of(use);
            return result;
        },
        [this, guarded_owner, done, text, in_place, device, notes, findings, keep_render,
         before = document_.history_position()](Outcome<LayerRender> outcome) {
            StepResult result;
            const bool english = wants_source_texts(guarded_owner.data());
            if (auto* rendered = std::get_if<LayerRender>(&outcome)) {
                RenderedDocument* changed = &rendered->rendered;
                const double seconds = changed->rendition.seconds;
                QString took;
                {
                    const SourceTexts texts(english);
                    // Where the step ran, when it computed an adjustment layer: "0.12 s on CPU",
                    // also where a layer's process left the device by itself (for want of its
                    // memory).
                    const QString where = rendered->fallback
                                              ? ComputeDevices::cpu().name
                                              : computed_where(device.name, rendered->computed);
                    took = rendered->processed ? tr("%1 s on %2").arg(seconds_text(seconds), where)
                                               : tr("%1 s").arg(seconds_text(seconds));
                }
                // A wait for memory of the GPU device that other runs of the program held.
                if (step_ && step_->waited && step_->waited->device_memory) {
                    result.waited = step_->waited;
                }
                if (keep_render) {
                    changed->rendition.image = image_.image;
                    changed->rendition.statistics = image_.statistics;
                    changed->rendition.selection = image_.selection;
                    changed->rendition.mask = image_.mask;
                    changed->rendition.variant = image_.variant;
                }
                adopt(std::move(*changed), in_place ? Adoption::in_place : Adoption::new_step);
                if (!keep_render) {
                    requested_fast_ = asks_fast_variants(device.gpu_index, device.accuracy);
                }
                // The step has ended before the preview starts again (request_passes).
                step_.reset();
                restart_preview();
                emit busy_changed(false);
                emit shown_changed();
                result.kind = StepResult::Kind::applied;
                const std::size_t position = document_.history_position();
                if (in_place) {
                    result.layer = in_place;
                } else if (position > 0) {
                    if (const auto& target = document_.history()[position - 1].target) {
                        result.layer = target->layer;
                    }
                }
                // The findings of the layer changed; the layers above it, which the render
                // computed again, say nothing of theirs (LayerFindings).
                std::vector<std::string> others;
                for (std::any& found : *findings) {
                    const auto* of_layer = std::any_cast<LayerFindings>(&found);
                    if (of_layer == nullptr) {
                        result.findings = std::move(found);
                    } else if (of_layer->layer == result.layer) {
                        result.findings = of_layer->found;
                    } else if (const auto* range =
                                   std::any_cast<std::shared_ptr<const SampleRangeFindings>>(
                                       &of_layer->found);
                               range != nullptr && *range != nullptr) {
                        others.insert(others.end(), (*range)->warnings.begin(),
                                      (*range)->warnings.end());
                    }
                }
                // A change that continued the last step (ParameterEdit::continue_step) added
                // none: the console has that step's line already. One that took the step back
                // says so.
                bool logged = true;
                const SourceTexts texts(english);
                if (done.isEmpty() && position < before) {
                    result.message =
                        tr("%1: %2, back to what it was (%3).").arg(name(), text, took);
                } else if (done.isEmpty() && position > 0) {
                    result.message =
                        tr("%1: %2 (%3).")
                            .arg(name(), step_description(document_, position - 1), took);
                    logged = position > before;
                } else {
                    result.message = tr("%1 in %2.").arg(done, took);
                }
                if (result.waited) {
                    result.message +=
                        device_memory_wait_text(seconds_text(result.waited->total_seconds));
                }
                if (logged) {
                    log_.info(result.message);
                }
                // Also for a step that continued an editing run, whose line is there already.
                if (!keep_render) {
                    report_render_fallback(device.name, rendered->fallback,
                                           worked_on_device(device, rendered->fallback, document_));
                }
                // What a process said about its run, such as that it ran on the processor.
                for (const std::string& note : notes->texts) {
                    if (std::find(others.begin(), others.end(), note) == others.end()) {
                        log_.warning(to_qstring(note));
                    }
                }
            } else {
                end_failed_step();
                emit busy_changed(false);
                const SourceTexts texts(english);
                const Failure& failure = std::get<Failure>(outcome);
                if (failure.kind == Failure::Kind::cancelled) {
                    result.kind = StepResult::Kind::cancelled;
                    result.message = tr("%1 was cancelled. The image is unchanged.").arg(text);
                    log_.info(result.message);
                } else {
                    result.kind = StepResult::Kind::failed;
                    result.message = tr("%1 failed: %2 The image is unchanged.")
                                         .arg(text, failure_message(failure));
                    log_.error(result.message);
                }
            }
            emit step_finished(guarded_owner.data(), result);
        },
        [this, guarded_owner, number = step_->number](double fraction) {
            note_progress(number, fraction);
            emit step_progress(guarded_owner.data(), fraction);
        });
    return true;
}

bool ImageSession::invert_selection(QObject* owner) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not inverted.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Inverting the selection of %1").arg(name()),
                           tr("The selection of %1 was inverted").arg(name()),
                           [](Document& document, const ExecutionContext& /*context*/) {
                               document.invert_selection();
                           });
}

bool ImageSession::clear_selection(QObject* owner) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not cleared.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Clearing the selection of %1").arg(name()),
                           tr("The selection of %1 was cleared").arg(name()),
                           [](Document& document, const ExecutionContext& /*context*/) {
                               document.clear_selection();
                           });
}

bool ImageSession::set_selection_enabled(QObject* owner, bool enabled) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = enabled ? tr("The selection of %1 was not switched on.").arg(name())
                                    : tr("The selection of %1 was not switched off.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    if (document_.selection()->enabled() == enabled) {
        refuse(owner, enabled ? tr("The selection of %1 is on already.").arg(name())
                              : tr("The selection of %1 is off already.").arg(name()));
        return false;
    }
    return change_document(
        owner, refused,
        enabled ? tr("Switching on the selection of %1").arg(name())
                : tr("Switching off the selection of %1").arg(name()),
        enabled ? tr("The selection of %1 was switched on: processes act through it").arg(name())
                : tr("The selection of %1 was switched off: processes act everywhere").arg(name()),
        [enabled](Document& document, const ExecutionContext& /*context*/) {
            document.set_selection_enabled(enabled);
        });
}

bool ImageSession::feather_selection(QObject* owner, double radius) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not feathered.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Feathering the selection of %1").arg(name()),
                           tr("The selection of %1 was feathered by %2 px").arg(name()).arg(radius),
                           [radius](Document& document, const ExecutionContext& context) {
                               document.feather_selection(radius, context);
                           });
}

bool ImageSession::grow_selection(QObject* owner, double radius) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not grown.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Growing the selection of %1").arg(name()),
                           tr("The selection of %1 was grown by %2 px").arg(name()).arg(radius),
                           [radius](Document& document, const ExecutionContext& context) {
                               document.grow_selection(radius, context);
                           });
}

bool ImageSession::shrink_selection(QObject* owner, double radius) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not shrunk.").arg(name());
    if (!has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Shrinking the selection of %1").arg(name()),
                           tr("The selection of %1 was shrunk by %2 px").arg(name()).arg(radius),
                           [radius](Document& document, const ExecutionContext& context) {
                               document.shrink_selection(radius, context);
                           });
}

bool ImageSession::set_selection_from_image(QObject* owner, std::shared_ptr<const Image> image,
                                            const QString& source) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not set.").arg(name());
    if (!image) {
        refuse(owner, refused + QLatin1Char(' ') + tr("%1 has no image to take.").arg(source));
        return false;
    }
    if (const QString problem = selection_from_image_problem(document_, name(), *image, source);
        !problem.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + problem);
        return false;
    }
    // The engine's descriptions are English, as for every step.
    std::string description = "Set the selection from '" + source.toStdString() + "'";
    return change_document(owner, refused,
                           tr("Setting the selection of %1 from %2").arg(name(), source),
                           tr("The selection of %1 was set from %2").arg(name(), source),
                           [image = std::move(image), description = std::move(description)](
                               Document& document, const ExecutionContext& context) {
                               document.set_selection(grey_weights(*image, context), description);
                           });
}

bool ImageSession::select_shape(QObject* owner, const SelectionShape& shape, double feather,
                                SelectionCombination combination) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not changed.").arg(name());
    if (const auto problem = shape_problem(shape)) {
        refuse(owner, refused + QLatin1Char(' ') + QString::fromStdString(*problem));
        return false;
    }
    const QString what = shape.kind == ShapeKind::rectangle ? tr("a rectangle")
                         : shape.kind == ShapeKind::ellipse ? tr("an ellipse")
                         : shape.kind == ShapeKind::polygon ? tr("a polygon")
                                                            : tr("a lasso shape");
    return change_document(
        owner, refused, tr("Selecting %1 in %2").arg(what, name()),
        tr("The selection of %1 was made with %2").arg(name(), what),
        [shape, feather, combination](Document& document, const ExecutionContext& context) {
            document.select_shape(shape, feather, combination, context);
        });
}

// --- Painting ---------------------------------------------------------------------------------

bool ImageSession::may_paint(QObject* owner, bool erase) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = erase ? tr("Nothing was erased in %1.").arg(name())
                                  : tr("Nothing was painted in %1.").arg(name());
    if (!may_start_step(owner, refused)) {
        return false;
    }
    if (const QString problem = paint_problem(document_, erase); !problem.isEmpty()) {
        refuse(owner, problem);
        return false;
    }
    return true;
}

bool ImageSession::paint_stroke(QObject* owner, const BrushStroke& stroke, bool erase,
                                std::vector<double> paint) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_paint(owner, erase)) {
        return false;
    }
    if (const auto problem = brush_stroke_problem(stroke)) {
        refuse(owner, QString::fromStdString(*problem));
        return false;
    }
    const Target target = paint_target(document_);
    const QString layer = to_qstring(document_.layer(target.layer).name());
    const QString where =
        target.part == TargetPart::mask ? tr("the mask of '%1'").arg(layer) : tr("'%1'").arg(layer);
    return change_document(
        owner,
        erase ? tr("Nothing was erased in %1.").arg(name())
              : tr("Nothing was painted in %1.").arg(name()),
        erase ? tr("Erasing on %1 in %2").arg(where, name())
              : tr("Painting on %1 in %2").arg(where, name()),
        QString(),
        [stroke, erase, target, paint = std::move(paint)](Document& document,
                                                          const ExecutionContext& context) {
            const bool painted = erase ? document.erase_stroke(stroke, target, context)
                                       : document.paint_stroke(stroke, paint, target, context);
            if (!painted) {
                // The engine's messages are English, as are those of every step.
                throw DocumentError("The stroke covers no pixel of the image that the selection "
                                    "lets it change.");
            }
        });
}

bool ImageSession::may_clone(QObject* owner, bool has_source, CloneMode mode) {
    const SourceTexts english(wants_source_texts(owner));
    if (!has_source && mode != CloneMode::spot_heal) {
        refuse(owner,
               mode == CloneMode::heal
                   ? tr("Ctrl+click a clean area to set the source for the healing brush.")
                   : tr("The clone stamp has no source yet: Ctrl+click on the image where it "
                        "should take the pixels from."));
        return false;
    }
    if (!may_start_step(owner, (mode != CloneMode::copy ? tr("Nothing was healed in %1.")
                                                        : tr("Nothing was cloned in %1."))
                                   .arg(name()))) {
        return false;
    }
    if (const QString problem = clone_problem(document_, mode); !problem.isEmpty()) {
        refuse(owner, problem);
        return false;
    }
    return true;
}

bool ImageSession::clone_stroke(QObject* owner, const BrushStroke& stroke, PixelOffset offset,
                                CloneSource source, CloneMode mode) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_clone(owner, true, mode)) {
        return false;
    }
    if (const auto problem = brush_stroke_problem(stroke)) {
        refuse(owner, QString::fromStdString(*problem));
        return false;
    }
    const Target target = paint_target(document_);
    const QString layer = to_qstring(document_.layer(target.layer).name());
    return change_document(
        owner,
        (mode != CloneMode::copy ? tr("Nothing was healed in %1.")
                                 : tr("Nothing was cloned in %1."))
            .arg(name()),
        (mode != CloneMode::copy ? tr("Healing on '%1' in %2") : tr("Cloning on '%1' in %2"))
            .arg(layer, name()),
        QString(),
        [stroke, offset, source, target, mode](Document& document,
                                               const ExecutionContext& context) {
            if (!document.clone_stroke(stroke, offset, source, target, context, mode)) {
                if (mode == CloneMode::spot_heal) {
                    throw DocumentError("No selected pixel could be repaired. Cover the defect "
                                        "and leave some nearby texture outside the stroke.");
                }
                // The engine's messages are English, as are those of every step.
                throw DocumentError("The stroke covers no pixel of the image that the selection "
                                    "lets it change and whose source lies in the image.");
            }
        });
}

// --- Layers -----------------------------------------------------------------------------------

QString ImageSession::layer_text(LayerId layer) const {
    return tr("'%1' in %2").arg(to_qstring(document_.layer(layer).name()), name());
}

bool ImageSession::has_layer_or_refuse(QObject* owner, LayerId layer, const QString& refused) {
    if (document_.contains(layer)) {
        return true;
    }
    refuse(owner, refused + QLatin1Char(' ') + tr("%1 has no such layer any more.").arg(name()));
    return false;
}

bool ImageSession::add_pixel_layer(QObject* owner, bool from_composite) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer was added to %1.").arg(name());
    // Above the active layer, as the engine places nothing by itself.
    const std::size_t position = document_.position_of(document_.active_layer()) + 1;
    std::string layer_name;
    {
        // A name in the document, as the program gives it, also for an MCP call.
        const TranslatedTexts translated;
        layer_name =
            new_layer_name(document_, from_composite ? tr("Composite") : tr("Layer")).toStdString();
    }
    return change_document(
        owner, refused, tr("Adding a layer to %1").arg(name()), QString(),
        [from_composite, layer_name = std::move(layer_name),
         position](Document& document, const ExecutionContext& context) {
            Image pixels = from_composite
                               ? document.flattened_image(context)
                               : Image(document.width(), document.height(), document.channels());
            document.add_pixel_layer(std::move(pixels), layer_name, position);
        },
        std::nullopt, from_composite ? ChangeCompute::render_device : ChangeCompute::cpu);
}

bool ImageSession::add_layer_from_image(QObject* owner, std::shared_ptr<const Image> image,
                                        const ImageMetadata& source_metadata, const QString& source,
                                        const QString& name, BlendMode mode, double opacity,
                                        bool clipped) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer was added to %1.").arg(this->name());
    if (!image) {
        refuse(owner, refused + QLatin1Char(' ') + tr("%1 has no image to take.").arg(source));
        return false;
    }
    if (const QString problem =
            layer_from_image_problem(document_, this->name(), *image, source_metadata, source);
        !problem.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + problem);
        return false;
    }
    if (!(opacity >= 0.0 && opacity <= 1.0)) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The opacity must be a number from 0 to 1, not %1.").arg(opacity));
        return false;
    }
    if (blend_mode_name(mode).empty()) {
        refuse(owner, refused + QLatin1Char(' ') + tr("There is no such blend mode."));
        return false;
    }
    // Above the active layer, as every new layer.
    const std::size_t position = document_.position_of(document_.active_layer()) + 1;
    std::string layer_name =
        (name.trimmed().isEmpty() ? new_layer_name(document_, source) : name.trimmed())
            .toStdString();
    NewPixelLayer settings{
        .blend_mode = mode, .opacity = opacity, .source = source.toStdString(), .clipped = clipped};
    return change_document(
        owner, refused, tr("Adding a layer from %1 to %2").arg(source, this->name()), QString(),
        [image = std::move(image), layer_name = std::move(layer_name), position,
         settings = std::move(settings)](Document& document, const ExecutionContext& context) {
            // The layer holds samples of its own, in the document's channels; what becomes of
            // the other image afterwards does not reach it. The image has the document's size
            // here (layer_from_image_problem), so nothing is placed or masked.
            document.add_image_layer(*image, layer_name, position, settings, context);
        });
}

QString ImageSession::adjustment_layer_problem(const Process& process,
                                               const ParameterSet& given) const {
    const QString refused =
        tr("No adjustment layer of %1 was added to %2.").arg(message_label(process), this->name());
    // A layer of Annotation keeps the objects of the picture (object_catalogue_panel.h).
    ParameterSet parameters = given;
    try {
        parameters = with_field_objects(process, given, document_.metadata(), document_.width(),
                                        document_.height());
    } catch (const std::exception& error) {
        return refused + QLatin1Char(' ') + to_qstring(error.what());
    }
    if (process.declaration().every_layer) {
        return refused + QLatin1Char(' ') +
               tr("%1 cannot be an adjustment layer: it acts on the pixels of every layer.")
                   .arg(message_label(process));
    }
    if (!suits_adjustment_layer(process.declaration())) {
        return refused + QLatin1Char(' ') +
               tr("%1 cannot be an adjustment layer: only processes that keep the "
                  "image size, give the same result every time, make no selection "
                  "and run no external program can.")
                   .arg(message_label(process));
    }
    if (const auto problem = process.check_for(
            parameters, {document_.width(), document_.height(), document_.channels()})) {
        return refused + QLatin1Char(' ') + to_qstring(*problem);
    }
    if (process.needs_images(parameters)) {
        // A process that can be a layer without other images (Pixel Math) reads one here.
        return refused + QLatin1Char(' ') +
               tr("An adjustment layer cannot read another image, which may change "
                  "or be closed; these settings read %1.")
                   .arg(to_qstring(process.images_read(parameters).front()));
    }
    return {};
}

bool ImageSession::add_adjustment_layer(QObject* owner, const Process& process,
                                        const ParameterSet& given, const QString& name,
                                        bool clipped) {
    const SourceTexts english(wants_source_texts(owner));
    // The label names the layer (a name in the document, in the user's language also for an
    // MCP call); the messages take message_label.
    const QString label = to_qstring(process.declaration().label);
    const QString refused =
        tr("No adjustment layer of %1 was added to %2.").arg(message_label(process), this->name());
    if (const QString problem = adjustment_layer_problem(process, given); !problem.isEmpty()) {
        refuse(owner, problem);
        return false;
    }
    // A layer of Annotation keeps the objects of the picture (object_catalogue_panel.h).
    const ParameterSet parameters = with_field_objects(process, given, document_.metadata(),
                                                       document_.width(), document_.height());
    const std::size_t position = document_.position_of(document_.active_layer()) + 1;
    std::string layer_name =
        (name.trimmed().isEmpty() ? new_layer_name(document_, label) : name.trimmed())
            .toStdString();
    return change_document(
        owner, refused,
        tr("Adding the adjustment layer %1 to %2").arg(message_label(process), this->name()),
        QString(),
        [process = &process, parameters, layer_name = std::move(layer_name), position,
         clipped](Document& document, const ExecutionContext& context) {
            const bool calibrated = holds_flux_scale(document.metadata());
            // A selection says where the layer acts: it becomes the mask of the layer.
            document.add_adjustment_layer(*process, parameters, layer_name, position, clipped,
                                          true);
            report_flux_scale_removed(calibrated, document.metadata(), process->declaration().label,
                                      context);
        });
}

bool ImageSession::remove_layer(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was removed.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    const bool group = document_.layer(layer).kind() == LayerKind::group;
    if (removes_every_pixel_layer(document_, {layer})) {
        refuse(owner, refused + QLatin1Char(' ') +
                          (group ? tr("The group %1 holds every pixel layer, and an image needs "
                                      "one.")
                                       .arg(layer_text(layer))
                                 : tr("%1 is its only pixel layer, and an image needs one.")
                                       .arg(layer_text(layer))));
        return false;
    }
    return change_document(owner, refused,
                           group ? tr("Removing the group %1").arg(layer_text(layer))
                                 : tr("Removing the layer %1").arg(layer_text(layer)),
                           QString(),
                           [layer](Document& document, const ExecutionContext& /*context*/) {
                               document.remove_layer(layer);
                           });
}

bool ImageSession::duplicate_layer(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was duplicated.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    return change_document(owner, refused, tr("Duplicating the layer %1").arg(layer_text(layer)),
                           QString(),
                           [layer](Document& document, const ExecutionContext& /*context*/) {
                               static_cast<void>(document.duplicate_layer(layer));
                           });
}

bool ImageSession::rename_layer(QObject* owner, LayerId layer, const QString& name) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was renamed.").arg(this->name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + tr("A layer needs a name."));
        return false;
    }
    if (trimmed == to_qstring(document_.layer(layer).name())) {
        refuse(owner, tr("The layer %1 has that name already.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Renaming the layer %1").arg(layer_text(layer)), QString(),
        [layer, new_name = trimmed.toStdString()](Document& document,
                                                  const ExecutionContext& /*context*/) {
            document.rename_layer(layer, new_name);
        },
        std::nullopt, ChangeCompute::keep_render);
}

bool ImageSession::move_layer(QObject* owner, LayerId layer, LayerId group, std::size_t index) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was moved.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (group != LayerId{} && !has_layer_or_refuse(owner, group, refused)) {
        return false;
    }
    if (group != LayerId{} && document_.layer(group).kind() != LayerKind::group) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The layer %1 is not a group.").arg(layer_text(group)));
        return false;
    }
    for (LayerId inside = group; inside != LayerId{}; inside = document_.layer(inside).parent()) {
        if (inside == layer) {
            refuse(owner, refused + QLatin1Char(' ') +
                              tr("A group cannot go into itself or into a group in it."));
            return false;
        }
    }
    std::vector<LayerId> siblings = document_.children(group);
    std::erase(siblings, layer);
    if (index > siblings.size()) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("%1 has no such place in its stack of layers.").arg(name()));
        return false;
    }
    if (document_.layer(layer).parent() == group && index_in_group(document_, layer) == index) {
        refuse(owner, tr("The layer %1 is there already.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Moving the layer %1").arg(layer_text(layer)), QString(),
        [layer, group, index](Document& document, const ExecutionContext& /*context*/) {
            document.move_layer(layer, group, index);
        });
}

std::string ImageSession::new_group_name(const QString& name) const {
    // A name in the document, as the program gives it, also for an MCP call.
    const TranslatedTexts translated;
    return (name.trimmed().isEmpty() ? new_layer_name(document_, tr("Group")) : name.trimmed())
        .toStdString();
}

bool ImageSession::add_group(QObject* owner, const QString& name) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No group was added to %1.").arg(this->name());
    // Above the active layer, beside it, as new layers go.
    const std::size_t position = document_.position_of(document_.active_layer()) + 1;
    std::string group_name = new_group_name(name);
    return change_document(owner, refused, tr("Adding a group to %1").arg(this->name()), QString(),
                           [group_name = std::move(group_name),
                            position](Document& document, const ExecutionContext& /*context*/) {
                               static_cast<void>(document.add_group(group_name, position));
                           });
}

bool ImageSession::group_layer(QObject* owner, LayerId layer, const QString& name) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was grouped.").arg(this->name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    std::string group_name = new_group_name(name);
    return change_document(owner, refused, tr("Grouping the layer %1").arg(layer_text(layer)),
                           QString(),
                           [layer, group_name = std::move(group_name)](
                               Document& document, const ExecutionContext& /*context*/) {
                               static_cast<void>(document.group_layer(layer, group_name));
                           });
}

bool ImageSession::ungroup(QObject* owner, LayerId group) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No group of %1 was ungrouped.").arg(name());
    if (!has_layer_or_refuse(owner, group, refused)) {
        return false;
    }
    if (document_.layer(group).kind() != LayerKind::group) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The layer %1 is not a group.").arg(layer_text(group)));
        return false;
    }
    return change_document(owner, refused, tr("Ungrouping %1").arg(layer_text(group)), QString(),
                           [group](Document& document, const ExecutionContext& /*context*/) {
                               document.ungroup(group);
                           });
}

bool ImageSession::merge_group(QObject* owner, LayerId group) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No group of %1 was merged.").arg(name());
    if (!has_layer_or_refuse(owner, group, refused)) {
        return false;
    }
    if (document_.layer(group).kind() != LayerKind::group) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The layer %1 is not a group.").arg(layer_text(group)));
        return false;
    }
    if (document_.children(group).empty()) {
        refuse(owner,
               refused + QLatin1Char(' ') + tr("The group %1 is empty.").arg(layer_text(group)));
        return false;
    }
    return change_document(
        owner, refused, tr("Merging the group %1").arg(layer_text(group)), QString(),
        [group](Document& document, const ExecutionContext& context) {
            static_cast<void>(document.merge_group(group, context));
        },
        std::nullopt, ChangeCompute::render_device);
}

bool ImageSession::has_layers_or_refuse(QObject* owner, const std::vector<LayerId>& layers,
                                        const QString& refused) {
    return std::ranges::all_of(
        layers, [&](LayerId layer) { return has_layer_or_refuse(owner, layer, refused); });
}

bool ImageSession::remove_layers(QObject* owner, const std::vector<LayerId>& layers) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was removed.").arg(name());
    if (!has_layers_or_refuse(owner, layers, refused)) {
        return false;
    }
    if (removes_every_pixel_layer(document_, layers)) {
        refuse(owner,
               refused + QLatin1Char(' ') +
                   tr("The selected layers hold every pixel layer, and an image needs one."));
        return false;
    }
    return change_document(owner, refused,
                           tr("Removing %1 layers of %2").arg(layers.size()).arg(name()), QString(),
                           [layers](Document& document, const ExecutionContext& /*context*/) {
                               document.remove_layers(layers);
                           });
}

bool ImageSession::duplicate_layers(QObject* owner, const std::vector<LayerId>& layers) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was duplicated.").arg(name());
    if (!has_layers_or_refuse(owner, layers, refused)) {
        return false;
    }
    // The work names the copies; they are read on the GUI thread once it has ended.
    const auto copies = std::make_shared<std::vector<LayerId>>();
    if (!change_document(
            owner, refused, tr("Duplicating %1 layers of %2").arg(layers.size()).arg(name()),
            QString(), [layers, copies](Document& document, const ExecutionContext& /*context*/) {
                *copies = document.duplicate_layers(layers);
            })) {
        return false;
    }
    step_->selects = copies;
    return true;
}

bool ImageSession::group_layers(QObject* owner, const std::vector<LayerId>& layers,
                                const QString& name) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was grouped.").arg(this->name());
    if (!has_layers_or_refuse(owner, layers, refused)) {
        return false;
    }
    return change_document(owner, refused,
                           tr("Grouping %1 layers of %2").arg(layers.size()).arg(this->name()),
                           QString(),
                           [layers, group = new_group_name(name)](
                               Document& document, const ExecutionContext& /*context*/) {
                               static_cast<void>(document.group_layers(layers, group));
                           });
}

bool ImageSession::merge_layers(QObject* owner, const std::vector<LayerId>& layers) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layers of %1 were merged.").arg(name());
    if (!has_layers_or_refuse(owner, layers, refused)) {
        return false;
    }
    if (const auto problem = document_.merge_layers_problem(layers)) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
        return false;
    }
    return change_document(
        owner, refused, tr("Merging %1 layers of %2").arg(layers.size()).arg(name()), QString(),
        [layers](Document& document, const ExecutionContext& context) {
            static_cast<void>(document.merge_layers(layers, context));
        },
        std::nullopt, ChangeCompute::render_device);
}

bool ImageSession::set_layer_visible(QObject* owner, LayerId layer, bool visible) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = visible ? tr("No layer of %1 was shown.").arg(name())
                                    : tr("No layer of %1 was hidden.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (document_.layer(layer).visible() == visible) {
        refuse(owner, visible ? tr("The layer %1 is shown already.").arg(layer_text(layer))
                              : tr("The layer %1 is hidden already.").arg(layer_text(layer)));
        return false;
    }
    // Not a step: the history stays as it is, also the steps that can be redone.
    return change_document(
        owner, refused,
        visible ? tr("Showing the layer %1").arg(layer_text(layer))
                : tr("Hiding the layer %1").arg(layer_text(layer)),
        visible ? tr("The layer %1 was shown").arg(layer_text(layer))
                : tr("The layer %1 was hidden").arg(layer_text(layer)),
        [layer, visible](Document& document, const ExecutionContext& /*context*/) {
            document.set_layer_visible(layer, visible);
        },
        layer);
}

bool ImageSession::set_layer_mask_enabled(QObject* owner, LayerId layer, bool enabled) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = enabled ? tr("No mask of %1 was switched on.").arg(name())
                                    : tr("No mask of %1 was switched off.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    const Layer& found = document_.layer(layer);
    if (!found.mask()) {
        refuse(owner, tr("The layer %1 has no mask.").arg(layer_text(layer)));
        return false;
    }
    if (found.mask_enabled() == enabled) {
        refuse(
            owner,
            enabled
                ? tr("The mask of the layer %1 is switched on already.").arg(layer_text(layer))
                : tr("The mask of the layer %1 is switched off already.").arg(layer_text(layer)));
        return false;
    }
    // Not a step: the history stays as it is, also the steps that can be redone.
    return change_document(
        owner, refused,
        enabled ? tr("Switching on the mask of the layer %1").arg(layer_text(layer))
                : tr("Switching off the mask of the layer %1").arg(layer_text(layer)),
        enabled ? tr("The mask of the layer %1 was switched on").arg(layer_text(layer))
                : tr("The mask of the layer %1 was switched off").arg(layer_text(layer)),
        [layer, enabled](Document& document, const ExecutionContext& /*context*/) {
            document.set_layer_mask_enabled(layer, enabled);
        },
        layer);
}

bool ImageSession::set_layer_opacity(QObject* owner, LayerId layer, double opacity) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The opacity of no layer of %1 was changed.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (!(opacity >= 0.0 && opacity <= 1.0)) {
        refuse(owner, refused + QLatin1Char(' ') + tr("The opacity must be from 0 to 1."));
        return false;
    }
    if (document_.layer(layer).opacity() == opacity) {
        refuse(owner, tr("The layer %1 has that opacity already.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Changing the opacity of the layer %1").arg(layer_text(layer)),
        QString(), [layer, opacity](Document& document, const ExecutionContext& /*context*/) {
            document.set_layer_opacity(layer, opacity);
        });
}

bool ImageSession::set_layer_blend_mode(QObject* owner, LayerId layer, BlendMode mode) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The blend mode of no layer of %1 was changed.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (blend_mode_identifier(mode).empty()) {
        refuse(owner, refused + QLatin1Char(' ') + tr("There is no such blend mode."));
        return false;
    }
    if (document_.layer(layer).blend_mode() == mode) {
        refuse(owner, tr("The layer %1 has that blend mode already.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Changing the blend mode of the layer %1").arg(layer_text(layer)),
        QString(), [layer, mode](Document& document, const ExecutionContext& /*context*/) {
            document.set_layer_blend_mode(layer, mode);
        });
}

bool ImageSession::set_layer_clipped(QObject* owner, LayerId layer, bool clipped) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = clipped ? tr("No layer of %1 was clipped.").arg(name())
                                    : tr("No layer of %1 was released.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (document_.layer(layer).clipped() == clipped) {
        refuse(owner, clipped ? tr("The layer %1 is clipped already.").arg(layer_text(layer))
                              : tr("The layer %1 is not clipped.").arg(layer_text(layer)));
        return false;
    }
    if (clipped) {
        if (const std::optional<std::string> problem = document_.clip_problem(layer)) {
            refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
            return false;
        }
    }
    return change_document(
        owner, refused,
        clipped ? tr("Clipping the layer %1 to the layer below").arg(layer_text(layer))
                : tr("Releasing the layer %1 from the layer below").arg(layer_text(layer)),
        QString(), [layer, clipped](Document& document, const ExecutionContext& /*context*/) {
            document.set_layer_clipped(layer, clipped);
        });
}

bool ImageSession::add_layer_mask(QObject* owner, LayerId layer, bool from_selection) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 got a mask.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (from_selection && !has_selection_or_refuse(owner, refused)) {
        return false;
    }
    return change_document(
        owner, refused, tr("Adding a mask to the layer %1").arg(layer_text(layer)), QString(),
        [layer, from_selection](Document& document, const ExecutionContext& /*context*/) {
            if (from_selection) {
                document.set_layer_mask_from_selection(layer);
                return;
            }
            Image mask = Image::uninitialized(document.width(), document.height(), 1);
            std::fill(mask.samples().begin(), mask.samples().end(), 1.0F);
            document.set_layer_mask(layer, std::move(mask));
        });
}

bool ImageSession::set_mask_from_image(QObject* owner, LayerId layer,
                                       std::shared_ptr<const Image> image, const QString& source) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 got a mask.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (!image) {
        refuse(owner, refused + QLatin1Char(' ') + tr("%1 has no image to take.").arg(source));
        return false;
    }
    if (const QString problem = mask_from_image_problem(document_, name(), *image, source);
        !problem.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + problem);
        return false;
    }
    // The message is the step's description, which says whether a mask was replaced.
    return change_document(
        owner, refused, tr("Making a mask of the layer %1 from %2").arg(layer_text(layer), source),
        QString(),
        [layer, image = std::move(image),
         from = source.toStdString()](Document& document, const ExecutionContext& context) {
            // The grey of the image, as a selection from another image takes it.
            document.set_layer_mask(layer, grey_weights(*image, context), from);
        });
}

bool ImageSession::remove_layer_mask(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No mask of %1 was removed.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (!document_.layer(layer).mask()) {
        refuse(owner, tr("The layer %1 has no mask.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Removing the mask of the layer %1").arg(layer_text(layer)), QString(),
        [layer](Document& document, const ExecutionContext& /*context*/) {
            document.remove_layer_mask(layer);
        });
}

bool ImageSession::invert_layer_mask(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No mask of %1 was inverted.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (!document_.layer(layer).mask()) {
        refuse(owner, tr("The layer %1 has no mask.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Inverting the mask of the layer %1").arg(layer_text(layer)),
        tr("The mask of the layer %1 was inverted").arg(layer_text(layer)),
        [layer](Document& document, const ExecutionContext& /*context*/) {
            // Not a process: the selection, which limits where processes act, must not limit
            // this.
            const Image& mask = *document.layer(layer).mask();
            Image inverted = Image::uninitialized(mask.width(), mask.height(), 1);
            std::transform(mask.samples().begin(), mask.samples().end(), inverted.samples().begin(),
                           [](float m) { return 1.0F - m; });
            // Inverted, the mask stays switched as it was: set_layer_mask switches a new mask on.
            const bool enabled = document.layer(layer).mask_enabled();
            document.set_layer_mask(layer, std::move(inverted));
            document.set_layer_mask_enabled(layer, enabled);
        });
}

bool ImageSession::set_adjustment_parameters(QObject* owner, LayerId layer,
                                             const ParameterSet& given, ParameterEdit edit) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No adjustment layer of %1 was changed.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    const Layer& found = document_.layer(layer);
    if (found.kind() != LayerKind::adjustment || found.process() == nullptr) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The layer %1 is a pixel layer.").arg(layer_text(layer)));
        return false;
    }
    if (&given.declaration() != &found.process()->declaration()) {
        refuse(owner, refused + QLatin1Char(' ') +
                          tr("The settings are not those of %1, the process of the layer %2.")
                              .arg(message_label(*found.process()), layer_text(layer)));
        return false;
    }
    const starbench::ImageSize size{document_.width(), document_.height(), document_.channels()};
    if (const auto problem = found.process()->check_for(given, size)) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
        return false;
    }
    // A layer of Annotation keeps the objects of the catalogues it is set to draw
    // (object_catalogue_panel.h).
    ParameterSet parameters = given;
    try {
        parameters = with_field_objects(*found.process(), given, document_.metadata(),
                                        document_.width(), document_.height());
    } catch (const std::exception& error) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(error.what()));
        return false;
    }
    if (const auto problem = found.process()->check_for(parameters, size)) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
        return false;
    }
    if (found.parameters() && *found.parameters() == parameters) {
        refuse(owner, tr("The layer %1 has these settings already.").arg(layer_text(layer)));
        return false;
    }
    return change_document(
        owner, refused, tr("Changing the settings of the layer %1").arg(layer_text(layer)),
        QString(), [layer, parameters, edit](Document& document, const ExecutionContext& context) {
            const bool calibrated = holds_flux_scale(document.metadata());
            document.set_adjustment_parameters(layer, parameters, edit);
            report_flux_scale_removed(calibrated, document.metadata(),
                                      document.layer(layer).process()->declaration().label,
                                      context);
        });
}

bool ImageSession::flatten_adjustment_layer(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No adjustment layer of %1 was flattened.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (const auto problem = document_.flatten_problem(layer)) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
        return false;
    }
    return change_document(
        owner, refused, tr("Flattening the adjustment layer %1").arg(layer_text(layer)), QString(),
        [layer](Document& document, const ExecutionContext& context) {
            static_cast<void>(document.flatten_adjustment_layer(layer, context));
        },
        std::nullopt, ChangeCompute::render_device);
}

bool ImageSession::merge_down(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer of %1 was merged down.").arg(name());
    if (!has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (const auto problem = document_.merge_down_problem(layer)) {
        refuse(owner, refused + QLatin1Char(' ') + to_qstring(*problem));
        return false;
    }
    return change_document(
        owner, refused, tr("Merging down the layer %1").arg(layer_text(layer)), QString(),
        [layer](Document& document, const ExecutionContext& context) {
            static_cast<void>(document.merge_down(layer, context));
        },
        std::nullopt, ChangeCompute::render_device);
}

bool ImageSession::flatten_image(QObject* owner) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("%1 was not flattened.").arg(name());
    if (document_.layer_count() == 1 && !saving_flattens(document_) &&
        document_.layer_at(0).blend_mode() == BlendMode::normal) {
        refuse(owner, tr("%1 is a single layer already.").arg(name()));
        return false;
    }
    return change_document(
        owner, refused, tr("Flattening %1").arg(name()), QString(),
        [shown = image_.image](Document& document, const ExecutionContext& context) {
            static_cast<void>(document.flatten_image(context, shown));
        },
        std::nullopt, ChangeCompute::cpu);
}

bool ImageSession::set_active_layer(QObject* owner, LayerId layer, bool mask) {
    return choose_layers(owner, {layer}, layer, mask);
}

std::vector<LayerId> ImageSession::selected_layers() const {
    const LayerId active = document_.active_layer();
    const auto kept = selections_.find(document_.history_position());
    if (kept == selections_.end() ||
        std::ranges::find(kept->second, active) == kept->second.end()) {
        return {active};
    }
    std::vector<LayerId> selected = document_.layer_ids();
    std::erase_if(selected, [&kept](LayerId layer) {
        return std::ranges::find(kept->second, layer) == kept->second.end();
    });
    return selected;
}

void ImageSession::keep_selected(const std::vector<LayerId>& layers) {
    if (layers.size() > 1) {
        selections_[document_.history_position()] = layers;
    } else {
        selections_.erase(document_.history_position());
    }
}

bool ImageSession::select_layers(QObject* owner, const std::vector<LayerId>& layers,
                                 LayerId active) {
    const bool stays = document_.active_layer() == active;
    return choose_layers(owner, layers, active, stays && document_.mask_selected());
}

bool ImageSession::choose_layers(QObject* owner, const std::vector<LayerId>& together,
                                 LayerId layer, bool mask) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No other layer of %1 was chosen.").arg(name());
    // Which layers are selected with the active one changes nothing that a running step works on.
    const bool stays = document_.active_layer() == layer && document_.mask_selected() == mask;
    if ((!stays && !may_start_step(owner, refused)) ||
        !has_layer_or_refuse(owner, layer, refused) ||
        !has_layers_or_refuse(owner, together, refused)) {
        return false;
    }
    if (mask && !document_.layer(layer).mask()) {
        refuse(owner, tr("The layer %1 has no mask.").arg(layer_text(layer)));
        return false;
    }
    // What follows the choice is shown in the windows.
    const TranslatedTexts translated;
    const std::vector<LayerId> before = selected_layers();
    keep_selected(together);
    if (stays) {
        if (selected_layers() != before) {
            emit selected_layers_changed();
        }
        return true;
    }
    document_.set_active_layer(layer, mask);
    restored_variant_revision_.reset();
    // A kept preview result was computed for the choice before.
    drop_kept_preview();
    // A preview of a process acts on the target, which has changed; the preview of an
    // adjustment layer does not depend on it.
    if (preview_request_ && !preview_request_->adjustment) {
        restart_preview();
        emit shown_changed();
    }
    emit active_layer_changed();
    return true;
}

// --- Undo and redo ----------------------------------------------------------------------------

std::optional<QString> ImageSession::undo_description() const {
    if (!document_.can_undo()) {
        return std::nullopt;
    }
    return step_description(document_, document_.history_position() - 1);
}

std::optional<QString> ImageSession::redo_description() const {
    if (!document_.can_redo()) {
        return std::nullopt;
    }
    return step_description(document_, document_.history_position());
}

std::vector<bool> reachable_states(const Document& document) {
    const std::size_t size = document.history().size();
    std::vector<bool> reachable(size + 1, false);
    for (std::size_t position = 0; position <= size; ++position) {
        reachable[position] = document.can_move_to(position);
    }
    return reachable;
}

QString ImageSession::undo_limit_text() const {
    if (document_.history_position() == 0 || document_.can_undo()) {
        return {};
    }
    return tr("The earlier steps of %1 cannot be undone any more: the history dropped them to "
              "stay within its memory budget, and could neither recompute them nor keep them in "
              "its folder.")
        .arg(name());
}

QString history_move_text(bool back, const QString& description, const StateInfo& state) {
    switch (state.location) {
    case StateLocation::disk:
        return (back ? Texts::tr("undoing %1, reading it back from disk (%2 MB)")
                     : Texts::tr("redoing %1, reading it back from disk (%2 MB)"))
            .arg(description)
            .arg(static_cast<double>(state.disk_bytes) / 1e6, 0, 'f', 0);
    case StateLocation::recomputed:
        // The time of the steps when they ran; reading, checking and rendering come on top.
        return (back ? Texts::tr(
                           "undoing %1, recomputing it from steps that took %2 s when they ran")
                     : Texts::tr(
                           "redoing %1, recomputing it from steps that took %2 s when they ran"))
            .arg(description)
            .arg(state.recompute_seconds, 0, 'f', 1);
    case StateLocation::memory:
    case StateLocation::unavailable:
        break;
    }
    return back ? Texts::tr("undoing %1").arg(description)
                : Texts::tr("redoing %1").arg(description);
}

QString history_jump_text(bool back, std::size_t steps, const QString& target,
                          const StateInfo& state) {
    // A move spans two steps or more (one step is undo or redo): the English text is plural.
    QString result =
        back ? Texts::tr("going back %n steps to %1", nullptr, static_cast<int>(steps)).arg(target)
             : Texts::tr("going forward %n steps to %1", nullptr, static_cast<int>(steps))
                   .arg(target);
    const std::size_t disk_bytes = state.disk_bytes;
    const double recompute_seconds =
        state.location == StateLocation::recomputed ? state.recompute_seconds : 0.0;
    const QString megabytes = QString::number(static_cast<double>(disk_bytes) / 1e6, 'f', 0);
    const QString seconds = QString::number(recompute_seconds, 'f', 1);
    // The time of the steps when they ran; reading, checking and rendering come on top.
    if (disk_bytes > 0 && recompute_seconds > 0.0) {
        result +=
            Texts::tr(", reading %1 MB back from disk and recomputing steps that took %2 s when "
                      "they ran")
                .arg(megabytes, seconds);
    } else if (disk_bytes > 0) {
        result += Texts::tr(", reading %1 MB back from disk").arg(megabytes);
    } else if (state.location == StateLocation::recomputed) {
        result += Texts::tr(", recomputing steps that took %1 s when they ran").arg(seconds);
    }
    return result;
}

bool ImageSession::undo(QObject* owner) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_start_step(owner, tr("Nothing was undone in %1.").arg(name()))) {
        return false;
    }
    if (!undo_description()) {
        const QString reason = undo_limit_text();
        refuse(owner,
               reason.isEmpty() ? tr("There is nothing to undo in %1.").arg(name()) : reason);
        return false;
    }
    start_move(owner, document_.history_position() - 1);
    return true;
}

bool ImageSession::redo(QObject* owner) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_start_step(owner, tr("Nothing was redone in %1.").arg(name()))) {
        return false;
    }
    if (!redo_description()) {
        refuse(owner, tr("There is nothing to redo in %1.").arg(name()));
        return false;
    }
    start_move(owner, document_.history_position() + 1);
    return true;
}

bool ImageSession::move_to(QObject* owner, std::size_t position) {
    const SourceTexts english(wants_source_texts(owner));
    const std::size_t current = document_.history_position();
    if (position == current) {
        return false;
    }
    if (position + 1 == current) {
        return undo(owner);
    }
    if (position == current + 1) {
        return redo(owner);
    }
    if (!may_start_step(owner, tr("%1 did not move in its history.").arg(name()))) {
        return false;
    }
    if (position > document_.history().size()) {
        refuse(owner, tr("The history of %1 has no such state.").arg(name()));
        return false;
    }
    if (!document_.can_move_to(position)) {
        refuse(owner, tr("That state of %1 cannot be restored any more: the history dropped it to "
                         "stay within its memory budget, and could neither recompute it nor keep "
                         "it in its folder.")
                          .arg(name()));
        return false;
    }
    start_move(owner, position);
    return true;
}

void ImageSession::refuse(QObject* owner, const QString& reason) {
    log_.warning(reason);
    emit step_refused(owner, reason);
}

QString ImageSession::state_text(std::size_t position) const {
    if (position == 0) {
        if (history_copied_) {
            return tr("the first state of its history");
        }
        return copied_from().isEmpty() ? tr("the state it was opened in")
                                       : tr("the state it was copied in");
    }
    return tr("the state after %1").arg(step_description(document_, position - 1));
}

void ImageSession::start_move(QObject* owner, std::size_t position) {
    const std::size_t from = document_.history_position();
    const bool back = position < from;
    const std::size_t count = back ? from - position : position - from;
    // What restoring the state costs: only that state is restored, whatever lies between.
    // Cheap; it never touches the disk.
    const StateInfo state = document_.state_info(position);
    const bool restores = state.location != StateLocation::memory;
    // One step names the step it undoes or redoes; more steps name the state they go to.
    const QString description =
        count == 1 ? step_description(document_, back ? position : from) : state_text(position);
    const auto running_text = [back, count, description, state](bool with_cost) {
        const StateInfo cost = with_cost ? state : StateInfo{};
        return count == 1 ? history_move_text(back, description, cost)
                          : history_jump_text(back, count, description, cost);
    };
    // Statistics of the state's render measured before, if the session knows them.
    std::shared_ptr<const Statistics> of_state;
    if (const auto known = state_statistics_.find(position); known != state_statistics_.end()) {
        of_state = known->second;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    step_ = Step{owner, running_text(false), cancel, ++step_count_};
    if (restores) {
        // Said when it takes longer than a moment.
        QTimer::singleShot(status_delay_, this,
                           [this, number = step_->number, text = running_text(true)] {
                               if (step_ && step_->number == number) {
                                   step_->text = text;
                                   emit step_text_changed(step_->owner.data(), step_->text);
                               }
                           });
    }
    const QPointer<QObject> guarded_owner(owner);
    const ComputeChoice device = render_device();
    step_->device = device.name;
    pause_preview_for_step();
    auto notes = std::make_shared<StepNotes>();
    const TranslatedTexts translated;
    emit busy_changed(true);
    emit step_started(owner, step_->text);
    run_in_background<LayerRender>(
        pool_, this,
        [document = std::make_shared<Document>(document_), position, known = known_statistics_,
         of_state, cancel, restores, gpu_index = device.gpu_index, accuracy = device.accuracy,
         devices = devices_, cautions = StepNotes::collector(notes),
         waiting = step_wait_reporter(step_->number)](
            const std::function<void(double)>& progress) mutable {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            context.cautions = cautions;
            context.waiting = waiting;
            // Restoring the state takes the first half of the progress when it reads or
            // recomputes images; rendering takes the rest. The move restores the state exactly
            // or throws; the copy is dropped then. It recomputes on the CPU only (history.h).
            const double restored = restores ? 0.5 : 0.0;
            document->move_to(position, context.part(0.0, restored));
            // A render that fails leaves the document as it is, so the CPU renders it again.
            LayerRender result;
            result.fallback =
                run_on_device(gpu_index, accuracy, *devices, context.part(restored, 1.0),
                              [&](const ExecutionContext& on) {
                                  result.rendered.rendition =
                                      render_document(*document, on, known, of_state);
                              });
            result.rendered.document = std::move(document);
            return result;
        },
        [this, guarded_owner, from, position, description, device,
         notes](Outcome<LayerRender> outcome) {
            if (auto* rendered = std::get_if<LayerRender>(&outcome)) {
                const std::optional<std::string> fallback = rendered->fallback;
                const bool worked =
                    worked_on_device(device, fallback, *rendered->rendered.document);
                requested_fast_ = asks_fast_variants(device.gpu_index, device.accuracy);
                move_done(guarded_owner, from, position, description,
                          Outcome<RenderedDocument>(std::move(rendered->rendered)));
                report_render_fallback(device.name, fallback, worked);
                for (const std::string& note : notes->texts) {
                    log_.warning(to_qstring(note));
                }
                return;
            }
            move_done(guarded_owner, from, position, description,
                      Outcome<RenderedDocument>(std::get<Failure>(std::move(outcome))));
        },
        [this, guarded_owner, number = step_->number](double fraction) {
            note_progress(number, fraction);
            emit step_progress(guarded_owner.data(), fraction);
        });
}

void ImageSession::move_done(const QPointer<QObject>& owner, std::size_t from, std::size_t to,
                             const QString& description, Outcome<RenderedDocument> outcome) {
    const bool back = to < from;
    const std::size_t count = back ? from - to : to - from;
    const int n = static_cast<int>(count);
    StepResult result;
    if (auto* changed = std::get_if<RenderedDocument>(&outcome)) {
        adopt(std::move(*changed), Adoption::move);
        // The step has ended before the preview starts again (request_passes).
        step_.reset();
        restart_preview();
        emit busy_changed(false);
        emit shown_changed();
        // Before the stretch that switched the display stretch off it is on again, from that
        // stretch on off again (set_display_stretch_switch).
        const std::optional<bool> display_stretch = follow_stretch_in_history();
        const SourceTexts english(wants_source_texts(owner.data()));
        if (count == 1) {
            result.kind = back ? StepResult::Kind::undone : StepResult::Kind::redone;
            result.message = back ? tr("%1 was undone in %2.").arg(description, name())
                                  : tr("%1 was redone in %2.").arg(description, name());
        } else {
            result.kind = StepResult::Kind::moved;
            result.message =
                back ? tr("%1 went back %n steps, to %2.", nullptr, n).arg(name(), description)
                     : tr("%1 went forward %n steps, to %2.", nullptr, n).arg(name(), description);
        }
        if (display_stretch) {
            result.message +=
                QLatin1Char(' ') +
                (*display_stretch ? tr("The display stretch is on again, as it was before the "
                                       "stretch.")
                                  : tr("The display stretch is off again, as the stretch left "
                                       "it."));
        }
        log_.info(result.message);
    } else {
        end_failed_step();
        emit busy_changed(false);
        const SourceTexts english(wants_source_texts(owner.data()));
        const Failure& failure = std::get<Failure>(outcome);
        if (failure.kind == Failure::Kind::cancelled) {
            result.kind = StepResult::Kind::cancelled;
            if (count == 1) {
                result.message =
                    back ? tr("Undo in %1 was cancelled. The image is unchanged.").arg(name())
                         : tr("Redo in %1 was cancelled. The image is unchanged.").arg(name());
            } else {
                result.message =
                    back ? tr("Going back %n steps in %1 was cancelled. The image is unchanged.",
                              nullptr, n)
                               .arg(name())
                         : tr("Going forward %n steps in %1 was cancelled. The image is "
                              "unchanged.",
                              nullptr, n)
                               .arg(name());
            }
            log_.info(result.message);
        } else {
            result.kind = StepResult::Kind::failed;
            if (count == 1) {
                result.message = back ? tr("Undo in %1 failed: %2 The image is unchanged.")
                                            .arg(name(), failure_message(failure))
                                      : tr("Redo in %1 failed: %2 The image is unchanged.")
                                            .arg(name(), failure_message(failure));
            } else {
                result.message =
                    back ? tr("Going back %n steps in %1 failed: %2 The image is unchanged.",
                              nullptr, n)
                               .arg(name(), failure_message(failure))
                         : tr("Going forward %n steps in %1 failed: %2 The image is unchanged.",
                              nullptr, n)
                               .arg(name(), failure_message(failure));
            }
            log_.error(result.message);
        }
    }
    emit step_finished(owner.data(), result);
}

void ImageSession::set_display_stretch_switch(DisplayStretchSwitch display_stretch) {
    display_stretch_ = std::move(display_stretch);
}

bool ImageSession::end_display_stretch_for_stretch() {
    const std::size_t position = document_.history_position();
    if (position == 0 || !display_stretch_.on || !display_stretch_.set || !display_stretch_.on()) {
        return false;
    }
    // A stretch of a mask or of the selection's weights leaves the tones of the image as they
    // were.
    const HistoryStep& step = document_.history()[position - 1];
    if (step.kind != StepKind::process ||
        (step.target && step.target->part != TargetPart::pixels)) {
        return false;
    }
    display_stretch_.set(false);
    stretch_position_ = position;
    return true;
}

std::optional<bool> ImageSession::follow_stretch_in_history() {
    if (!stretch_position_ || !display_stretch_.on || !display_stretch_.set) {
        return std::nullopt;
    }
    const bool on = document_.history_position() < *stretch_position_;
    if (display_stretch_.on() == on) {
        return std::nullopt;
    }
    display_stretch_.set(on);
    return on;
}

void ImageSession::adopt(RenderedDocument&& changed, Adoption adoption) {
    const bool new_step = adoption == Adoption::new_step;
    const std::size_t before = document_.history_position();
    // A new step is recorded after the position; an editing run that continued or removed its
    // step (ParameterEdit::continue_step) changed the state at the position itself.
    const std::size_t first_new =
        changed.document->history_position() > before ? before + 1 : before;
    // Showing or hiding a layer (also a step that shows the layer it keeps, such as Flatten
    // Image) or switching its mask changes it in every state of the history, since undo and redo
    // keep it.
    const bool shown_or_hidden = visibility_differs(document_, *changed.document);
    // What is selected now stays selected after a step, unless the step says otherwise.
    const std::vector<LayerId> selected =
        step_ && step_->selects ? *step_->selects : selected_layers();
    // A kept preview result was computed from the state left.
    drop_kept_preview();
    // The render of the state left goes first, then the document: destroying the document asks
    // the history storage to move images out of memory, and an image of that state that the old
    // render still held would not count as free then. Nothing would ask again, and the history
    // would stay above its memory budget until the next step, undo or redo.
    image_ = std::move(changed.rendition);
    ++document_revision_;
    prepared_.reset();
    document_ = std::move(*changed.document);
    if (new_step && workflow_owner_ && step_ && step_->owner == workflow_owner_ &&
        document_.history_position() > before) {
        const auto& applied = document_.history()[before];
        if ((applied.process && applied.process->process == workflow_process_ &&
             (!workflow_target_ || applied.target == workflow_target_)) ||
            (workflow_process_ == "duplicate" && applied.kind == StepKind::duplicate_layer)) {
            document_.link_step(before, workflow_id_);
            workflow_owner_.clear();
        }
    }
    keep_measurements(image_);
    report_render_cache();
    // A new step drops the steps after the position it was recorded at; the saved state may
    // have been among them, and so may states whose statistics are known.
    if (new_step && saved_position_ && *saved_position_ >= first_new) {
        saved_position_.reset();
    }
    if (new_step) {
        forget_filed_states(first_new);
    }
    // So may the stretch that switched the display stretch off: nothing leads back to it.
    if (new_step && stretch_position_ && *stretch_position_ >= first_new) {
        stretch_position_.reset();
    }
    if (new_step) {
        state_statistics_.erase(state_statistics_.lower_bound(first_new), state_statistics_.end());
        selections_.erase(selections_.lower_bound(first_new), selections_.end());
        keep_selected(selected);
    }
    if (shown_or_hidden) {
        // The renders of the states that hold the layer change with it: their statistics are
        // measured again when they are rendered.
        state_statistics_.clear();
    }
    remember_statistics(image_);
    update_modified();
    emit history_changed();
}

void ImageSession::report_render_cache() {
    const std::size_t limit = document_.render_cache_limit();
    if (document_.last_render_statistics().dropped_composites == 0 ||
        reported_cache_limit_ == limit) {
        return;
    }
    reported_cache_limit_ = limit;
    const double gib = static_cast<double>(limit) / static_cast<double>(std::size_t{1} << 30U);
    log_.warning(tr("%1: the memory for layer composites (%2 GiB for this image) cannot hold the "
                    "composites of all its layers, so changing a layer computes some of the "
                    "layers below it again. Edit › Settings › History › Layer Composites sets "
                    "that memory.")
                     .arg(name(), number_locale().toString(gib, 'f', 1)));
}

void ImageSession::report_render_fallback(const QString& device,
                                          const std::optional<std::string>& fallback, bool worked) {
    if (!fallback) {
        if (worked) {
            // The device worked: a failure from now on is a new episode, told again.
            reported_fallback_.clear();
        }
        return;
    }
    QString text = render_fallback_text(name(), device, *fallback);
    if (text != reported_fallback_) {
        log_.warning(text);
        reported_fallback_ = std::move(text);
    }
}

bool ImageSession::worked_on_device(const ComputeChoice& device,
                                    const std::optional<std::string>& fallback,
                                    const Document& rendered) {
    return device.gpu_index && !fallback && rendered.last_render_statistics().device_layers > 0;
}

void ImageSession::device_choice_changed() {
    // A new choice is a new situation: a failure of it is told, also for the same reason.
    reported_fallback_.clear();
    // A preview follows by itself: the window that shows it asks for it again with the new
    // choice (ProcessWindow::request_preview), and a render that follows here restarts it with
    // that request when it ends.
    follow_render_device();
}

void ImageSession::follow_render_device() {
    if (busy()) {
        // The step's end follows the choice (busy_changed).
        return;
    }
    const ComputeChoice device = render_device();
    if (asks_fast_variants(device.gpu_index, device.accuracy) == requested_fast_ ||
        !document_.depends_on_accuracy()) {
        return;
    }
    // Not a step: the history stays as it is, and the steps in it are not computed again; no
    // step is announced (step_started), so that what waits for the next step, such as the
    // answer of the last one that the MCP server keeps, stays. The render cache gives what the
    // new choice computes as well; only the layers whose variant changes, and those above them,
    // are computed.
    static_cast<void>(change_document(
        this, tr("The layers of %1 were not rendered again.").arg(name()),
        tr("Rendering the layers of %1 again").arg(name()),
        tr("The layers of %1 were rendered again for the chosen device").arg(name()),
        [](Document& /*document*/, const ExecutionContext& /*context*/) {},
        document_.active_layer(), ChangeCompute::cpu, true));
}

void ImageSession::remember_statistics(const Rendition& rendition) {
    if (render_is_exact(document_)) {
        state_statistics_[document_.history_position()] = rendition.statistics;
    }
    std::erase_if(known_statistics_,
                  [](const KnownStatistics& entry) { return entry.image.expired(); });
    const bool known = std::any_of(known_statistics_.begin(), known_statistics_.end(),
                                   [&](const KnownStatistics& entry) {
                                       return entry.image.lock().get() == rendition.image.get();
                                   });
    if (!known) {
        known_statistics_.push_back(KnownStatistics{rendition.image, rendition.statistics});
    }
}

// --- Saving -----------------------------------------------------------------------------------

bool ImageSession::save_as(QObject* owner, const QString& file_path, const SaveOptions& options,
                           std::optional<DisplayFunction> display_function, bool project,
                           ProjectViewSettings view) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_start_step(owner, tr("%1 was not saved.").arg(name()))) {
        return false;
    }
    step_ = Step{owner, tr("saving as %1").arg(QFileInfo(file_path).fileName()), nullptr,
                 ++step_count_};
    step_->writes_file = true;
    const QPointer<QObject> guarded_owner(owner);
    const std::size_t position = document_.history_position();
    const bool flattens = saving_flattens(document_);
    const auto layers = static_cast<int>(document_.layer_count());
    // The layers of the image's own project are in the program.
    const bool holds_layers = file_contents_ == FileContents::project && is_own_file(file_path);
    const TranslatedTexts translated;
    emit busy_changed(true);
    emit step_started(owner, step_->text);
    struct Saved {
        double seconds = 0.0;
        /// The samples an integer sample format limited.
        SampleRangeCount limited;
        std::optional<std::string> identity;
        std::optional<std::string> digest;
        std::string written;
        /// What the format does not hold of the image, and what the replaced file held.
        FileFormat format = FileFormat::fits;
        std::vector<FormatLoss> losses = {};
        std::vector<LeftOut> replaced = {};
    };
    FileWrites& writes = FileWrites::of(log_);
    run_in_background<Saved>(
        pool_, &writes,
        [document = project ? project_document() : std::make_shared<Document>(document_),
         shown = image_.image, path = to_path(file_path), options,
         display_function = std::move(display_function), project, holds_layers,
         view = std::move(view)](const std::function<void(double)>& progress) {
            const auto start = Clock::now();
            // A retry after a GPU fallback could produce different samples.
            Image flattened = *shown;
            flattened.metadata() = metadata_for_pixels(*shown, document->metadata());
            flattened.metadata().display_function = display_function;
            // Integer clipping is reported once below with the save result.
            ExecutionContext writing;
            writing.progress = progress;
            Saved saved;
            saved.format = project ? FileFormat::xisf
                                   : options.format.value_or(
                                         format_from_extension(path).value_or(FileFormat::fits));
            saved.losses = format_losses(flattened, saved.format);
            saved.replaced = held_beside_image(path);
            if (holds_layers) {
                std::erase_if(saved.replaced,
                              [](const LeftOut& part) { return part.kind == LeftOutKind::layers; });
            }
            // Only serialise the check, rename and capture of the new identity. Other
            // windows can render and compress their files concurrently.
            static std::mutex publication;
            std::unique_lock lock(publication, std::defer_lock);
            std::string timestamp;
            // The digest of the bytes written is taken before publication and outside the
            // lock, by the saving itself, which gives its reading a share of the progress.
            const BeforePublish check = [&](const auto& temporary, const auto& destination) {
                timestamp = app::file_written(temporary);
                lock.lock();
                if (options.before_publish)
                    options.before_publish(temporary, destination);
            };
            if (project) {
                ProjectSaveOptions project_options;
                project_options.before_publish = check;
                project_options.digest = true;
                project_options.compress_composite = options.compress_xisf;
                project_options.checksums = options.checksum_xisf;
                project_options.view = view;
                project_options.replace_existing = options.replace_existing;
                auto written = save_project(*document, flattened, path, project_options, writing);
                saved.digest = std::move(written.digest);
            } else {
                auto picture = options;
                picture.before_publish = check;
                picture.digest = true;
                SaveResult written = save_image(flattened, path, picture, writing);
                saved.limited = written.limited;
                saved.digest = std::move(written.digest);
            }
            saved.seconds = seconds_since(start);
            saved.identity = file_identity(path);
            saved.written = std::move(timestamp);
            return saved;
        },
        // Delivered also when the image was closed meanwhile: a failure is still reported.
        [this, alive = QPointer<ImageSession>(this), &writes, write = writes.start(file_path),
         image = name(), guarded_owner, file_path, options, position, flattens, layers, project,
         visibility = visibility_of(document_)](Outcome<Saved> outcome) {
            const auto* failure = std::get_if<Failure>(&outcome);
            const QString problem =
                failure != nullptr
                    ? tr("%1 was not saved: %2").arg(image, failure_message(*failure))
                    : QString();
            const auto ended = qScopeGuard([&writes, write, problem, reported = alive != nullptr] {
                writes.end(write, problem, reported);
            });
            if (alive == nullptr) {
                return;
            }
            step_.reset();
            emit busy_changed(false);
            StepResult result;
            if (auto* saved = std::get_if<Saved>(&outcome)) {
                file_path_ = file_path;
                saved_identity_ = std::move(saved->identity);
                saved_digest_ = std::move(saved->digest);
                file_written_ = to_qstring(saved->written);
                last_save_ = options;
                last_save_->before_publish = {};
                if (!last_save_->format) {
                    last_save_->format = format_from_extension(to_path(file_path));
                }
                file_contents_ = project ? FileContents::project : FileContents::picture;
                file_image_count_ = 1;
                file_unread_ = {};
                // The new file already contains the displayed samples.
                setProperty("file_data_numbers_scaled", false);
                setProperty("file_layers_chosen", false);
                // A picture holds no layers, no selection and no steps, with a comment or
                // without: closing asks about them as long as no file holds them.
                const bool whole = project || !(flattens || has_project_data());
                saved_position_ = whole ? std::optional(position) : std::nullopt;
                picture_position_ = whole ? std::nullopt : std::optional(position);
                saved_visibility_ = visibility;
                note_filed_state(whole, position, visibility);
                update_modified();
                // A name that was only the file's (or a copy's) follows the new file.
                if (!name_chosen_) {
                    set_name(default_name(), false);
                }
                emit file_path_changed();
                result.kind = StepResult::Kind::saved;
                const auto format = last_save_->format;
                const auto format_text =
                    format ? format_name(*format) : std::string_view("unknown format");
                set_messages(result, wants_source_texts(guarded_owner.data()), [&] {
                    if (project) {
                        return tr("Saved %1 as a Starbench project (XISF with %n layer(s)) in "
                                  "%2 s. Compatible XISF readers can open the composite. "
                                  "Saving in another program may discard the layers.",
                                  nullptr, layers)
                            .arg(QDir::toNativeSeparators(file_path), seconds_text(saved->seconds));
                    }
                    QString message =
                        tr("Saved %1 (%2, %3 samples) in %4 s.")
                            .arg(
                                QDir::toNativeSeparators(file_path),
                                QString::fromUtf8(format_text.data(),
                                                  static_cast<qsizetype>(format_text.size())),
                                QString::fromUtf8(sample_format_name(options.sample_format).data()),
                                seconds_text(saved->seconds));
                    if (flattens) {
                        // An image file holds one image: the layers are flattened in it.
                        message += QLatin1Char(' ') +
                                   tr("The file holds the composite: the image's %n layer(s) are "
                                      "flattened in it, with their opacities and masks, and the "
                                      "layers themselves stay only in the program until the "
                                      "image is closed.",
                                      nullptr, layers);
                    }
                    return message;
                });
                log_.info(result.message);
                // What the integers limited: after the message, and apart in the log.
                if (const QString limited =
                        add_limited(result, wants_source_texts(guarded_owner.data()), file_path,
                                    sample_format_name(options.sample_format), saved->limited);
                    !limited.isEmpty()) {
                    log_.warning(limited);
                }
                // What the format does not hold is told once, and again when it changes.
                const bool told = told_losses_ && told_losses_->first == saved->format &&
                                  same_losses(told_losses_->second, saved->losses);
                for (const QString& note :
                     add_notes(result, wants_source_texts(guarded_owner.data()), saved->format,
                               saved->losses, saved->replaced, !told)) {
                    log_.warning(note);
                }
                told_losses_.emplace(saved->format, std::move(saved->losses));
            } else {
                result.kind = StepResult::Kind::failed;
                set_messages(result, wants_source_texts(guarded_owner.data()), [&] {
                    return tr("%1 was not saved: %2")
                        .arg(name(), failure_message(std::get<Failure>(outcome)));
                });
                log_.error(result.message);
            }
            emit step_finished(guarded_owner.data(), result);
        },
        [this, alive = QPointer<ImageSession>(this), guarded_owner,
         number = step_->number](double fraction) {
            if (alive != nullptr && step_ && step_->number == number) {
                note_progress(number, fraction);
                emit step_progress(guarded_owner.data(), fraction);
            }
        });
    return true;
}

bool ImageSession::export_image(QObject* owner, const QString& file_path,
                                const ExportOptions& options) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_start_step(owner, tr("%1 was not exported.").arg(name()))) {
        return false;
    }
    step_ = Step{owner, tr("exporting as %1").arg(QFileInfo(file_path).fileName()), nullptr,
                 ++step_count_};
    step_->writes_file = true;
    const QPointer<QObject> guarded_owner(owner);
    const bool flattens = saving_flattens(document_);
    const auto layers = static_cast<int>(document_.layer_count());
    const TranslatedTexts translated;
    emit busy_changed(true);
    emit step_started(owner, step_->text);
    struct Exported {
        ExportResult result;
        double seconds = 0.0;
    };
    auto notes = std::make_shared<StepNotes>();
    FileWrites& writes = FileWrites::of(log_);
    run_in_background<Exported>(
        pool_, &writes,
        [shown = image_.image, metadata = document_.metadata(), path = to_path(file_path), options,
         cautions = StepNotes::collector(notes)](const std::function<void(double)>& /*progress*/) {
            const auto start = Clock::now();
            Image flattened = *shown;
            flattened.metadata() = metadata_for_pixels(*shown, metadata);
            // The cautions of resampling. What the integers limited the message says, once: the
            // engine's caution of it is left out of the notes below.
            ExecutionContext context;
            context.cautions = cautions;
            const ExportResult result = starbench::export_image(flattened, path, options, context);
            return Exported{result, seconds_since(start)};
        },
        // As for a save.
        [this, alive = QPointer<ImageSession>(this), &writes, write = writes.start(file_path),
         image = name(), guarded_owner, file_path, flattens, layers,
         notes](Outcome<Exported> outcome) {
            const auto* failure = std::get_if<Failure>(&outcome);
            const QString problem =
                failure != nullptr
                    ? tr("%1 was not exported: %2").arg(image, failure_message(*failure))
                    : QString();
            const auto ended = qScopeGuard([&writes, write, problem, reported = alive != nullptr] {
                writes.end(write, problem, reported);
            });
            if (alive == nullptr) {
                return;
            }
            step_.reset();
            emit busy_changed(false);
            StepResult result;
            // What follows emits only at its end, outside this block.
            {
                const bool owner_english = wants_source_texts(guarded_owner.data());
                if (auto* exported = std::get_if<Exported>(&outcome)) {
                    const ExportResult& written = exported->result;
                    result.kind = StepResult::Kind::exported;
                    set_messages(result, owner_english, [&] {
                        const QString kind = written.channels == 1 ? tr("grey") : tr("colour");
                        const QString detail =
                            written.format == ExportFormat::png
                                ? tr("PNG, %1, %2 bits").arg(kind).arg(written.bits)
                                : tr("JPEG, %1, quality %2").arg(kind).arg(written.quality);
                        QString message = tr("Exported %1 (%2, %3 × %4 pixels) in %5 s.")
                                              .arg(QDir::toNativeSeparators(file_path), detail)
                                              .arg(written.width)
                                              .arg(written.height)
                                              .arg(seconds_text(exported->seconds));
                        if (flattens) {
                            message += QLatin1Char(' ') +
                                       tr("The file holds the composite of the image's %n "
                                          "layer(s).",
                                          nullptr, layers);
                        }
                        if (written.data_numbers.scaled()) {
                            message += QLatin1Char(' ') +
                                       tr("The samples were data numbers and were divided by "
                                          "65535 for the file.");
                        }
                        return message;
                    });
                    log_.info(result.message);
                    if (const QString limited =
                            add_limited(result, owner_english, file_path,
                                        written.bits == 16 ? "u16" : "u8", written.limited);
                        !limited.isEmpty()) {
                        log_.warning(limited);
                    }
                    if (written.foreign_profile) {
                        log_.warning(
                            add_profile_note(result, owner_english, *written.foreign_profile));
                    }
                } else {
                    result.kind = StepResult::Kind::failed;
                    set_messages(result, owner_english, [&] {
                        return tr("%1 was not exported: %2")
                            .arg(name(), failure_message(std::get<Failure>(outcome)));
                    });
                    log_.error(result.message);
                }
            }
            std::string limited;
            if (const auto* exported = std::get_if<Exported>(&outcome)) {
                limited = stored_range_caution(QFileInfo(file_path).fileName().toStdString(),
                                               exported->result.bits == 16 ? "u16" : "u8",
                                               exported->result.limited);
            }
            for (const std::string& note : notes->texts) {
                if (limited.empty() || note != limited) {
                    log_.warning(to_qstring(note));
                }
            }
            emit step_finished(guarded_owner.data(), result);
        });
    return true;
}

bool ImageSession::cancel_step() {
    if (!step_ || !step_->cancel) {
        return false;
    }
    step_->cancel->store(true);
    if (!step_->cancel_asked) {
        step_->cancel_asked = std::chrono::steady_clock::now();
    }
    return true;
}

bool ImageSession::visibility_as_saved() const {
    for (std::size_t position = 0; position < document_.layer_count(); ++position) {
        const Layer& layer = document_.layer_at(position);
        const auto saved = saved_visibility_.find(layer.id());
        if (saved == saved_visibility_.end() || saved->second != look_of(layer)) {
            return false;
        }
    }
    return true;
}

void ImageSession::note_filed_state(bool whole, std::size_t position,
                                    std::map<LayerId, LayerLook> looks) {
    std::erase_if(filed_states_, [this](const FiledState& s) { return s.path == file_path_; });
    if (whole && saved_identity_ && !file_path_.isEmpty()) {
        filed_states_.push_back(
            FiledState{file_path_, *saved_identity_, position, std::move(looks)});
    }
}

void ImageSession::forget_filed_states(std::size_t first) {
    std::erase_if(filed_states_, [first](const FiledState& s) { return s.position >= first; });
    if (picture_position_ && *picture_position_ >= first) {
        picture_position_.reset();
    }
}

ImageSession::ClosingLoss ImageSession::closing_loss() const {
    if (!modified_) {
        return ClosingLoss::nothing;
    }
    const std::size_t position = document_.history_position();
    // Where the image's own file holds another state whole, the way there is not saved.
    if (!saved_position_) {
        const auto looks = visibility_of(document_);
        for (const FiledState& state : filed_states_) {
            if (state.position == position && state.looks == looks &&
                file_identity(to_path(state.path)) == state.identity) {
                return ClosingLoss::nothing;
            }
        }
    }
    return picture_position_ == position && visibility_as_saved() ? ClosingLoss::more_than_picture
                                                                  : ClosingLoss::changes;
}

void ImageSession::update_modified() {
    set_modified(!(saved_position_ && *saved_position_ == document_.history_position() &&
                   visibility_as_saved()));
}

void ImageSession::set_modified(bool modified) {
    if (modified != modified_) {
        modified_ = modified;
        emit modified_changed(modified);
    }
}

} // namespace starbench::app
