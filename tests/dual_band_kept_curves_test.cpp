// SPDX-License-Identifier: GPL-3.0-or-later

// Dual-Band Separation with imported curves as an adjustment layer and as a step: the curves are
// settled into the parameters when the layer or the step is made (ProcessDeclaration::
// settle_files, processes/kept_curves.h), so that a render with or without the render cache,
// undo and redo, a copy of the document, a recomputed history step and a replay give the same
// pixels whatever the folder of imported curves comes to hold. Each test imports its curves into a
// folder of its own.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/dual_band.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CurveImportOptions;
using starbench::CurveKind;
using starbench::Document;
using starbench::Image;
using starbench::KeptCurveState;
using starbench::LayerId;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::Process;

namespace {

namespace fs = std::filesystem;

const Process& separation() { return *starbench::find_process(starbench::dual_band_identifier); }

/// A folder of imported curves for one test, set for the program while the object lives.
class CurveFolder {
  public:
    explicit CurveFolder(std::string_view name) : root_(starbench::test::fresh_directory(name)) {
        starbench::set_curve_folder(root_ / "imported");
    }
    ~CurveFolder() { starbench::set_curve_folder({}); }
    CurveFolder(const CurveFolder&) = delete;
    CurveFolder& operator=(const CurveFolder&) = delete;
    CurveFolder(CurveFolder&&) = delete;
    CurveFolder& operator=(CurveFolder&&) = delete;

    /// Imports (or imports again) a curve that passes ha in 650 to 664 nm, oiii in 494 to 508 nm
    /// and leak elsewhere from 380 to 720 nm, under the identifier.
    starbench::Curve import(const std::string& identifier, double ha, double oiii,
                            double leak = 0.0, CurveKind kind = CurveKind::filter) {
        const fs::path file = root_ / (identifier + "_" + std::to_string(files_++) + ".csv");
        {
            std::ofstream out(file);
            out << "wavelength_nm,value\n";
            for (int nm = 380; nm <= 720; nm += 2) {
                double value = leak;
                if (nm >= 494 && nm <= 508) {
                    value = oiii;
                }
                if (nm >= 650 && nm <= 664) {
                    value = ha;
                }
                out << nm << "," << value << "\n";
            }
        }
        CurveImportOptions options;
        options.kind = kind;
        options.identifier = identifier;
        return starbench::import_curve_file(file, options, true);
    }

    /// Imports a colour sensor of three overlapping channels under name_red, name_green and
    /// name_blue; shift moves the red channel's band.
    void import_sensor(const std::string& name, double shift = 0.0) {
        const std::array<std::string, 3> channels{"red", "green", "blue"};
        const std::array<double, 3> low{580.0 + shift, 470.0, 400.0};
        const std::array<double, 3> high{700.0, 600.0, 530.0};
        for (std::size_t c = 0; c < 3; ++c) {
            const fs::path file = root_ / (name + "_" + channels[c] + ".csv");
            {
                std::ofstream out(file);
                out << "wavelength_nm,value\n";
                for (int nm = 380; nm <= 720; nm += 2) {
                    const bool inside = nm >= low[c] && nm <= high[c];
                    out << nm << "," << (inside ? 0.9 : 0.05) << "\n";
                }
            }
            CurveImportOptions options;
            options.identifier = name + "_" + channels[c];
            (void)starbench::import_curve_file(file, options, true);
        }
    }

  private:
    fs::path root_;
    int files_ = 0;
};

/// A linear colour image of a faint background with noise and a nebula of both lines.
Image colour_image(unsigned seed = 3) {
    Image image(48, 36, 3);
    std::mt19937 generator(seed);
    std::normal_distribution<float> noise(0.0F, 0.004F);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const bool nebula = x > 18 && x < 30 && y > 12 && y < 24;
            const std::array<float, 3> level{nebula ? 0.3F : 0.08F, nebula ? 0.2F : 0.07F,
                                             nebula ? 0.18F : 0.06F};
            for (std::size_t c = 0; c < 3; ++c) {
                image.at(x, y, c) = level[c] + noise(generator);
            }
        }
    }
    return image;
}

ParameterSet with_filter_curve(const std::string& curve) {
    ParameterSet parameters = separation().default_parameters();
    parameters.set("matrix", std::string("filter_curve"));
    parameters.set("camera", std::string("colour"));
    parameters.set("filter_curve", curve);
    return parameters;
}

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return starbench::test::identical(x, y);
}

