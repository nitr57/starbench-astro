// SPDX-License-Identifier: GPL-3.0-or-later

// The memory budget of the render caches of all open images: its division among the images,
// the setting (Automatic or a value, stored, refused values) with an injected amount of physical
// memory, the settings dialog, the main window applying it to open images, and what showing and
// hiding layers computes under the old fixed limit and under the automatic budget.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "render_cache_budget.h"
#include "settings.h"
#include "settings_dialog.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPushButton>
#include <QSettings>
#include <QTest>
#include <QThreadPool>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::app::automatic_render_cache_budget;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::RenderCacheBudget;
using starbench::app::Settings;
using starbench::app::SettingsDialog;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t gib = std::size_t{1} << 30U;
constexpr std::size_t width = 16;
constexpr std::size_t height = 12;
constexpr std::size_t image_bytes = width * height * 3 * sizeof(float);

const Process& stretch() { return starbench::app::test::process("midtone_stretch"); }

ParameterSet midtone(double value) {
    ParameterSet parameters = stretch().default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// A document of an image with three adjustment layers A, B and C, from the bottom.
struct Stack {
    explicit Stack(unsigned seed)
        : document(starbench::app::test::linear_image(width, height, 3, seed)) {
        for (std::size_t i = 0; i < 3; ++i) {
            layers.push_back(document.add_adjustment_layer(
                stretch(), midtone(0.2 + 0.1 * static_cast<double>(i)), "Layer", i + 1));
        }
    }

    /// Renders and returns how many layers the render computed.
    std::size_t render() {
        static_cast<void>(document.render());
        return document.last_render_statistics().computed_layers;
    }

    Document document;
    std::vector<LayerId> layers;
};

/// A member of a budget for each stack, owned by owners.
void add_all(RenderCacheBudget& budget, std::vector<std::unique_ptr<Stack>>& stacks,
             std::vector<std::unique_ptr<QObject>>& owners) {
    for (auto& stack : stacks) {
        owners.push_back(std::make_unique<QObject>());
        Document* document = &stack->document;
        budget.add(RenderCacheBudget::Member{
            .owner = owners.back().get(),
            .memory = [document] { return document->render_cache_memory(); },
            .set_limit =
                [document](std::size_t bytes) { document->set_render_cache_limit(bytes); }});
    }
}

} // namespace

TEST_CASE("render cache budget: the images together stay within it, the one used last first",
          "[app][render_cache]") {
    std::vector<std::unique_ptr<Stack>> stacks;
    for (unsigned seed = 1; seed <= 3; ++seed) {
        stacks.push_back(std::make_unique<Stack>(seed));
    }
    std::vector<std::unique_ptr<QObject>> owners;
    // Room for five composites: each image needs three.
    RenderCacheBudget budget(5 * image_bytes);
    add_all(budget, stacks, owners);
    CHECK(budget.order() ==
          std::vector<const QObject*>{owners[2].get(), owners[1].get(), owners[0].get()});

    // Each image renders as the one used last, as the active one does; after each render the
    // limits are applied again, as after a step of a session.
    for (std::size_t round = 0; round < 2; ++round) {
        for (std::size_t i = 0; i < stacks.size(); ++i) {
            budget.use(owners[i].get());
            CHECK(stacks[i]->document.render_cache_limit() == 5 * image_bytes);
            static_cast<void>(stacks[i]->render());
            budget.rebalance();
            CHECK(stacks[i]->document.render_cache_memory() == 3 * image_bytes);
            CHECK(budget.memory() <= budget.budget());
        }
    }
    // The image used before the last keeps what the last leaves; the oldest has nothing.
    CHECK(stacks[1]->document.render_cache_memory() == 2 * image_bytes);
    CHECK(stacks[0]->document.render_cache_memory() == 0);

    // Hidden layers keep their composites within the budget as well.
    stacks[2]->document.set_layer_visible(stacks[2]->layers[2], false);
    CHECK(stacks[2]->render() == 0);
    budget.rebalance();
    CHECK(budget.memory() <= budget.budget());

    // A smaller budget applies at once; a closed image leaves it.
    budget.set_budget(2 * image_bytes);
    CHECK(budget.memory() <= 2 * image_bytes);
    owners[2].reset();
    CHECK(budget.order() == std::vector<const QObject*>{owners[1].get(), owners[0].get()});
    CHECK(stacks[1]->document.render_cache_limit() == 2 * image_bytes);
}

TEST_CASE("render cache budget: switching between images that fit together computes nothing",
          "[app][render_cache]") {
    std::vector<std::unique_ptr<Stack>> stacks;
    stacks.push_back(std::make_unique<Stack>(1));
    stacks.push_back(std::make_unique<Stack>(2));
    std::vector<std::unique_ptr<QObject>> owners;
    RenderCacheBudget budget(6 * image_bytes);
    add_all(budget, stacks, owners);
    for (std::size_t i = 0; i < 2; ++i) {
        budget.use(owners[i].get());
        CHECK(stacks[i]->render() == 3);
        budget.rebalance();
    }
    for (int round = 0; round < 3; ++round) {
        for (std::size_t i = 0; i < 2; ++i) {
            budget.use(owners[i].get());
            CHECK(stacks[i]->render() == 0);
            budget.rebalance();
            CHECK(budget.memory() == 6 * image_bytes);
        }
    }
}

