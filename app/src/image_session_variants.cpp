// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_session.h"

#include "image_view.h"
#include "log.h"
#include "variants_dialog.h"

#include <starbench/display.h>

#include <QUuid>

#include <algorithm>
#include <utility>

namespace starbench::app {

QImage variant_thumbnail(const std::shared_ptr<const Image>& image, const Statistics& statistics) {
    ImageView::Thumbnail preview;
    // Bound the GUI work even for a mosaic. Area averaging then uses at most a few
    // samples across each output pixel, while the stretch uses the measured full image.
    constexpr auto longest = static_cast<std::size_t>(variant_preview_size.width()) * 4;
    const auto stride = 1 + (std::max(image->width(), image->height()) - 1) / longest;
    preview.image = image;
    if (stride > 1) {
        const auto grid = block_grid(image->width(), image->height(), stride);
        preview.image = std::make_shared<Image>(pick_pixels(*image, grid.columns, grid.rows));
    }
    preview.transfers = suggest_display_transfers(statistics);
    preview.transfers.resize(display_channel_count(*image));
    preview.size = variant_preview_size;
    const auto width = static_cast<double>(preview.image->width());
    const auto height = static_cast<double>(preview.image->height());
    preview.scale = std::min(preview.size.width() / width, preview.size.height() / height);
    preview.origin = QPointF((width - preview.size.width() / preview.scale) / 2,
                             (height - preview.size.height() / preview.scale) / 2);
    return preview.render().convertToFormat(QImage::Format_RGB888);
}

namespace {

std::string identifier() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

auto find_variant(auto& archive, const std::string& id) {
    return std::ranges::find_if(archive.snapshots, [&](const auto& entry) {
        return entry.variant && entry.variant->id == id;
    });
}

// add_snapshot drops undo and the render cache, and shares the current layer samples.
ProjectSnapshot capture(const Document& document, const Rendition& rendition, std::string name,
                        ProjectVariant metadata) {
    // The full RGB888 scanline is stored, so its width must need no alignment padding.
    static_assert(variant_preview_size.width() * 3 % 4 == 0);
    static_assert(variant_preview_size.width() * variant_preview_size.height() * 4 <= 128 * 1024);
    const auto small = variant_thumbnail(rendition.image, *rendition.statistics);
    metadata.thumbnail =
        QByteArray(reinterpret_cast<const char*>(small.constBits()), small.sizeInBytes())
            .toBase64()
            .toStdString();
    auto copy = document.copy_of_current_state();
    copy.set_archive({document.applied_steps(), {}, document.archive().workflow});
    copy.add_snapshot(std::move(name), rendition.image);
    auto result = copy.archive().snapshots.front();
    result.variant = std::move(metadata);
    return result;
}

} // namespace

std::shared_ptr<Document> ImageSession::project_document() const {
    auto copy = std::make_shared<Document>(document_);
    if (!document_.archive().active_variant.empty()) {
        auto archive = document_.archive();
        auto active = find_variant(archive, archive.active_variant);
        if (active != archive.snapshots.end()) {
            auto current = capture(*copy, image_, active->name, *active->variant);
            current.created = active->created;
            *active = std::move(current);
            copy->set_archive(std::move(archive));
        }
    }
    return copy;
}

void ImageSession::activate_variant(RenderedDocument state, std::string id, const QString& name,
                                    const QString& comment) {
    const bool unchanged = restored_variant_revision_ == document_revision_;
    auto archive = unchanged ? document_.archive() : project_document()->archive();
    if (archive.active_variant.empty()) {
        archive.active_variant = identifier();
        archive.snapshots.push_back(capture(document_, image_, tr("Original").toStdString(),
                                            {archive.active_variant, {}, {}, {}, true}));
    }
    if (id.empty()) {
        id = identifier();
        archive.snapshots.push_back(
            capture(*state.document, state.rendition, name.toStdString(),
                    {id, archive.active_variant, comment.toStdString(), {}, false}));
    }
    // Only keep the history records in memory alongside the stored branch. Their images use
    // the same history storage (including disk and recomputation) as the working document.
    if (!unchanged && !document_.history().empty()) {
        Document previous(document_);
        previous.drop_render_cache();
        previous.set_archive({archive.steps, {}, archive.workflow});
        variant_histories_.insert_or_assign(archive.active_variant, std::move(previous));
    }
    restored_variant_revision_.reset();
    if (auto same = variant_histories_.find(id); same != variant_histories_.end()) {
        *state.document = std::move(same->second);
        variant_histories_.erase(same);
    } else if (find_variant(archive, id)->source) {
        // adopt_snapshot advances the revision once. Any further edit invalidates this.
        restored_variant_revision_ = document_revision_ + 1;
    }
    archive.active_variant = std::move(id);
    archive.steps = state.document->archive().steps;
    archive.workflow = state.document->archive().workflow;
    state.document->set_archive(std::move(archive));
    adopt_snapshot(std::move(state), false);
}

void ImageSession::switch_variant(std::string id) {
    const auto& archive = document_.archive();
    const auto target = find_variant(archive, id);
    if (busy() || id == archive.active_variant || target == archive.snapshots.end())
        return;
    const auto index = static_cast<std::size_t>(target - archive.snapshots.begin());
    prepare_snapshot(index, [this, id = std::move(id)](RenderedDocument state) {
        activate_variant(std::move(state), id);
    });
}

void ImageSession::branch_variant(VariantStart start, const QString& name, const QString& comment) {
    const auto label = name.trimmed();
    if (busy() || label.isEmpty() || adjustment_pending())
        return;
    std::optional<ProjectSnapshot> snapshot;
    if (start.snapshot) {
        const auto& snapshots = document_.archive().snapshots;
        if (*start.snapshot >= snapshots.size())
            return;
        snapshot = snapshots[*start.snapshot];
        if (start.steps.empty()) {
            prepare_snapshot(*start.snapshot, [this, label, comment](RenderedDocument state) {
                activate_variant(std::move(state), {}, label, comment);
            });
            return;
        }
    } else if (start.position == document_.history_position()) {
        auto copy = std::make_shared<Document>(document_);
        if (start.position < document_.history().size()) {
            *copy = document_.copy_of_current_state();
            copy->set_archive({document_.applied_steps(), {}, document_.archive().workflow});
        }
        activate_variant({std::move(copy), image_}, {}, label, comment);
        return;
    } else if (!document_.can_move_to(start.position)) {
        return;
    }

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    step_ = Step{this, tr("Creating variant %1").arg(label), cancel, ++step_count_};
    emit busy_changed(true);
    emit step_started(this, step_->text);
    run_in_background<RenderedDocument>(
        pool_, this,
        [copy = std::make_shared<Document>(document_), start = std::move(start),
         snapshot = std::move(snapshot), cancel, known = known_statistics_](const auto& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.cancel = cancel.get();
            if (snapshot) {
                *copy = *snapshot->loaded(context.part(0.0, 0.3)).document;
                replay_steps(*copy, context.part(0.3, 0.7), start.steps);
            } else {
                copy->move_to(start.position, context.part(0.0, 0.7));
                // Redo belongs to the original branch. Keep its applied prefix as an archive.
                auto prefix = copy->copy_of_current_state();
                prefix.set_archive({copy->applied_steps(), {}, copy->archive().workflow});
                *copy = std::move(prefix);
            }
            return RenderedDocument{copy, render_document(*copy, context.part(0.7, 1.0), known)};
        },
        [this, label, comment, cancel](Outcome<RenderedDocument> outcome) {
            StepResult end;
            if (cancel->load() || adjustment_pending()) {
                end.kind = StepResult::Kind::cancelled;
            } else if (auto* state = std::get_if<RenderedDocument>(&outcome)) {
                end.kind = StepResult::Kind::moved;
                end.message = step_->text;
                activate_variant(std::move(*state), {}, label, comment);
            } else {
                end.kind = StepResult::Kind::failed;
                end.message = failure_message(std::get<Failure>(outcome));
                log_.error(end.message);
            }
            step_.reset();
            emit busy_changed(false);
            emit step_finished(this, end);
        },
        [this, number = step_->number](double progress) {
            note_progress(number, progress);
            emit step_progress(this, progress);
        });
}

void ImageSession::edit_variant(const std::string& id, const QString& name,
                                const QString& comment) {
    auto archive = document_.archive();
    auto variant = find_variant(archive, id);
    const auto label = name.trimmed().toStdString();
    if (busy() || label.empty() || variant == archive.snapshots.end() ||
        (variant->name == label && variant->variant->comment == comment.toStdString()))
        return;
    variant->name = label;
    variant->variant->comment = comment.toStdString();
    document_.set_archive(std::move(archive));
    project_changed();
}

void ImageSession::mark_main_variant(const std::string& id) {
    auto archive = document_.archive();
    const auto variant = find_variant(archive, id);
    if (busy() || variant == archive.snapshots.end() || variant->variant->primary)
        return;
    for (auto& entry : archive.snapshots)
        if (entry.variant)
            entry.variant->primary = entry.variant->id == id;
    document_.set_archive(std::move(archive));
    project_changed();
}

void ImageSession::remove_variant(const std::string& id) {
    auto archive = document_.archive();
    const auto target = find_variant(archive, id);
    if (busy() || archive.active_variant == id || target == archive.snapshots.end())
        return;
    auto parent = target->variant->parent;
    const bool was_main = target->variant->primary;
    // Deleting the root promotes its first child. All siblings stay accessible.
    for (auto& entry : archive.snapshots) {
        if (!entry.variant)
            continue;
        auto& metadata = *entry.variant;
        if (metadata.parent == id) {
            metadata.parent = parent;
            if (parent.empty())
                parent = metadata.id;
        }
        if (was_main && metadata.id == archive.active_variant)
            metadata.primary = true;
    }
    variant_histories_.erase(id);
    archive.snapshots.erase(target);
    document_.set_archive(std::move(archive));
    project_changed();
}

} // namespace starbench::app
