// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of the gradient tool, the fill command and the magic wand on an image session
// (image_session.h): ImageSession::paint_gradient, ImageSession::fill and
// ImageSession::select_similar.

#include "file_io.h"
#include "image_session.h"
#include "source_texts.h"

#include <starbench/document.h>
#include <starbench/gradient.h>
#include <starbench/similarity.h>

#include <cmath>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// "the mask of 'Stars'" or "'Stars'": what the step paints on, for the session's texts.
QString painted_on(const Document& document) {
    const Target target = paint_target(document);
    const QString layer = to_qstring(document.layer(target.layer).name());
    return target.part == TargetPart::mask ? ImageSession::tr("the mask of '%1'").arg(layer)
                                           : ImageSession::tr("'%1'").arg(layer);
}

} // namespace

bool ImageSession::paint_gradient(QObject* owner, const Gradient& gradient,
                                  std::vector<double> start, std::vector<double> end) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_paint(owner, false)) {
        return false;
    }
    if (const auto problem = gradient_problem(gradient)) {
        refuse(owner, QString::fromStdString(*problem));
        return false;
    }
    const Target target = paint_target(document_);
    const QString where = painted_on(document_);
    const bool linear = gradient.shape == GradientShape::linear;
    return change_document(
        owner, tr("Nothing was painted in %1.").arg(name()),
        linear ? tr("Painting a linear gradient on %1 in %2").arg(where, name())
               : tr("Painting a radial gradient on %1 in %2").arg(where, name()),
        QString(),
        [gradient, target, start = std::move(start),
         end = std::move(end)](Document& document, const ExecutionContext& context) {
            if (!document.paint_gradient(gradient, start, end, target, context)) {
                // The engine's messages are English, as are those of every step.
                throw DocumentError("The selection excludes every pixel, so the gradient "
                                    "painted none.");
            }
        });
}

bool ImageSession::fill(QObject* owner, std::vector<double> value, double opacity) {
    const SourceTexts english(wants_source_texts(owner));
    if (!may_paint(owner, false)) {
        return false;
    }
    if (!(opacity > 0.0 && opacity <= 1.0)) {
        refuse(
            owner,
            tr("Nothing was filled in %1: the opacity must be above 0 and at most 1.").arg(name()));
        return false;
    }
    const Target target = paint_target(document_);
    return change_document(
        owner, tr("Nothing was filled in %1.").arg(name()),
        tr("Filling %1 in %2").arg(painted_on(document_), name()), QString(),
        [target, opacity, value = std::move(value)](Document& document,
                                                    const ExecutionContext& context) {
            if (!document.fill(value, opacity, target, context)) {
                throw DocumentError("The selection excludes every pixel, so nothing was "
                                    "filled.");
            }
        });
}

bool ImageSession::select_similar(QObject* owner, const SimilarPixels& similar, double feather,
                                  SelectionCombination combination) {
    const SourceTexts english(wants_source_texts(owner));
    const QString refused = tr("The selection of %1 was not changed.").arg(name());
    if (const auto problem =
            similar_pixels_problem(similar, document_.width(), document_.height())) {
        refuse(owner, refused + QLatin1Char(' ') + QString::fromStdString(*problem));
        return false;
    }
    const auto x = static_cast<long long>(std::floor(similar.seed.x));
    const auto y = static_cast<long long>(std::floor(similar.seed.y));
    return change_document(
        owner, refused,
        tr("Selecting the pixels similar to (%1, %2) in %3").arg(x).arg(y).arg(name()), QString(),
        [similar, feather, combination](Document& document, const ExecutionContext& context) {
            document.select_similar(similar, feather, combination, context);
        });
}

} // namespace starbench::app