/// A render of a copy of the document without its render cache.
std::shared_ptr<const Image> fresh_render(const Document& document) {
    Document copy = document;
    copy.drop_render_cache();
    return copy.render();
}

/// The layer's pixels as the process gives them on the image, with the parameters as given.
Image applied(const Image& image, const ParameterSet& parameters) {
    Image result = image;
    separation().apply(result, parameters);
    return result;
}

} // namespace

TEST_CASE("dual band kept curves: a layer keeps its pixels when its curve is imported again",
          "[dual_band][kept_curves]") {
    CurveFolder folder("dual-band-kept-reimport");
    folder.import("my_dual_band", 0.9, 0.9);
    const Image image = colour_image();
    Document document(image);
    const LayerId layer =
        document.add_adjustment_layer(separation(), with_filter_curve("my_dual_band"), "Dual", 1);
    const std::shared_ptr<const Image> before = document.render();
    // The layer is what Apply gives with the curve as it was imported.
    const Image expected = applied(image, with_filter_curve("my_dual_band"));
    CHECK(same_samples(*before, expected));
    const ParameterSet kept = *document.layer(layer).parameters();
    CHECK_THAT(kept.text("kept_curves"),
               ContainsSubstring("# kept for: filter_curve my_dual_band"));

    // The same identifier, imported again with another O III transmission.
    folder.import("my_dual_band", 0.9, 0.2);
    const Image now = applied(image, with_filter_curve("my_dual_band"));
    REQUIRE_FALSE(same_samples(now, expected));

    // With and without the render cache, the layer shows what it holds.
    CHECK(same_samples(*document.render(), *before));
    CHECK(same_samples(*fresh_render(document), *before));
    Document limited = document;
    limited.set_render_cache_limit(0);
    CHECK(same_samples(*limited.render(), *before));
    CHECK(*document.layer(layer).parameters() == kept);

    // The window says that the imported curve differs now.
    const std::vector<starbench::KeptDualBandCurve> curves = starbench::kept_dual_band_curves(kept);
    REQUIRE(curves.size() == 1);
    CHECK(curves[0].parameter == "filter_curve");
    CHECK(curves[0].identifier == "my_dual_band");
    CHECK(curves[0].state == KeptCurveState::differs);

    // Undo and redo of the layer, and a copy of the document, keep it too.
    document.undo();
    document.redo();
    CHECK(same_samples(*fresh_render(document), *before));
    const Document copy = document;
    CHECK(same_samples(*fresh_render(copy), *before));

    // Another setting changed keeps the curve; the layer computes again with it.
    ParameterSet lower = kept;
    lower.set("pedestal", 2.0);
    document.set_adjustment_parameters(layer, lower);
    CHECK(document.layer(layer).parameters()->text("kept_curves") == kept.text("kept_curves"));
    CHECK(same_samples(*document.render(), applied(image, *document.layer(layer).parameters())));
    CHECK_FALSE(same_samples(*document.render(), *before));
    document.undo();
    CHECK(same_samples(*document.render(), *before));
}

TEST_CASE("dual band kept curves: taking the imported curve changes the layer",
          "[dual_band][kept_curves]") {
    CurveFolder folder("dual-band-kept-take");
    folder.import("my_dual_band", 0.9, 0.9);
    const Image image = colour_image(5);
    Document document(image);
    const LayerId layer =
        document.add_adjustment_layer(separation(), with_filter_curve("my_dual_band"), "Dual", 1);
    const std::shared_ptr<const Image> before = document.render();
    const ParameterSet kept = *document.layer(layer).parameters();

    // Nothing differs yet: taking the imported curves changes nothing.
    CHECK(starbench::with_imported_curves(kept) == kept);

    folder.import("my_dual_band", 0.9, 0.2);
    const ParameterSet taken = starbench::with_imported_curves(kept);
    CHECK(taken.text("kept_curves").empty());
    document.set_adjustment_parameters(layer, taken);
    const ParameterSet now = *document.layer(layer).parameters();
    CHECK_THAT(now.text("kept_curves"), ContainsSubstring("# kept for: filter_curve my_dual_band"));
    CHECK(now != kept);
    CHECK(starbench::kept_dual_band_curves(now).at(0).state == KeptCurveState::same);
    CHECK_FALSE(same_samples(*document.render(), *before));
    CHECK(same_samples(*document.render(), applied(image, with_filter_curve("my_dual_band"))));
    CHECK(document.history().back().kind == starbench::StepKind::set_adjustment_parameters);

    // Undo goes back to the curve that was kept.
    document.undo();
    CHECK(same_samples(*fresh_render(document), *before));
}

