// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination (starbench/illumination.h) for stacks, and the search for the master flat
// of an image: made-up stacks with each keyword that marks one, the verdict for a stack (what it
// says and what it leaves out), a mosaic, edges no frame covered, the correction test of a
// stack; and made-up folders with flats beside the image, above it, in the subfolders of the
// usual names, of another size, two that fit, none, a folder that cannot be read, and the
// bounds.

#include "test_support.h"

#include <starbench/illumination.h>
#include <starbench/image_io.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <variant>
#include <vector>

namespace {

namespace fs = std::filesystem;

using starbench::IlluminationFindingKind;
using starbench::IlluminationFlatPlace;
using starbench::IlluminationReport;
using starbench::IlluminationSituation;
using starbench::Image;
using starbench::ImageMetadata;

constexpr std::size_t width = 480;
constexpr std::size_t height = 320;

double falloff(double x, double y) {
    const double r = std::hypot(x - 0.5 * width, y - 0.5 * height) /
                     (0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height)));
    return std::pow(std::cos(std::atan(0.3 * r)), 4.0);
}

/// A stack's background: sky times falloff and noise; samples of exactly 0 in a margin of the
/// given width at the left and top (no frame covered them).
Image stack_image(std::size_t margin = 0, double sky = 0.05) {
    Image image(width, height, 1);
    std::mt19937 random(5);
    std::normal_distribution<double> noise(0.0, 0.0002);
    auto samples = image.plane(0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            samples[y * width + x] =
                x < margin || y < margin
                    ? 0.0F
                    : static_cast<float>(sky * falloff(static_cast<double>(x) + 0.5,
                                                       static_cast<double>(y) + 0.5) +
                                         noise(random));
        }
    }
    return image;
}

Image flat_image() {
    Image flat(width, height, 1);
    auto samples = flat.plane(0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            samples[y * width + x] = static_cast<float>(
                0.5 * falloff(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5));
        }
    }
    flat.metadata().keywords.push_back({"IMAGETYP", std::string("Master Flat"), ""});
    return flat;
}

void add(ImageMetadata& metadata, std::string name, starbench::HeaderValue value) {
    metadata.keywords.push_back({std::move(name), std::move(value), ""});
}

void history(ImageMetadata& metadata, std::string text) {
    metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(text)});
}

const starbench::IlluminationFinding*
finding(const IlluminationReport& report, IlluminationFindingKind kind, std::size_t detail = 99) {
    for (const auto& item : report.findings) {
        if (item.kind == kind && (detail == 99 || item.detail == detail)) {
            return &item;
        }
    }
    return nullptr;
}

bool says(const IlluminationReport& report, const std::string& text) {
    return report.verdict.find(text) != std::string::npos;
}

} // namespace

