// SPDX-License-Identifier: GPL-3.0-or-later

#include "mask_images.h"

#include "background.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "source_texts.h"

#include <starbench/mask_image.h>

#include <QPointer>

#include <chrono>
#include <memory>
#include <utility>

namespace starbench::app {

MaskImages::MaskImages(MainWindow& window, QObject* parent) : QObject(parent), window_(window) {
    setObjectName(QStringLiteral("mask_images"));
}

QString MaskImages::mask_name(const QString& image, const Process* process) {
    const QString base = name_without_extension(image);
    if (process == nullptr) {
        return base + QStringLiteral("_selection");
    }
    const std::string& identifier = process->declaration().identifier;
    if (identifier == "star_selection") {
        return base + QStringLiteral("_star_mask");
    }
    if (identifier == "brightness_selection") {
        return base + QStringLiteral("_range_mask");
    }
    return base + QStringLiteral("_mask");
}

void MaskImages::make_mask_image(ImageSession& source, const Process& process,
                                 const ParameterSet& parameters, Made done) {
    make(source, &process, parameters, std::move(done));
}

void MaskImages::selection_as_image(ImageSession& source, Made done) {
    if (!source.document().selection()) {
        done(nullptr, tr("%1 has no selection to open as an image. Make a selection first, with "
                         "a selection tool or a command of the Selection menu.")
                          .arg(source.name()));
        return;
    }
    make(source, nullptr, std::nullopt, std::move(done));
}

void MaskImages::make(ImageSession& source, const Process* process,
                      const std::optional<ParameterSet>& parameters, Made done) {
    // The image as it is now, on a copy of its own: the source may change or close meanwhile.
    auto document = std::make_shared<const Document>(source.document().copy_of_current_state());
    const QString name = source.name();
    // The history and name of the new image, in the user's language also for an MCP call.
    const TranslatedTexts translated;
    const auto origin = ImageOrigin::from([&] {
        if (process == nullptr) {
            return tr("the selection of %1").arg(name);
        }
        const auto& declaration =
            SourceTexts::active() ? process->source_declaration() : process->declaration();
        return tr("the mask of %1 by %2").arg(name, to_qstring(declaration.label));
    });
    const QString base = mask_name(name, process);
    const auto start = std::chrono::steady_clock::now();
    ++running_;
    using Result = std::shared_ptr<RenderedDocument>;
    run_in_background<Result>(
        window_.pool_, this,
        [document, process, parameters,
         text = name.toStdString()](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            Image mask = process != nullptr
                             ? selection_mask_image(*document, *process, *parameters, text, context)
                             : selection_image(*document, text);
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(mask)));
        },
        [this, name, origin, base, start, done = std::move(done)](Outcome<Result> outcome) {
            --running_;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                done(nullptr, failure->message);
                return;
            }
            ImageWindow* opened =
                window_.open_made_image(std::move(*std::get<Result>(outcome)), base, origin);
            window_.log().info(
                tr("Made the mask image %1 from %2 in %3 s.")
                    .arg(opened->session().name(), name)
                    .arg(std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
                             .count(),
                         0, 'f', 2));
            done(opened, QString());
        });
}

void MaskImages::make_from(ProcessWindow& window) {
    const QPointer<ProcessWindow> guarded(&window);
    const QString label = to_qstring(window.process().declaration().label);
    const auto ended = [this, guarded, label](ImageWindow* made, const QString& problem) {
        const QString text =
            made != nullptr
                ? tr("Opened %1, the selection as a mask image; drag it by its name onto a layer "
                     "to make it the layer's mask.")
                      .arg(made->session().name())
                : tr("The mask image was not made: %1").arg(problem);
        if (made == nullptr) {
            window_.log().warning(tr("%1: %2").arg(label, text));
        }
        if (guarded != nullptr) {
            guarded->show_new_image_outcome(text, made == nullptr);
        }
    };
    ImageSession* source = window.target();
    if (source == nullptr) {
        ended(nullptr, tr("there is no image to make it from. Open an image first."));
        return;
    }
    make_mask_image(*source, window.process(), window.form().parameters(), ended);
}

} // namespace starbench::app