TEST_CASE("dual band kept curves: a layer whose curve was removed keeps working",
          "[dual_band][kept_curves]") {
    CurveFolder folder("dual-band-kept-removed");
    folder.import("my_dual_band", 0.8, 0.9);
    folder.import("my_glass", 0.95, 0.9, 0.5);
    folder.import_sensor("mycam");
    const Image image = colour_image(7);
    ParameterSet parameters = with_filter_curve("my_dual_band");
    parameters.set("colour_sensor", std::string("mycam"));
    parameters.set("glass", std::string("my_glass"));
    Document document(image);
    const LayerId layer = document.add_adjustment_layer(separation(), parameters, "Dual", 1);
    const std::shared_ptr<const Image> before = document.render();
    CHECK(same_samples(*before, applied(image, parameters)));
    const ParameterSet kept = *document.layer(layer).parameters();
    const std::vector<starbench::KeptDualBandCurve> curves = starbench::kept_dual_band_curves(kept);
    // The sensor's three channels, the glass and the filter.
    REQUIRE(curves.size() == 5);
    CHECK(curves[0].parameter == "colour_sensor");
    CHECK(curves[0].channel == "red");
    CHECK(curves[0].identifier == "mycam_red");

    for (const char* identifier :
         {"my_dual_band", "my_glass", "mycam_red", "mycam_green", "mycam_blue"}) {
        REQUIRE(starbench::remove_imported_curve(identifier));
    }
    for (const starbench::KeptDualBandCurve& curve : starbench::kept_dual_band_curves(kept)) {
        CHECK(curve.state == KeptCurveState::gone);
    }
    // Taking the imported curves cannot take what is gone.
    CHECK(starbench::with_imported_curves(kept) == kept);
    CHECK(same_samples(*fresh_render(document), *before));

    // The parameters stay valid, and another setting can still be changed.
    CHECK_FALSE(separation().check(kept));
    ParameterSet changed = kept;
    changed.set("balmer_decrement", 4.0);
    document.set_adjustment_parameters(layer, changed);
    CHECK(document.layer(layer).parameters()->text("kept_curves") == kept.text("kept_curves"));
    const Image moved = applied(image, *document.layer(layer).parameters());
    CHECK(same_samples(*fresh_render(document), moved));
    document.undo();
    CHECK(same_samples(*fresh_render(document), *before));
    document.redo();
    CHECK(same_samples(*fresh_render(document), moved));

    // As text, as a sequence or a file holds them, they read back the same.
    ParameterSet read = separation().default_parameters();
    for (const auto& declaration : separation().declaration().parameters) {
        read.set_from_text(declaration.identifier, kept.to_text(declaration.identifier));
    }
    CHECK(read == kept);

    // Without the kept curves, the choice that names a removed curve is refused, as before.
    ParameterSet bare = kept;
    bare.set("kept_curves", std::string());
    const std::optional<std::string> problem = separation().check(bare);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("is not available"));
    CHECK_THAT(*problem, ContainsSubstring("import it again"));
    Document another(image);
    CHECK_THROWS_AS(another.add_adjustment_layer(separation(), bare, "Dual", 1), ParameterError);
}

TEST_CASE("dual band kept curves: a recomputed step equals the applied one after the folder "
          "changed",
          "[dual_band][kept_curves][history]") {
    CurveFolder folder("dual-band-kept-history");
    folder.import("my_dual_band", 0.9, 0.9);
    const Image image = colour_image(11);
    const std::size_t bytes = image.sample_count() * sizeof(float);
    // Nothing stays in memory: the image the steps started from goes to disk, and the results
    // of the steps are recomputed from it.
    const fs::path directory = starbench::test::fresh_directory("dual-band-kept-history-store");
    starbench::HistoryStorage storage(starbench::HistorySettings{.memory_budget = 0,
                                                                 .directory = directory,
                                                                 .disk_budget = 100 * bytes,
                                                                 .recompute_limit = 1000.0});
    Document document(image, storage);
    document.apply(separation(), with_filter_curve("my_dual_band"));
    const Image separated = *document.layer_at(0).pixels();
    CHECK(same_samples(separated, applied(image, with_filter_curve("my_dual_band"))));
    const ParameterSet step = document.history().back().process->parameter_set(separation());
    CHECK_THAT(step.text("kept_curves"), ContainsSubstring("my_dual_band"));
    document.apply(*starbench::find_process("invert"),
                   starbench::find_process("invert")->default_parameters());
    storage.wait_until_idle();

    folder.import("my_dual_band", 0.9, 0.2);
    REQUIRE_FALSE(same_samples(applied(image, with_filter_curve("my_dual_band")), separated));
    // The separated state is recomputed from the image before it, with the kept curve.
    REQUIRE(document.state_info(1).location == starbench::StateLocation::recomputed);
    document.undo();
    storage.wait_until_idle();
    CHECK(same_samples(*document.layer_at(0).pixels(), separated));
    document.undo();
    document.redo();
    storage.wait_until_idle();
    CHECK(same_samples(*document.layer_at(0).pixels(), separated));

    // A replay on another document, after the curve is gone, gives the same.
    REQUIRE(starbench::remove_imported_curve("my_dual_band"));
    Document other(image);
    starbench::ProcessSequence sequence = document.process_sequence();
    sequence.steps.resize(1);
    other.replay(sequence);
    CHECK(same_samples(*other.layer_at(0).pixels(), separated));
}

