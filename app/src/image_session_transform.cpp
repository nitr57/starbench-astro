// SPDX-License-Identifier: GPL-3.0-or-later

// The step that moves, scales, rotates or flips a layer on an image session (image_session.h):
// transform_problem and ImageSession::transform_layer, used by the move tool, the commands of
// Layer > Transform and the MCP tool transform_layer; and the step that replaces the metadata,
// ImageSession::set_metadata, used by Plate Solve.

#include "file_io.h"
#include "image_session.h"
#include <starbench/pixel_metadata.h>

#include "log.h"
#include "source_texts.h"

#include <starbench/document.h>
#include <starbench/layer_transform.h>
#include <starbench/world_coordinates.h>

#include <memory>

namespace starbench::app {

QString transform_problem(const Document& document, LayerId layer_id) {
    if (!document.contains(layer_id)) {
        return ImageSession::tr("The image has no such layer any more.");
    }
    const Layer& layer = document.layer(layer_id);
    const QString name = to_qstring(layer.name());
    if (layer.kind() == LayerKind::group) {
        return ImageSession::tr("'%1' is a group: the move tool and transforms act on one layer. "
                                "Choose a layer in the group, or merge the group into one layer "
                                "first.")
            .arg(name);
    }
    if (!layer.visible()) {
        return ImageSession::tr("The layer '%1' is hidden; show it to move it.").arg(name);
    }
    if (const auto group = hidden_group_of(document, layer_id)) {
        return ImageSession::tr("The layer '%1' is in the hidden group '%2'; show the group to "
                                "move it.")
            .arg(name, to_qstring(document.layer(*group).name()));
    }
    if (layer.kind() == LayerKind::adjustment && layer.mask() == nullptr) {
        return ImageSession::tr("The layer '%1' is an adjustment layer without a mask: it has no "
                                "pixels to move; add a mask to move what it covers.")
            .arg(name);
    }
    return {};
}

namespace {

/// Whether the transform only moves the layer.
bool moves_only(const LayerTransform& transform) {
    return transform.scale_x == 1.0 && transform.scale_y == 1.0 && transform.rotation == 0.0;
}

} // namespace

bool ImageSession::may_transform_layer(QObject* owner, LayerId layer) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("No layer was moved in %1.").arg(name());
    if (!may_start_step(owner, refused) || !has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (const QString problem = transform_problem(document_, layer); !problem.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + problem);
        return false;
    }
    return true;
}

bool ImageSession::transform_layer(QObject* owner, LayerId layer, const LayerTransform& transform,
                                   Interpolation interpolation) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = moves_only(transform)
                                ? tr("No layer was moved in %1.").arg(name())
                                : tr("No layer was transformed in %1.").arg(name());
    if (!may_start_step(owner, refused) || !has_layer_or_refuse(owner, layer, refused)) {
        return false;
    }
    if (const QString problem = transform_problem(document_, layer); !problem.isEmpty()) {
        refuse(owner, refused + QLatin1Char(' ') + problem);
        return false;
    }
    if (const auto problem = layer_transform_problem(transform)) {
        refuse(owner, refused + QLatin1Char(' ') + QString::fromStdString(*problem));
        return false;
    }
    if (is_identity(transform)) {
        refuse(owner, refused + QLatin1Char(' ') + tr("The transform leaves the layer as it is."));
        return false;
    }
    const QString layer_name = to_qstring(document_.layer(layer).name());
    // The engine moves the solution with the image's only pixel layer and removes it with the
    // transform of one of several (Document::transform_layer); the console says so once the
    // step has been applied and the solution is gone.
    const bool solved = read_world_coordinates(document_.metadata()).solution.has_value();
    const bool started = change_document(
        owner, refused,
        moves_only(transform) ? tr("Moving the layer '%1' in %2").arg(layer_name, name())
                              : tr("Transforming the layer '%1' in %2").arg(layer_name, name()),
        QString(),
        [layer, transform, interpolation](Document& document, const ExecutionContext& context) {
            if (!document.transform_layer(layer, transform, interpolation, context)) {
                // The engine's messages are English, as are those of every step.
                throw DocumentError("The transform leaves the layer as it is.");
            }
        });
    if (started && solved) {
        // Steps do not overlap: the next step to finish is this one.
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection =
            connect(this, &ImageSession::step_finished, this,
                    [this, connection](QObject* /*owner*/, const StepResult& result) {
                        disconnect(*connection);
                        if (result.kind == StepResult::Kind::applied &&
                            !read_world_coordinates(document_.metadata()).solution.has_value()) {
                            log_.info(transform_drops_solution_text(name()));
                        }
                    });
    }
    return started;
}

QString transform_drops_solution_text(const QString& image) {
    return ImageSession::tr("%1: the astrometric solution was removed with the transform, since "
                            "the pixels of the layer no longer lie where it puts them. Plate "
                            "Solve finds a new one.")
        .arg(image);
}

bool ImageSession::set_metadata(QObject* owner, ImageMetadata metadata, const QString& description,
                                const QString& done, bool rendered_solution) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The header keywords of %1 were not changed.").arg(name());
    if (!may_start_step(owner, refused)) {
        return false;
    }
    const auto picture = rendered_solution ? image() : nullptr;
    if (metadata ==
        (picture ? metadata_for_pixels(*picture, document_.metadata()) : document_.metadata())) {
        refuse(owner, refused + QLatin1Char(' ') + tr("They are as they were."));
        return false;
    }
    return change_document(
        owner, refused, tr("Changing the header keywords of %1").arg(name()), done,
        [picture, metadata = std::move(metadata), text = description.toStdString()](
            Document& document, const ExecutionContext& /*context*/) mutable {
            if (picture) {
                document.set_rendered_solution(*picture, metadata, std::move(text));
            } else {
                document.set_metadata(std::move(metadata), std::move(text));
            }
        });
}

} // namespace starbench::app
