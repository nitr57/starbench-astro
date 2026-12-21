// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "history_panel.h"
#include "image_session.h"
#include "live_comparison.h"
#include "test_support.h"
#include "variants_dialog.h"

#include <catch2/catch_test_macros.hpp>

#include <QComboBox>
#include <QPushButton>
#include <QTreeWidget>

using namespace starbench;
using namespace starbench::app;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

void finish(ImageSession& session) {
    REQUIRE(wait_until([&] { return !session.busy(); }));
}

void stretch(ImageSession& session, double value) {
    const auto& process = starbench::app::test::process("midtone_stretch");
    auto parameters = process.default_parameters();
    parameters.set("midtone", value);
    REQUIRE(session.apply(&session, process, parameters, ComputeDevices::cpu()));
    finish(session);
}

std::string active(const ImageSession& session) {
    return session.document().archive().active_variant;
}

} // namespace

TEST_CASE("variants: an earlier step branches without moving the original undo position",
          "[app][variants]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 3));
    stretch(*session, 0.3);
    const auto first = session->image();
    stretch(*session, 0.4);
    const auto second = session->image();
    session->set_workflow("original");
    session->branch_variant({1}, QStringLiteral("Soft"), QStringLiteral("Less contrast"));
    finish(*session);
    REQUIRE(session->document().archive().snapshots.size() == 2);
    const auto original = session->document().archive().snapshots.front();
    REQUIRE(original.variant);
    CHECK(original.variant->primary);
    CHECK(original.composite == second);
    CHECK(original.document->archive().snapshots.empty());
    const auto soft = active(*session);
    CHECK(soft != original.variant->id);
    CHECK(session->image() == first);
    CHECK_FALSE(session->document().can_redo());
    CHECK(session->document().applied_steps().size() == 1);

    REQUIRE(session->add_pixel_layer(session.get(), true));
    finish(*session);
    const auto layer = session->document().active_layer();
    REQUIRE(session->set_selection_from_image(
        session.get(), std::make_shared<Image>(starbench::app::test::linear_image(40, 32, 1)),
        QStringLiteral("Mask")));
    finish(*session);
    session->set_workflow("child");
    session->switch_variant(original.variant->id);
    finish(*session);
    CHECK(session->image() == second);
    CHECK(session->document().history_position() == 2);
    CHECK(session->document().layer_count() == 1);
    CHECK_FALSE(session->document().selection());
    CHECK(session->document().archive().workflow == "original");
    REQUIRE(session->undo(session.get()));
    finish(*session);
    session->switch_variant(soft);
    finish(*session);
    CHECK(session->document().archive().workflow == "child");
    CHECK(session->document().active_layer() == layer);
    CHECK(session->document().layer_count() == 2);
    CHECK(session->document().selection());
    session->switch_variant(original.variant->id);
    finish(*session);
    CHECK(session->document().history_position() == 1);
    CHECK(session->document().can_redo());
    CHECK(session->image() == first);
}

TEST_CASE("variants: branching after undo leaves redo only in the original", "[app][variants]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 1));
    stretch(*session, 0.3);
    const auto first = session->image();
    stretch(*session, 0.4);
    const auto second = session->image();
    REQUIRE(session->undo(session.get()));
    finish(*session);
    REQUIRE(session->document().can_redo());
    session->branch_variant({session->document().history_position()}, QStringLiteral("New"), {});
    finish(*session);
    CHECK_FALSE(session->document().can_redo());
    CHECK(session->document().applied_steps().size() == 1);
    CHECK(session->image() == first);
    const auto root = session->document().archive().snapshots.at(0).variant.value().id;
    std::unique_ptr<ImageSession> copy(session->make_copy(QStringLiteral("Copy"), true));
    copy->switch_variant(root);
    finish(*copy);
    CHECK(copy->document().can_undo());
    REQUIRE(copy->redo(copy.get()));
    finish(*copy);
    CHECK(copy->image() == second);
    CHECK(session->image() == first);
    session->switch_variant(root);
    finish(*session);
    REQUIRE(session->redo(session.get()));
    finish(*session);
    CHECK(session->image() == second);
}