TEST_CASE("render cache budget: Automatic is a quarter of the memory, at least 2 GiB",
          "[app][render_cache][settings]") {
    CHECK(automatic_render_cache_budget(64 * gib) == 16 * gib);
    CHECK(automatic_render_cache_budget(16 * gib) == 4 * gib);
    CHECK(automatic_render_cache_budget(4 * gib) == Document::default_render_cache_limit);
    // Unknown.
    CHECK(automatic_render_cache_budget(0) == 2 * gib);
}

TEST_CASE("render cache budget: the setting is stored, read back, and refused values fall back to "
          "Automatic",
          "[app][render_cache][settings]") {
    TestSettings test(QStringLiteral("render-cache-budget"));
    Settings& settings = test.settings;
    settings.set_physical_memory(32 * gib);
    std::size_t changes = 0;
    QObject::connect(&settings, &Settings::render_cache_changed, [&] { ++changes; });

    // Nothing stored: Automatic.
    CHECK_FALSE(settings.render_cache_choice());
    CHECK(settings.render_cache_budget() == 8 * gib);
    settings.set_physical_memory(64 * gib);
    CHECK(changes == 1);
    CHECK(settings.render_cache_budget() == 16 * gib);

    // A value, stored in the file and read back by new settings on the same file.
    settings.set_render_cache_choice(3 * gib);
    CHECK(changes == 2);
    CHECK(settings.render_cache_choice() == 3 * gib);
    CHECK(settings.render_cache_budget() == 3 * gib);
    CHECK(test.store.value(QStringLiteral("memory/render_cache_budget")).toULongLong() == 3 * gib);

    // Refused values: not a number, below the least, above the memory.
    test.store.setValue(QStringLiteral("memory/render_cache_budget"), QStringLiteral("much"));
    CHECK_FALSE(settings.render_cache_choice());
    CHECK(settings.render_cache_budget() == 16 * gib);
    test.store.setValue(QStringLiteral("memory/render_cache_budget"),
                        qulonglong{Settings::least_render_cache_budget - 1});
    CHECK_FALSE(settings.render_cache_choice());
    test.store.setValue(QStringLiteral("memory/render_cache_budget"), qulonglong{65 * gib});
    CHECK_FALSE(settings.render_cache_choice());
    CHECK(settings.render_cache_budget() == 16 * gib);

    // Automatic again: nothing stored.
    settings.set_render_cache_choice(std::nullopt);
    CHECK_FALSE(test.store.contains(QStringLiteral("memory/render_cache_budget")));
    CHECK(settings.render_cache_budget() == 16 * gib);
}

TEST_CASE("render cache budget: the settings dialog shows Automatic and stores a value",
          "[app][render_cache][settings]") {
    TestSettings test(QStringLiteral("render-cache-dialog"));
    test.settings.set_physical_memory(32 * gib);
    SettingsDialog dialog(test.settings);
    auto* box = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("render_cache_budget"));
    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    REQUIRE(box != nullptr);
    REQUIRE(buttons != nullptr);
    CHECK(box->value() == 0.0);
    CHECK(box->text() == QStringLiteral("Automatic"));
    CHECK(box->maximum() == 32.0);

    // OK without a change keeps Automatic.
    buttons->button(QDialogButtonBox::Ok)->click();
    CHECK_FALSE(test.settings.render_cache_choice());

    box->setValue(6.5);
    buttons->button(QDialogButtonBox::Ok)->click();
    CHECK(test.settings.render_cache_choice() == 13 * gib / 2);

    // A value below the least is taken as the least.
    SettingsDialog second(test.settings);
    auto* second_box = second.findChild<QDoubleSpinBox*>(QStringLiteral("render_cache_budget"));
    CHECK(second_box->value() == 6.5);
    second_box->setValue(0.2);
    second.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(test.settings.render_cache_choice() == Settings::least_render_cache_budget);

    // Restore Defaults shows Automatic, which OK stores.
    SettingsDialog third(test.settings);
    auto* third_buttons = third.findChild<QDialogButtonBox*>();
    third_buttons->button(QDialogButtonBox::RestoreDefaults)->click();
    CHECK(third.findChild<QDoubleSpinBox*>(QStringLiteral("render_cache_budget"))->value() == 0.0);
    third_buttons->button(QDialogButtonBox::Ok)->click();
    CHECK_FALSE(test.settings.render_cache_choice());
}

