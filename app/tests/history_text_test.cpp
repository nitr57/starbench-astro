// SPDX-License-Identifier: GPL-3.0-or-later

// Words about the history: step descriptions without the layer while a document has a single
// layer, in the Edit menu, the log and the history panel; and the sentences on where a state is
// kept.

#include "app_test_support.h"
#include "history_panel.h"
#include "history_text.h"
#include "image_session.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QObject>

#include <memory>

using starbench::Document;
using starbench::Image;
using starbench::StateInfo;
using starbench::StateLocation;
using starbench::app::ImageSession;
using starbench::app::step_description;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

TEST_CASE("history text: the layer is left out while the document has a single layer",
          "[app][history_text]") {
    const auto& midtone = starbench::app::test::process("midtone_stretch");
    Document document(starbench::app::test::linear_image(40, 30, 1));
    document.apply(midtone, midtone.default_parameters());
    CHECK(document.history()[0].description == "Histogram Stretch on 'Image'");
    CHECK(step_description(document, 0) == QStringLiteral("Histogram Stretch"));

    // On the mask of the only layer.
    Image mask(40, 30, 1);
    for (float& sample : mask.samples()) {
        sample = 0.5F;
    }
    const starbench::LayerId image = document.active_layer();
    document.set_layer_mask(image, std::move(mask));
    document.set_active_layer(image, true);
    document.apply(midtone, midtone.default_parameters());
    CHECK(document.history()[2].description == "Histogram Stretch on the mask of 'Image'");
    CHECK(step_description(document, 2) == QStringLiteral("Histogram Stretch on the mask"));
    // Steps other than processes keep their words.
    CHECK(step_description(document, 1) ==
          QString::fromStdString(document.history()[1].description));

    // With a second layer, every step names its layer again, also the earlier ones.
    document.add_pixel_layer(starbench::app::test::linear_image(40, 30, 1, 2), "Stars", 1);
    CHECK(step_description(document, 0) == QStringLiteral("Histogram Stretch on 'Image'"));
    CHECK(step_description(document, 2) ==
          QStringLiteral("Histogram Stretch on the mask of 'Image'"));
    document.apply(midtone, midtone.default_parameters());
    CHECK(step_description(document, 4) == QStringLiteral("Histogram Stretch on 'Stars'"));
    // Back to one layer: shortened again.
    document.undo();
    document.undo();
    CHECK(document.layer_count() == 1);
    CHECK(step_description(document, 0) == QStringLiteral("Histogram Stretch"));

    // A layer whose name looks like more words is cut exactly at the engine's form.
    Document named(starbench::app::test::linear_image(40, 30, 1));
    named.rename_layer(named.active_layer(), "M31 on 'red'");
    named.apply(midtone, midtone.default_parameters());
    CHECK(step_description(named, 1) == QStringLiteral("Histogram Stretch"));
}

TEST_CASE("history text: the Edit menu, the log and the panel name the layer only with several",
          "[app][history_text]") {
    SessionEnvironment environment;
    const auto& midtone = starbench::app::test::process("midtone_stretch");
    QObject owner;

    // A single layer.
    auto single = environment.session(starbench::app::test::linear_image(40, 30, 3));
    REQUIRE(single->apply(&owner, midtone, midtone.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !single->busy(); }));
    CHECK(single->undo_description() == QStringLiteral("Histogram Stretch"));
    REQUIRE(single->undo(&owner));
    REQUIRE(wait_until([&] { return !single->busy(); }));
    CHECK(environment.log.entries().back().text ==
          QStringLiteral("Histogram Stretch was undone in test."));
    starbench::app::HistoryModel model;
    model.set_session(single.get());
    CHECK(model.index(1).data(Qt::DisplayRole).toString() == QStringLiteral("Histogram Stretch"));

    // Two layers: the session of a document with a second layer.
    auto document = std::make_shared<Document>(starbench::app::test::linear_image(40, 30, 3));
    document->add_pixel_layer(starbench::app::test::linear_image(40, 30, 3, 5), "Stars", 1);
    starbench::app::Rendition rendition = starbench::app::render_document(*document, {});
    auto layered = std::make_unique<ImageSession>(
        QStringLiteral("layered.xisf"),
        starbench::app::RenderedDocument{document, std::move(rendition)}, environment.devices,
        environment.pool, environment.log);
    REQUIRE(layered->apply(&owner, midtone, midtone.default_parameters(),
                           starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !layered->busy(); }));
    CHECK(layered->undo_description() == QStringLiteral("Histogram Stretch on 'Stars'"));
    REQUIRE(layered->undo(&owner));
    REQUIRE(wait_until([&] { return !layered->busy(); }));
    CHECK(environment.log.entries().back().text ==
          QStringLiteral("Histogram Stretch on 'Stars' was undone in layered."));
    model.set_session(layered.get());
    CHECK(model.index(2).data(Qt::DisplayRole).toString() ==
          QStringLiteral("Histogram Stretch on 'Stars'"));
}

TEST_CASE("history text: where a state is kept", "[app][history_text]") {
    using starbench::app::state_location_text;
    CHECK(state_location_text(StateInfo{}) ==
          QStringLiteral("In memory: choosing it is immediate."));
    CHECK(state_location_text(StateInfo{StateLocation::disk, 0.0, 311'000'000}) ==
          QStringLiteral("On disk: choosing it reads 311 MB back."));
    CHECK(state_location_text(StateInfo{StateLocation::recomputed, 0.42, 0}) ==
          QStringLiteral("Recomputed when chosen, by running again steps that took 0.4 s when "
                         "they ran."));
    CHECK(state_location_text(StateInfo{StateLocation::recomputed, 1.24, 5'000'000}) ==
          QStringLiteral("Recomputed when chosen from an image on disk (5 MB), by running again "
                         "steps that took 1.2 s when they ran."));
    CHECK(state_location_text(StateInfo{StateLocation::unavailable, 0.0, 0})
              .startsWith(QStringLiteral("No longer available: ")));
}