TEST_CASE("dual band kept curves: only imported curves are kept, and only while chosen",
          "[dual_band][kept_curves]") {
    CurveFolder folder("dual-band-kept-choices");
    folder.import("my_dual_band", 0.9, 0.9);
    folder.import("other_dual_band", 0.7, 0.9);
    const Image image = colour_image(13);
    Document document(image);

    // Built-in and collection curves are kept by their identifier alone.
    ParameterSet built_in = separation().default_parameters();
    built_in.set("matrix", std::string("filter_bands"));
    built_in.set("camera", std::string("colour"));
    const LayerId plain = document.add_adjustment_layer(separation(), built_in, "Bands", 1);
    CHECK(*document.layer(plain).parameters() == built_in);
    CHECK(starbench::kept_dual_band_curves(built_in).empty());

    const LayerId layer =
        document.add_adjustment_layer(separation(), with_filter_curve("my_dual_band"), "Dual", 2);
    const ParameterSet kept = *document.layer(layer).parameters();

    // The coefficients do not use the curve, which stays kept while the choice names it.
    ParameterSet coefficients = kept;
    coefficients.set("matrix", std::string("coefficients"));
    document.set_adjustment_parameters(layer, coefficients);
    CHECK(document.layer(layer).parameters()->text("kept_curves") == kept.text("kept_curves"));
    folder.import("my_dual_band", 0.9, 0.3);
    ParameterSet back = *document.layer(layer).parameters();
    back.set("matrix", std::string("filter_curve"));
    document.set_adjustment_parameters(layer, back);
    CHECK(*document.layer(layer).parameters() == kept);

    // Another curve chosen is taken from the folder, and the one before is no longer kept.
    ParameterSet other = kept;
    other.set("filter_curve", std::string("other_dual_band"));
    document.set_adjustment_parameters(layer, other);
    const std::string text = document.layer(layer).parameters()->text("kept_curves");
    CHECK_THAT(text, ContainsSubstring("# kept for: filter_curve other_dual_band"));
    CHECK_THAT(text, !ContainsSubstring("my_dual_band"));

    // Kept curves that cannot be read are refused by the check.
    ParameterSet broken = kept;
    broken.set("kept_curves", std::string("wavelength_nm,value\n500,1\n"));
    const std::optional<std::string> problem = separation().check(broken);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("kept_curves"));
}

TEST_CASE("dual band kept curves: a call without a document reads the folder at the call",
          "[dual_band][kept_curves]") {
    CurveFolder folder("dual-band-kept-call");
    folder.import("my_dual_band", 0.9, 0.9);
    const Image image = colour_image(17);
    const Image first = applied(image, with_filter_curve("my_dual_band"));
    folder.import("my_dual_band", 0.9, 0.2);
    const Image second = applied(image, with_filter_curve("my_dual_band"));
    CHECK_FALSE(same_samples(first, second));
    // The lines as images of their own, likewise.
    const starbench::DualBandSeparation lines =
        starbench::separate_dual_band(image, "nebula", with_filter_curve("my_dual_band"));
    CHECK(lines.h_alpha.at(20, 15, 0) == second.at(20, 15, 0));

    // Settled parameters give the pixels of the curve as it was when they were settled.
    Document document(image);
    document.apply(separation(), with_filter_curve("my_dual_band"));
    const ParameterSet settled = document.history().back().process->parameter_set(separation());
    folder.import("my_dual_band", 0.5, 0.9);
    CHECK(same_samples(applied(image, settled), second));
}