TEST_CASE("render cache budget: the main window applies it to the open images, the active first",
          "[app][render_cache]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_render_cache_budget");
    starbench::save_image(starbench::app::test::linear_image(width, height, 3, 1),
                          directory / "one.fits");
    starbench::save_image(starbench::app::test::linear_image(width, height, 3, 2),
                          directory / "two.fits");
    QThreadPool pool;
    TestSettings test(QStringLiteral("render-cache-window"));
    test.settings.set_physical_memory(16 * gib);
    MainWindow window(pool, test.settings);
    window.set_confirm_discard(false);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    RenderCacheBudget& budget = window.render_cache_budget();
    CHECK(budget.budget() == 4 * gib);
    test.settings.set_render_cache_choice(gib);
    CHECK(budget.budget() == gib);

    const auto open = [&](const char* name) {
        window.open_files({QString::fromStdString((directory / name).string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        return opened;
    };
    ImageWindow* first = open("one.fits");
    ImageWindow* second = open("two.fits");
    ImageSession& one = first->session();
    ImageSession& two = second->session();
    CHECK(budget.order().front() == &two);
    CHECK(two.document().render_cache_limit() == gib);

    // Three adjustment layers in each.
    QObject owner;
    for (ImageSession* session : {&one, &two}) {
        for (int i = 0; i < 3; ++i) {
            REQUIRE(session->add_adjustment_layer(&owner, stretch(), midtone(0.2 + 0.1 * i)));
            REQUIRE(wait_until([&] { return !session->busy(); }));
        }
    }
    CHECK(one.render_cache_memory() == 3 * image_bytes);
    CHECK(two.render_cache_memory() == 3 * image_bytes);

    // A budget of four composites: the active image keeps its three, the other one, the input of
    // its active top layer.
    budget.set_budget(4 * image_bytes);
    CHECK(two.render_cache_memory() == 3 * image_bytes);
    CHECK(one.render_cache_memory() == image_bytes);
    CHECK(budget.memory() <= budget.budget());

    // Activating the first makes it first; after its next render, the other gives way.
    auto* workspace = window.findChild<QMdiArea*>(QStringLiteral("workspace"));
    REQUIRE(workspace != nullptr);
    for (QMdiSubWindow* sub : workspace->subWindowList()) {
        if (sub->widget() == first) {
            workspace->setActiveSubWindow(sub);
        }
    }
    REQUIRE(window.active_image_window() == first);
    CHECK(budget.order().front() == &one);
    CHECK(one.document().render_cache_limit() == 4 * image_bytes);
    // Hiding the top layer computes nothing, showing it again the top layer alone.
    REQUIRE(one.set_layer_visible(&owner, one.document().layer_at(3).id(), false));
    REQUIRE(wait_until([&] { return !one.busy(); }));
    CHECK(one.document().last_render_statistics().computed_layers == 0);
    CHECK(budget.memory() <= budget.budget());
    REQUIRE(one.set_layer_visible(&owner, one.document().layer_at(3).id(), true));
    REQUIRE(wait_until([&] { return !one.busy(); }));
    CHECK(one.document().last_render_statistics().computed_layers == 1);
    CHECK(budget.memory() <= budget.budget());
    CHECK(one.render_cache_memory() == 2 * image_bytes);

    // A change of the setting applies at once.
    test.settings.set_render_cache_choice(std::nullopt);
    CHECK(budget.budget() == 4 * gib);
    CHECK(one.document().render_cache_limit() == 4 * gib);
}

TEST_CASE("render cache budget: showing and hiding layers under the old limit and Automatic",
          "[app][render_cache]") {
    // The measurements of a colour image of 60 megapixels (9504 × 6336, 0.67 GiB a composite)
    // with three adjustment layers, scaled to a small image: the limit is given as the same
    // number of composites. The old fixed limit of 2 GiB holds two such composites; Automatic
    // on a computer of 16 GiB holds 4 GiB, five of them.
    const double composite = 9504.0 * 6336.0 * 3.0 * sizeof(float);
    const auto composites = [&](std::size_t bytes) {
        return static_cast<std::size_t>(static_cast<double>(bytes) / composite);
    };
    const std::size_t old_limit = composites(Document::default_render_cache_limit);
    const std::size_t automatic = composites(automatic_render_cache_budget(16 * gib));
    CHECK(old_limit == 2);
    CHECK(automatic == 5);

    // What a render computes when C (the top) and B (the middle) are hidden and shown, twice.
    const auto toggles = [](std::size_t limit) {
        Stack stack(1);
        stack.document.set_render_cache_limit(limit * image_bytes);
        stack.document.set_active_layer(stack.layers[2]);
        std::vector<std::size_t> computed{stack.render()};
        for (const std::size_t layer :
             {std::size_t{2}, std::size_t{2}, std::size_t{1}, std::size_t{1}}) {
            stack.document.set_layer_visible(stack.layers[layer], false);
            computed.push_back(stack.render());
            stack.document.set_layer_visible(stack.layers[layer], true);
            computed.push_back(stack.render());
        }
        return computed;
    };
    // The top costs nothing either way; the middle computes the layer below it and the top
    // under the old limit, only the top with Automatic.
    CHECK(toggles(old_limit) == std::vector<std::size_t>{3, 0, 0, 0, 0, 2, 2, 2, 2});
    CHECK(toggles(automatic) == std::vector<std::size_t>{3, 0, 0, 0, 0, 1, 1, 1, 1});
}