TEST_CASE("the keywords that mark a stack", "[illumination][stack]") {
    struct Case {
        const char* name;
        starbench::HeaderValue value;
        std::size_t frames;
    };
    const std::vector<Case> counts{{"NCOMBINE", std::int64_t{40}, 40},
                                   {"STACKCNT", std::int64_t{25}, 25},
                                   {"NSTACK", 12.0, 12},
                                   {"SNAPSHOT", std::int64_t{8}, 8}};
    for (const Case& item : counts) {
        ImageMetadata header;
        add(header, "IMAGETYP", std::string("LIGHT"));
        add(header, item.name, item.value);
        const starbench::IlluminationHeader read = starbench::read_illumination_header(header);
        INFO(item.name);
        CHECK(read.stack);
        CHECK(read.situation == IlluminationSituation::stack);
        CHECK(read.frames == item.frames);
        CHECK(read.stack_evidence.find(item.name) == 0);
        CHECK_FALSE(read.flat_divided);
        CHECK_FALSE(read.mosaic);
    }
    // A count of 1 is a single frame.
    ImageMetadata single;
    add(single, "NCOMBINE", std::int64_t{1});
    CHECK(starbench::read_illumination_header(single).situation == IlluminationSituation::light);

    ImageMetadata stacked;
    add(stacked, "STACKED", true);
    CHECK(starbench::read_illumination_header(stacked).situation == IlluminationSituation::stack);
    CHECK(starbench::read_illumination_header(stacked).frames == 0);
    for (const char* type : {"MASTER STACK", "Master Light"}) {
        ImageMetadata typed;
        add(typed, "IMAGETYP", std::string(type));
        CHECK(starbench::read_illumination_header(typed).situation == IlluminationSituation::stack);
    }
    for (const char* entry : {"Starbench integrate_frames: average of 12 frames",
                              "Starbench drizzle_frames: square drizzle of 9 frames, scale 2"}) {
        ImageMetadata ours;
        history(ours, entry);
        const starbench::IlluminationHeader read = starbench::read_illumination_header(ours);
        CHECK(read.situation == IlluminationSituation::stack);
        CHECK(read.stack_evidence.find("HISTORY 'Starbench") == 0);
        CHECK_FALSE(read.mosaic);
    }
    ImageMetadata joined;
    history(joined, "Join Fields: 4 fields, feather 40 px");
    CHECK(starbench::read_illumination_header(joined).situation == IlluminationSituation::stack);
    CHECK(starbench::read_illumination_header(joined).mosaic);

    // A master flat counts its frames too, but stays a flat; a master dark is no stack of lights.
    ImageMetadata flat;
    add(flat, "IMAGETYP", std::string("Master Flat"));
    add(flat, "NCOMBINE", std::int64_t{30});
    CHECK(starbench::read_illumination_header(flat).situation == IlluminationSituation::flat);
    ImageMetadata dark;
    add(dark, "IMAGETYP", std::string("Master Dark"));
    add(dark, "NCOMBINE", std::int64_t{30});
    CHECK(starbench::read_illumination_header(dark).situation == IlluminationSituation::light);
    CHECK(starbench::read_illumination_header(dark).stack);

    // What says the frames were divided by a flat.
    const std::vector<std::pair<std::string, bool>> flats{
        {"Calibrated with a master flat, normalization of 0.512", true},
        {"Calibrated: bias/dark sub, flat division", true},
        {"divided by master flat flat_L.fits normalised by the mean", true},
        {"Calibrated with a master dark", false}};
    for (const auto& [entry, divided] : flats) {
        ImageMetadata header;
        add(header, "STACKCNT", std::int64_t{10});
        history(header, entry);
        const starbench::IlluminationHeader read = starbench::read_illumination_header(header);
        INFO(entry);
        CHECK(read.situation == IlluminationSituation::stack);
        CHECK(read.flat_divided == divided);
    }
    ImageMetadata calstat;
    add(calstat, "SNAPSHOT", std::int64_t{5});
    add(calstat, "CALSTAT", std::string("BDF"));
    CHECK(starbench::read_illumination_header(calstat).flat_divided);
    CHECK(starbench::read_illumination_header(calstat).flat_evidence == "CALSTAT 'BDF'");

    // A single frame with the same evidence is a flat-corrected image, whose flat the header
    // does not name; without it, a light.
    for (const auto& [entry, divided] : flats) {
        ImageMetadata header;
        history(header, entry);
        const starbench::IlluminationHeader read = starbench::read_illumination_header(header);
        INFO(entry);
        CHECK(read.situation ==
              (divided ? IlluminationSituation::corrected : IlluminationSituation::light));
        CHECK(read.offset_removed == divided);
        CHECK(read.evidence.empty() != divided);
    }
    ImageMetadata siril;
    history(siril, "Calibrated with a master flat, normalization of 0.512");
    CHECK(starbench::read_illumination_header(siril).evidence ==
          "HISTORY 'Calibrated with a master flat, normalization of 0.512'");
    CHECK(starbench::read_illumination_header(siril).flat_file.empty());
    CHECK(starbench::illumination_flat_wanted(starbench::read_illumination_header(siril),
                                              IlluminationSituation::corrected));
    ImageMetadata marked;
    add(marked, "CALSTAT", std::string("BDF"));
    CHECK(starbench::read_illumination_header(marked).situation ==
          IlluminationSituation::corrected);
    CHECK(starbench::read_illumination_header(marked).evidence == "CALSTAT 'BDF'");

    ImageMetadata local;
    history(local, "Starbench integrate_frames: average of 3 frames");
    history(local, "local normalisation for the result, reference reference.fits");
    CHECK(starbench::read_illumination_header(local).local_normalisation == "reference.fits");

    CHECK(starbench::illumination_situation_from_identifier("stack") ==
          IlluminationSituation::stack);
    CHECK(starbench::illumination_situation_identifier(IlluminationSituation::stack) == "stack");
    CHECK(starbench::illumination_finding_identifier(IlluminationFindingKind::stack) == "stack");
}