TEST_CASE("variants: deleting parents keeps every descendant and a single main variant",
          "[app][variants]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 1));
    session->save_snapshot();
    session->branch_variant({}, QStringLiteral("A"), {});
    const auto root = session->document().archive().snapshots.at(1).variant.value().id;
    const auto a = active(*session);
    session->branch_variant({}, QStringLiteral("B"), {});
    const auto b = active(*session);
    session->mark_main_variant(a);
    session->switch_variant(a);
    finish(*session);
    session->branch_variant({}, QStringLiteral("C"), {});
    const auto c = active(*session);
    session->remove_variant(c);
    session->remove_snapshot(1);
    CHECK(session->document().archive().snapshots.size() == 5);
    session->remove_variant(root);
    session->remove_variant(a);
    const auto& remaining = session->document().archive().snapshots;
    REQUIRE(remaining.size() == 3);
    CHECK_FALSE(remaining[0].variant);
    CHECK(remaining[1].variant->id == b);
    CHECK(remaining[1].variant->parent.empty());
    CHECK_FALSE(remaining[1].variant->primary);
    CHECK(remaining[2].variant->parent == b);
    CHECK(remaining[2].variant->primary);
    CHECK(active(*session) == c);
}

TEST_CASE("variants: saved project captures live edits and switches on demand",
          "[app][variants][project]") {
    if (!format_available(FileFormat::xisf))
        SKIP("XISF is not part of this build");
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 3));
    const auto original = session->image();
    session->branch_variant({}, QStringLiteral("Second"), {});
    const auto id = active(*session);
    session->edit_variant(id, QStringLiteral("Detail"), QStringLiteral("Faint stars\nA & B"));
    session->mark_main_variant(id);
    stretch(*session, 0.27);
    const auto output = session->image();
    const auto path = starbench::test::fresh_directory("app_variants") / "variants.xisf";
    REQUIRE(session->save_as(session.get(), QString::fromStdString(path.generic_string()), {}, {},
                             true));
    finish(*session);
    REQUIRE_FALSE(session->modified());
    auto read = read_project(path, HistoryStorage::shared(), {}, SnapshotLoading::on_demand);
    REQUIRE(read.document);
    const auto& archive = read.document->archive();
    REQUIRE(archive.snapshots.size() == 2);
    CHECK(archive.active_variant == id);
    const auto& child = archive.snapshots.back();
    REQUIRE(child.source);
    REQUIRE(child.variant);
    CHECK(child.variant->primary);
    CHECK(child.variant->comment == "Faint stars\nA & B");
    const auto pixels = QByteArray::fromBase64(QByteArray::fromStdString(child.variant->thumbnail));
    CHECK(pixels.size() == variant_preview_size.width() * variant_preview_size.height() * 3);
    CHECK(child.name == "Detail");
    REQUIRE(child.source->steps.size() == 1);
    CHECK(starbench::test::identical(*child.loaded().composite, *output));
    const auto root = archive.snapshots.front().variant->id;
    auto doc = std::make_shared<Document>(std::move(*read.document));
    ImageSession reopened({}, {doc, render_document(*doc, {})}, environment.devices,
                          environment.pool, environment.log);
    reopened.switch_variant(root);
    finish(reopened);
    CHECK(starbench::test::identical(*reopened.image(), *original));
    reopened.switch_variant(id);
    finish(reopened);
    CHECK(starbench::test::identical(*reopened.image(), *output));
    // Visiting a saved variant must not pin its pixels for the rest of the session.
    const auto& untouched = reopened.document().archive().snapshots.front();
    CHECK(untouched.source);
    CHECK_FALSE(untouched.document);
    CHECK_FALSE(untouched.composite);
    reopened.switch_variant(root);
    finish(reopened);
    reopened.set_workflow("edited");
    reopened.switch_variant(id);
    finish(reopened);
    reopened.switch_variant(root);
    finish(reopened);
    CHECK(reopened.document().archive().workflow == "edited");
}