TEST_CASE("the verdict for a stack", "[illumination][stack]") {
    Image image = stack_image();
    add(image.metadata(), "NCOMBINE", std::int64_t{40});
    const IlluminationReport report = starbench::inspect_illumination(image, image.metadata());
    REQUIRE(report.situation == IlluminationSituation::stack);
    REQUIRE(report.situation_from_header);
    REQUIRE(report.judged);
    // The zero point is not known: no offset is assumed, and none is asked for.
    CHECK_FALSE(report.offset_known);
    CHECK(finding(report, IlluminationFindingKind::offset_unknown) == nullptr);
    // Whether a flat was used is not known, and said so.
    const auto* what = finding(report, IlluminationFindingKind::stack, 0);
    REQUIRE(what != nullptr);
    CHECK(what->size == 40.0);
    CHECK(says(report, "This is a stack of 40 frames; its header does not say whether"));
    CHECK(finding(report, IlluminationFindingKind::stack, 2) != nullptr);
    CHECK(finding(report, IlluminationFindingKind::stack, 3) != nullptr);
    CHECK(says(report, "zero point is not known"));
    CHECK(says(report, "lower limits"));
    // The falloff, in words of a stack; no words of a light, a flat or a corrected image.
    const auto* fell = finding(report, IlluminationFindingKind::falloff);
    REQUIRE(fell != nullptr);
    CHECK(fell->sentence.find("In the stack, the corners") == 0);
    CHECK_FALSE(says(report, "After the flat"));
    CHECK_FALSE(says(report, "Flats correct the falloff"));
    CHECK_FALSE(says(report, "at least as large"));
    // Dust: none found, and what that is worth in a stack.
    CHECK(report.dust_searched);
    CHECK(says(report, "was found in the stack"));
    CHECK(says(report, "blur dust shadows"));
    // No flat given: the test is offered only if the frames were divided by one.
    const auto* cannot = finding(report, IlluminationFindingKind::cannot_judge, 1);
    REQUIRE(cannot != nullptr);
    CHECK(cannot->sentence.find("If the frames were divided by a flat") == 0);
    CHECK_FALSE(report.correction);

    // The figures are those of the same image measured as a flat-corrected one: only the words
    // differ (no sample is 0 here).
    starbench::IlluminationOptions corrected;
    corrected.situation = IlluminationSituation::corrected;
    const IlluminationReport same =
        starbench::inspect_illumination(image, image.metadata(), corrected);
    CHECK(same.overall.fit.falloff == report.overall.fit.falloff);
    CHECK(same.overall.fit.falloff_error == report.overall.fit.falloff_error);
    CHECK(same.overall.tiles == report.overall.tiles);
    CHECK(same.map.values == report.map.values);

    // Chosen, on an image whose header says nothing.
    Image plain = stack_image();
    starbench::IlluminationOptions chosen;
    chosen.situation = IlluminationSituation::stack;
    const IlluminationReport as_chosen =
        starbench::inspect_illumination(plain, plain.metadata(), chosen);
    CHECK(as_chosen.situation == IlluminationSituation::stack);
    CHECK_FALSE(as_chosen.situation_from_header);
    CHECK(as_chosen.verdict.find("This is a stack; its header does not say") == 0);

    // A master bias or dark is not taken for a stack.
    const Image offset(width, height, 1);
    chosen.offset = &offset;
    CHECK_THROWS_AS(starbench::inspect_illumination(plain, plain.metadata(), chosen),
                    starbench::ParameterError);
}

TEST_CASE("a stack whose frames were divided by a flat, and its correction test",
          "[illumination][stack]") {
    Image image = stack_image();
    add(image.metadata(), "STACKCNT", std::int64_t{20});
    history(image.metadata(), "Calibrated with a master flat, normalization of 0.500");
    IlluminationReport report = starbench::inspect_illumination(image, image.metadata());
    REQUIRE(report.situation == IlluminationSituation::stack);
    CHECK(finding(report, IlluminationFindingKind::stack, 1) != nullptr);
    CHECK(says(report, "its header says they were divided by a flat (HISTORY 'Calibrated with"));
    const auto* cannot = finding(report, IlluminationFindingKind::cannot_judge, 1);
    REQUIRE(cannot != nullptr);
    CHECK(cannot->sentence.find("Give the master flat") == 0);

    // With its flat (the stack still holds the falloff, as if no flat had been used).
    const Image flat = flat_image();
    starbench::IlluminationOptions options;
    options.flat = &flat;
    options.flat_source = starbench::IlluminationFlatSource{
        .origin = starbench::IlluminationFlatOrigin::chosen, .place = std::nullopt, .name = {}};
    report = starbench::inspect_illumination(image, image.metadata(), options);
    REQUIRE(report.correction);
    CHECK(report.correction->tested);
    CHECK(report.flat_source);
    // What the test of a stack holds for; the flat's dust is not compared.
    CHECK(finding(report, IlluminationFindingKind::stack, 5) != nullptr);
    CHECK(says(report, "not turned against each other"));
    CHECK(finding(report, IlluminationFindingKind::remaining_dust) == nullptr);
    CHECK(report.correction->remaining_dust.empty());
    CHECK(report.correction->bright_dust.empty());
}

TEST_CASE("a mosaic has no single falloff", "[illumination][stack]") {
    Image image = stack_image();
    history(image.metadata(), "Join Fields: 2 fields, feather 20 px");
    const Image flat = flat_image();
    starbench::IlluminationOptions options;
    options.flat = &flat;
    const IlluminationReport report =
        starbench::inspect_illumination(image, image.metadata(), options);
    REQUIRE(report.situation == IlluminationSituation::stack);
    CHECK_FALSE(report.judged);
    CHECK(report.reason == starbench::IlluminationProblem::mosaic);
    CHECK(finding(report, IlluminationFindingKind::falloff) == nullptr);
    CHECK(finding(report, IlluminationFindingKind::centre) == nullptr);
    CHECK(report.excess.empty());
    CHECK_FALSE(report.dust_searched);
    CHECK_FALSE(report.correction);
    CHECK(says(report, "mosaic of several fields"));
    // The map and the tiles still show how even the background is.
    CHECK_FALSE(report.map.values.empty());
    CHECK(std::isfinite(report.overall.tiles[0]));
    CHECK(finding(report, IlluminationFindingKind::stack, 2) == nullptr);
}

TEST_CASE("edges of a stack that no frame covered are left out", "[illumination][stack]") {
    const IlluminationReport whole = [] {
        Image image = stack_image();
        add(image.metadata(), "NCOMBINE", std::int64_t{10});
        return starbench::inspect_illumination(image, image.metadata());
    }();
    Image edged = stack_image(14);
    add(edged.metadata(), "NCOMBINE", std::int64_t{10});
    const IlluminationReport report = starbench::inspect_illumination(edged, edged.metadata());
    REQUIRE(report.judged);
    REQUIRE(whole.judged);
    CHECK(report.overall.fit.falloff == Catch::Approx(whole.overall.fit.falloff).margin(0.004));
    CHECK(report.excess.empty());
    // The corner cell lies wholly in the margin: no level in a stack; measured as a light, its
    // zeros are its level.
    CHECK_FALSE(std::isfinite(report.overall.cells[0]));
    starbench::IlluminationOptions light;
    light.situation = IlluminationSituation::light;
    const IlluminationReport as_light =
        starbench::inspect_illumination(edged, edged.metadata(), light);
    CHECK(as_light.overall.cells[0] == Catch::Approx(0.0).margin(1e-9));
}