TEST_CASE("variants: a large tree keeps the previews when resaved on demand",
          "[app][variants][project]") {
    if (!format_available(FileFormat::xisf))
        SKIP("XISF is not part of this build");
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 3));
    session->branch_variant({}, QStringLiteral("Second"), {});
    auto document = session->project_document();
    auto archive = document->archive();
    const auto sample = archive.snapshots.back();
    for (int i = 0; i < 80; ++i) {
        auto branch = sample;
        branch.name = std::to_string(i);
        branch.variant->id = branch.name;
        branch.variant->parent = archive.snapshots.back().variant->id;
        archive.snapshots.push_back(std::move(branch));
    }
    document->set_archive(archive);
    const auto path = starbench::test::fresh_directory("app_variant_previews") / "tree.xisf";
    save_project(*document, *session->image(), path);
    const auto read = read_project(path, HistoryStorage::shared(), {}, SnapshotLoading::on_demand);
    REQUIRE(read.document);
    save_project(*read.document, *session->image(), path);
    const auto saved = read_project(path, HistoryStorage::shared(), {}, SnapshotLoading::on_demand);
    REQUIRE(saved.document);
    const auto& tree = saved.document->archive().snapshots;
    REQUIRE(tree.size() == archive.snapshots.size());
    for (std::size_t i = 0; i < tree.size(); ++i) {
        CHECK(tree[i].source);
        CHECK(tree[i].variant == archive.snapshots[i].variant);
    }
}

TEST_CASE("variants window: compare and open another branch's settings without switching",
          "[app][variants]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 3));
    stretch(*session, 0.32);
    session->branch_variant({}, QStringLiteral("Second"), {});
    finish(*session);
    const auto id = active(*session);
    HistoryPanel panel;
    panel.set_session(session.get());
    CHECK(panel.model().rowCount() == 1);
    VariantsDialog dialog(panel);
    auto* tree = dialog.findChild<QTreeWidget*>();
    REQUIRE(tree);
    REQUIRE(tree->topLevelItemCount() == 1);
    auto* root = tree->topLevelItem(0);
    REQUIRE(root->childCount() == 1);
    REQUIRE_FALSE(root->icon(0).isNull());
    CHECK(tree->currentItem() == root->child(0));
    tree->setCurrentItem(root);
    auto* compare = dialog.findChild<QPushButton*>(QStringLiteral("compare_variants"));
    REQUIRE(compare);
    REQUIRE(compare->isEnabled());
    compare->click();
    REQUIRE(wait_until([&] { return dialog.findChild<LiveComparison*>() != nullptr; }));
    auto* comparison = dialog.findChild<LiveComparison*>();
    auto* modes = comparison->findChild<QComboBox*>(QStringLiteral("comparison_mode"));
    REQUIRE(modes);
    REQUIRE(modes->isEnabled());
    modes->setCurrentIndex(1);
    comparison->window()->close();
    auto* settings = dialog.findChild<QPushButton*>(QStringLiteral("variant_settings"));
    REQUIRE(settings);
    REQUIRE(settings->isEnabled());
    bool opened = false;
    QObject::connect(&panel, &HistoryPanel::open_step_requested, &panel,
                     [&](const Process&, const ParameterSet& parameters, ModelKept) {
                         opened = parameters.real("midtone") == 0.32;
                     });
    settings->click();
    CHECK(opened);
    CHECK(active(*session) == id);
}

TEST_CASE("variants: a failed lazy read leaves the current edits and tree intact",
          "[app][variants]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 32, 1));
    session->branch_variant({}, QStringLiteral("Other"), {});
    auto copy = session->project_document();
    auto archive = copy->archive();
    auto& target = archive.snapshots.front();
    const auto id = target.variant->id;
    auto broken = std::make_shared<SnapshotSource>();
    broken->read = [](const auto&, const ExecutionContext&) -> SnapshotSource::State {
        throw DocumentError("unreadable test snapshot");
    };
    target.source = broken;
    target.document.reset();
    target.composite.reset();
    copy->set_archive(std::move(archive));
    ImageSession reopened({}, {copy, render_document(*copy, {})}, environment.devices,
                          environment.pool, environment.log);
    stretch(reopened, 0.41);
    const auto image = reopened.image();
    reopened.switch_variant(id);
    finish(reopened);
    CHECK(active(reopened) == active(*session));
    CHECK(reopened.image() == image);
    CHECK(reopened.document().history_position() == 1);
    CHECK(reopened.document().archive().snapshots.size() == 2);
    CHECK(reopened.modified());
}