// --- The search for the master flat -------------------------------------------------------------

namespace {

/// Saves a small image with the keywords given as a FITS file.
void save_small(const fs::path& path, std::size_t w, std::size_t h,
                const std::vector<std::pair<std::string, starbench::HeaderValue>>& keywords) {
    Image image(w, h, 1);
    std::fill(image.plane(0).begin(), image.plane(0).end(), 0.5F);
    for (const auto& [name, value] : keywords) {
        image.metadata().keywords.push_back({name, value, ""});
    }
    fs::create_directories(path.parent_path());
    starbench::save_image(image, path);
}

ImageMetadata corrected_header(const std::string& flat_name = {}) {
    ImageMetadata header;
    add(header, "IMAGETYP", std::string("Light Frame"));
    add(header, "FILTER", std::string("L"));
    add(header, "XBINNING", std::int64_t{1});
    if (!flat_name.empty()) {
        history(header, "divided by master flat " + flat_name + " normalised by the mean");
    }
    return header;
}

const std::vector<std::pair<std::string, starbench::HeaderValue>> master_l{
    {"IMAGETYP", std::string("Master Flat")}, {"FILTER", std::string("L")}};

constexpr std::size_t w = 32;
constexpr std::size_t h = 24;

} // namespace

TEST_CASE("the flat the HISTORY names, beside and above", "[illumination][flat_search]") {
    const fs::path root = starbench::test::fresh_directory("illumination_search_named");
    const fs::path lights = root / "night" / "calibrated";
    const fs::path image = lights / "light_001.fits";
    save_small(image, w, h, {});

    // Beside the image.
    save_small(lights / "flat_L.fits", w, h, master_l);
    auto search =
        starbench::find_illumination_flat(image, w, h, 1, corrected_header("flat_L.fits"));
    CHECK(search.named == "flat_L.fits");
    REQUIRE(search.taken);
    CHECK(search.candidates[*search.taken].place == IlluminationFlatPlace::beside);
    CHECK(search.candidates[*search.taken].named);
    CHECK(search.folders.front() == fs::absolute(lights));
    fs::remove(lights / "flat_L.fits");

    // A folder in the HISTORY is not followed; the name, in any case, in a subfolder Masters.
    save_small(lights / "Masters" / "FLAT_L.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1,
                                               corrected_header("C:\\astro\\flat_L.fits"));
    CHECK(search.named == "flat_L.fits");
    REQUIRE(search.taken);
    CHECK(search.candidates[0].place == IlluminationFlatPlace::beside_folder);
    fs::remove_all(lights / "Masters");

    // In the folder above, and in its subfolder calibration.
    save_small(root / "night" / "flat_L.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header("flat_L.fits"));
    REQUIRE(search.taken);
    CHECK(search.candidates[0].place == IlluminationFlatPlace::above);
    fs::remove(root / "night" / "flat_L.fits");
    save_small(root / "night" / "calibration" / "flat_L.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header("flat_L.fits"));
    REQUIRE(search.taken);
    CHECK(search.candidates[0].place == IlluminationFlatPlace::above_folder);

    // The words of where it came from.
    const starbench::IlluminationFlatSource source{.origin =
                                                       starbench::IlluminationFlatOrigin::named,
                                                   .place = IlluminationFlatPlace::above_folder,
                                                   .name = "flat_L.fits"};
    CHECK(starbench::illumination_flat_source_words(source, search.candidates[0].path) ==
          "named by the image's HISTORY, found in the subfolder calibration of the folder above "
          "the image's");

    // The same name twice: none is taken.
    save_small(lights / "flat_L.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header("flat_L.fits"));
    CHECK(search.candidates.size() == 2);
    CHECK_FALSE(search.taken);
}

TEST_CASE("what does not fit, and several that fit", "[illumination][flat_search]") {
    const fs::path root = starbench::test::fresh_directory("illumination_search_fit");
    const fs::path image = root / "stack" / "result.fits";
    save_small(image, w, h, {});

    // Named, but of another size: refused, and nothing else fits.
    save_small(root / "stack" / "flat.fits", 2 * w, h, master_l);
    auto search = starbench::find_illumination_flat(image, w, h, 1, corrected_header("flat.fits"));
    CHECK_FALSE(search.taken);
    CHECK(search.candidates.empty());
    REQUIRE(search.refused.size() == 1);
    CHECK(search.refused[0].reason.find("another size") == 0);
    fs::remove(root / "stack" / "flat.fits");

    // Not named: masters of flats only, fitting in filter, binning, camera and kind.
    save_small(root / "stack" / "master_flat_R.fits", w, h,
               {{"IMAGETYP", std::string("Master Flat")}, {"FILTER", std::string("R")}});
    save_small(root / "stack" / "master_flat_bin2.fits", w, h,
               {{"IMAGETYP", std::string("Master Flat")}, {"XBINNING", std::int64_t{2}}});
    save_small(root / "stack" / "flat_0001.fits", w, h, {{"IMAGETYP", std::string("Flat")}});
    save_small(root / "stack" / "darkflat_master.fits", w, h,
               {{"IMAGETYP", std::string("Dark Flat")}});
    save_small(root / "stack" / "master_flat_cam.fits", w, h,
               {{"IMAGETYP", std::string("Master Flat")}, {"INSTRUME", std::string("Other")}});
    ImageMetadata header = corrected_header();
    add(header, "INSTRUME", std::string("Mine"));
    search = starbench::find_illumination_flat(image, w, h, 1, header);
    CHECK(search.named.empty());
    CHECK(search.candidates.empty());
    CHECK_FALSE(search.taken);
    std::vector<std::string> reasons;
    for (const auto& refusal : search.refused) {
        reasons.push_back(refusal.path.filename().string() + ": " + refusal.reason);
    }
    CHECK(reasons == std::vector<std::string>{
                         "darkflat_master.fits: IMAGETYP 'Dark Flat' names no flat",
                         "flat_0001.fits: a single flat frame, not a master",
                         "master_flat_R.fits: another filter: FILTER 'R', the image's 'L'",
                         "master_flat_bin2.fits: another binning: XBINNING 2, the image's 1",
                         "master_flat_cam.fits: another camera: INSTRUME 'Other', the image's "
                         "'Mine'"});

    // One that fits is taken; two are never guessed between.
    save_small(root / "stack" / "master_flat_L.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1, header);
    REQUIRE(search.taken);
    CHECK(search.candidates[0].path.filename() == "master_flat_L.fits");
    CHECK_FALSE(search.candidates[0].named);
    save_small(root / "masters" / "pp_flat_stacked.fits", w, h, {});
    search = starbench::find_illumination_flat(image, w, h, 1, header);
    REQUIRE(search.candidates.size() == 2);
    CHECK_FALSE(search.taken);
    CHECK(search.candidates[1].place == IlluminationFlatPlace::above_folder);

    // The verdict names them.
    Image corrected = stack_image();
    corrected.metadata() = corrected_header();
    starbench::IlluminationOptions options;
    options.situation = IlluminationSituation::corrected;
    options.flat_search = &search;
    const IlluminationReport report =
        starbench::inspect_illumination(corrected, corrected.metadata(), options);
    REQUIRE(report.flat_search);
    CHECK(says(report, "2 master flats there fit the image (master_flat_L.fits, "
                       "pp_flat_stacked.fits): choose the one"));

    // The named file not found: the one that fits is offered, not taken.
    fs::remove(root / "masters" / "pp_flat_stacked.fits");
    ImageMetadata named = corrected_header("gone.fits");
    add(named, "INSTRUME", std::string("Mine"));
    search = starbench::find_illumination_flat(image, w, h, 1, named);
    CHECK(search.named == "gone.fits");
    REQUIRE(search.candidates.size() == 1);
    CHECK_FALSE(search.candidates[0].named);
    CHECK_FALSE(search.taken);
}

TEST_CASE("the search stays in its folders and bounds", "[illumination][flat_search]") {
    const fs::path root = starbench::test::fresh_directory("illumination_search_bounds");
    const fs::path image = root / "a" / "image.fits";
    save_small(image, w, h, {});

    // None at all.
    auto search = starbench::find_illumination_flat(image, w, h, 1, corrected_header());
    CHECK(search.candidates.empty());
    CHECK(search.refused.empty());
    CHECK(search.folders.size() == 2);

    // A folder of another name, a deeper one, and a link are not looked in.
    save_small(root / "a" / "other" / "master_flat.fits", w, h, master_l);
    save_small(root / "a" / "masters" / "deep" / "master_flat.fits", w, h, master_l);
    save_small(root / "elsewhere" / "flats" / "master_flat.fits", w, h, master_l);
    std::error_code linked;
    fs::create_directory_symlink(root / "elsewhere" / "flats", root / "a" / "flats", linked);
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header());
    CHECK(search.candidates.empty());
    CHECK(search.headers_read == 0);

    // A folder that cannot be read is listed.
    const fs::path locked = root / "a" / "calib";
    fs::create_directories(locked);
    fs::permissions(locked, fs::perms::none);
    std::error_code probe;
    const fs::directory_iterator tried(locked, probe);
    const bool readable = !probe;
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header());
    fs::permissions(locked, fs::perms::owner_all);
    if (!readable) {
        CHECK(search.unreadable == std::vector<fs::path>{fs::absolute(locked)});
    }

    // More entries than the bound: the folder is passed over whole.
    const fs::path crowded = root / "a" / "process";
    fs::create_directories(crowded);
    for (std::size_t k = 0; k <= starbench::illumination_flat_most_entries; ++k) {
        std::ofstream(crowded / ("pp_light_" + std::to_string(k) + ".txt")) << "x";
    }
    save_small(crowded / "master_flat.fits", w, h, master_l);
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header());
    CHECK(search.bound_reached);
    CHECK(search.candidates.empty());
    REQUIRE_FALSE(search.refused.empty());
    CHECK(search.refused.back().reason.find("more than 1000 entries") == 0);
    fs::remove_all(crowded);

    // At most so many headers: none is taken then.
    for (std::size_t k = 0; k <= starbench::illumination_flat_most_headers; ++k) {
        save_small(root / "a" / ("master_flat_" + std::to_string(100 + k) + ".fits"), w, h,
                   master_l);
    }
    search = starbench::find_illumination_flat(image, w, h, 1, corrected_header());
    CHECK(search.headers_read == starbench::illumination_flat_most_headers);
    CHECK(search.bound_reached);
    CHECK(search.candidates.size() == starbench::illumination_flat_most_headers);
    CHECK_FALSE(search.taken);
}

TEST_CASE("when the flat is looked for", "[illumination][flat_search]") {
    starbench::IlluminationHeader header;
    CHECK(starbench::illumination_flat_wanted(header, IlluminationSituation::corrected));
    CHECK_FALSE(starbench::illumination_flat_wanted(header, IlluminationSituation::light));
    CHECK_FALSE(starbench::illumination_flat_wanted(header, IlluminationSituation::flat));
    // A stack only when its header names the flat or says one was used.
    CHECK_FALSE(starbench::illumination_flat_wanted(header, IlluminationSituation::stack));
    header.flat_divided = true;
    CHECK(starbench::illumination_flat_wanted(header, IlluminationSituation::stack));
    header.mosaic = true;
    CHECK_FALSE(starbench::illumination_flat_wanted(header, IlluminationSituation::stack));
}
