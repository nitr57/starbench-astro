// SPDX-License-Identifier: GPL-3.0-or-later

// Project files (starbench/project_file.h): round trips of every attribute, the composite as
// other readers see it, newer and unknown contents, a changed composite, a header rewritten by
// another program, damaged files, block checksums, subblocks stored as they are, the reader's
// limits on nesting and identifiers. The documents are made up here; no image data of the
// repository.

#include "document_test_support.h"
#include "test_support.h"

#include "external/sha256.h"
#include "io/binary_file.h"
#include "io/save_progress.h"
#include "io/sha_digest.h"
#include "io/xxh64.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/project_file.h>
#include <starbench/version.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <libxisf.h>
#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <random>
#include <regex>
#include <span>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::BlendMode;
using starbench::Document;
using starbench::Image;
using starbench::ImageIoError;
using starbench::LayerId;
using starbench::ProjectProblem;
using starbench::ProjectReading;

namespace {

// A test image whose samples run through the values given, then repeat with a small step.
Image test_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                 std::initializer_list<float> special = {}) {
    Image image(width, height, channels);
    auto samples = image.samples();
    std::uint32_t state = seed * 2654435761U + 1U;
    for (float& sample : samples) {
        state = state * 1664525U + 1013904223U;
        sample = static_cast<float>(state >> 8U) / static_cast<float>(1U << 24U);
    }
    std::size_t at = 0;
    for (const float value : special) {
        samples[at++ % samples.size()] = value;
    }
    return image;
}

// A NaN with a payload, to see that it is kept bit for bit.
float payload_nan() { return std::bit_cast<float>(std::uint32_t{0x7FC01234U}); }

const starbench::Process& listed(std::string_view identifier) {
    const starbench::Process* process = starbench::find_process(identifier);
    REQUIRE(process != nullptr);
    return *process;
}

// A document with every kind of content a project keeps: a layer of each blend mode, masks
// switched on and off, nested groups with a mask, clipped and adjustment layers with
// parameters, hidden layers, names that need escaping, samples beyond 0 to 1, infinities and a
// NaN, a selection inverted and switched off, header keywords and an ICC profile, and the mask
// of a layer chosen.
Document rich_document() {
    constexpr std::size_t width = 9;
    constexpr std::size_t height = 7;
    Image base = test_image(width, height, 3, 1,
                            {3.5F, -0.25F, payload_nan(), std::numeric_limits<float>::infinity(),
                             -std::numeric_limits<float>::infinity(), -0.0F, 1e-40F});
    base.metadata().keywords = {
        {"OBJECT", std::string("M 42 & <friends>"), "target"},
        {"EXPOSURE", std::int64_t{300}, "seconds"},
        {"GAIN", 1.25, ""},
    };
    for (int i = 0; i < 200; ++i) {
        base.metadata().icc_profile.push_back(static_cast<std::byte>(i * 7));
    }
    Document document(std::move(base));
    unsigned seed = 2;
    for (const BlendMode mode : starbench::all_blend_modes()) {
        starbench::NewPixelLayer settings;
        settings.blend_mode = mode;
        settings.opacity = 0.1 + 0.85 * static_cast<double>(seed % 7) / 7.0;
        document.add_pixel_layer(test_image(width, height, 3, seed++, {2.0F}),
                                 "Mode " + std::string(starbench::blend_mode_identifier(mode)),
                                 document.layer_count(), settings);
    }
    starbench::NewPixelLayer screen;
    screen.blend_mode = BlendMode::screen;
    screen.opacity = 0.75;
    const LayerId stars = document.add_pixel_layer(test_image(width, height, 3, 50),
                                                   "Stars \"bright\" <&> \xC3\xA9toiles",
                                                   document.layer_count(), screen);
    document.set_layer_mask(stars, test_image(width, height, 1, 51, {0.0F, 1.0F}));
    document.set_layer_mask_enabled(stars, false);
    const LayerId curves = document.add_adjustment_layer(
        listed("curves"),
        [] {
            starbench::ParameterSet parameters = listed("curves").default_parameters();
            for (const auto& parameter : parameters.declaration().parameters) {
                if (std::holds_alternative<starbench::PointListParameter>(parameter.kind)) {
                    parameters.set_from_text(parameter.identifier, "0,0; 0.25,0.31; 1,1");
                    break;
                }
            }
            return parameters;
        }(),
        "Curves", document.position_of(stars) + 1, true);
    document.set_layer_opacity(curves, 0.65);
    const LayerId glow = document.group_layer(stars, "Glow\tgroup");
    document.set_layer_opacity(glow, 0.37);
    document.set_layer_mask(glow, test_image(width, height, 1, 52));
    const LayerId outer = document.group_layer(glow, "Outer");
    document.set_layer_visible(outer, true);
    const LayerId hidden = document.add_pixel_layer(test_image(width, height, 3, 53), "Hidden",
                                                    document.layer_count());
    document.set_layer_visible(hidden, false);
    starbench::ParameterSet midtones = listed("midtone_stretch").default_parameters();
    midtones.set_from_text("midtone", "0.3");
    const LayerId stretch = document.add_adjustment_layer(listed("midtone_stretch"), midtones,
                                                          "Stretch", document.layer_count());
    document.set_layer_opacity(stretch, 0.5);
    document.set_selection(test_image(width, height, 1, 54, {0.0F, 1.0F}));
    document.invert_selection();
    document.set_selection_enabled(false);
    document.set_active_layer(stars, true);
    return document;
}

// The composite as the program saves it: the document's metadata with a display function.
Image composite_of(Document& document) {
    Image composite = document.flattened_image();
    starbench::DisplayFunction function;
    for (auto& channel : function.channels) {
        channel.midtones = 0.25;
        channel.shadows = 0.01;
    }
    composite.metadata().display_function = function;
    return composite;
}

std::string read_bytes(const std::filesystem::path& path) {
    return starbench::test::read_file(path);
}

std::uint32_t header_length(const std::string& file) {
    std::uint32_t length = 0;
    std::memcpy(&length, file.data() + 8, sizeof(length));
    return length;
}

std::string header_xml(const std::string& file) {
    const std::string header = file.substr(16, header_length(file));
    return header.substr(0, header.find('\0'));
}

// The file with its XML header edited in place: the header keeps its length, the padding after
// the XML taking up the difference, so the attachments stay where they are.
void edit_header(const std::filesystem::path& path, const std::string& from,
                 const std::string& to) {
    std::string file = read_bytes(path);
    const std::uint32_t length = header_length(file);
    std::string xml = header_xml(file);
    const auto at = xml.find(from);
    REQUIRE(at != std::string::npos);
    xml.replace(at, from.size(), to);
    REQUIRE(xml.size() <= length);
    xml.append(length - xml.size(), '\0');
    file.replace(16, length, xml);
    starbench::test::write_file(path, file);
}

// The attachment of the first element whose start tag begins with the text: position and size.
std::pair<std::size_t, std::size_t> attachment_of(const std::string& xml, const std::string& tag) {
    const auto start = xml.find(tag);
    REQUIRE(start != std::string::npos);
    static const std::regex location(R"(location="attachment:(\d+):(\d+)\")");
    std::smatch match;
    const std::string rest = xml.substr(start);
    REQUIRE(std::regex_search(rest, match, location));
    return {std::stoull(match[1].str()), std::stoull(match[2].str())};
}

// The number of attached blocks if each has the SHA-256 checksum of its bytes as stored, 0 if
// none has a checksum.
std::size_t checked_blocks(const std::string& file) {
    const std::string xml = header_xml(file);
    static const std::regex element(R"rx(<[^>]*location="attachment:(\d+):(\d+)"[^>]*>)rx");
    static const std::regex checksum(R"rx( checksum="sha-256:([0-9a-f]{64})")rx");
    std::size_t blocks = 0;
    std::size_t with = 0;
    for (auto match = std::sregex_iterator(xml.begin(), xml.end(), element);
         match != std::sregex_iterator(); ++match) {
        ++blocks;
        const std::string tag = match->str();
        std::smatch digest;
        if (std::regex_search(tag, digest, checksum)) {
            ++with;
            const std::string stored =
                file.substr(std::stoull((*match)[1].str()), std::stoull((*match)[2].str()));
            CAPTURE(tag);
            CHECK(digest[1].str() ==
                  starbench::detail::sha_hex(starbench::detail::ShaAlgorithm::sha256,
                                             std::as_bytes(std::span<const char>(stored))));
        }
    }
    REQUIRE(blocks > 0);
    CHECK((with == 0 || with == blocks));
    return with;
}

// What a header editor of another program does to add a keyword: the header grows, and every
// attachment moves by as much.
void add_keyword_moving_attachments(const std::filesystem::path& path) {
    const std::string file = read_bytes(path);
    const std::uint32_t length = header_length(file);
    std::string xml = header_xml(file);
    const std::string keyword = R"(<FITSKeyword name="OBSERVER" value="'Somebody'" comment=""/>)";
    const auto image_end = xml.find('>', xml.find("<Image "));
    xml.insert(image_end + 1, keyword);
    constexpr std::size_t shift = 4096;
    static const std::regex location(R"(attachment:(\d+):)");
    std::string moved;
    auto begin = std::sregex_iterator(xml.begin(), xml.end(), location);
    std::size_t last = 0;
    for (auto match = begin; match != std::sregex_iterator(); ++match) {
        moved += xml.substr(last, static_cast<std::size_t>(match->position()) - last);
        moved += "attachment:" + std::to_string(std::stoull((*match)[1].str()) + shift) + ":";
        last = static_cast<std::size_t>(match->position() + match->length());
    }
    moved += xml.substr(last);
    const std::size_t new_length = length + shift;
    REQUIRE(moved.size() <= new_length);
    moved.append(new_length - moved.size(), '\0');
    std::string rewritten = file.substr(0, 16);
    for (std::size_t i = 0; i < 4; ++i) {
        rewritten[8 + i] = static_cast<char>((new_length >> (8 * i)) & 0xFFU);
    }
    rewritten += moved;
    rewritten += file.substr(16 + length);
    starbench::test::write_file(path, rewritten);
}

// The file with text of its XML header replaced, the header grown by whole blocks of 4096 bytes
// where the new text needs more room than the padding has, and every attachment moved by as
// much, as add_keyword_moving_attachments does.
void edit_header_moving_attachments(const std::filesystem::path& path, const std::string& from,
                                    const std::string& to) {
    const std::string file = read_bytes(path);
    const std::uint32_t length = header_length(file);
    std::string xml = header_xml(file);
    const auto at = xml.find(from);
    REQUIRE(at != std::string::npos);
    xml.replace(at, from.size(), to);
    // A block more than the text needs, for the wider attachment positions.
    const std::size_t shift =
        xml.size() > length ? ((xml.size() - length) / 4096 + 2) * 4096 : std::size_t{0};
    static const std::regex location(R"(attachment:(\d+):)");
    std::string moved;
    std::size_t last = 0;
    for (auto match = std::sregex_iterator(xml.begin(), xml.end(), location);
         match != std::sregex_iterator(); ++match) {
        moved += xml.substr(last, static_cast<std::size_t>(match->position()) - last);
        moved += "attachment:" + std::to_string(std::stoull((*match)[1].str()) + shift) + ":";
        last = static_cast<std::size_t>(match->position() + match->length());
    }
    moved += xml.substr(last);
    const std::size_t new_length = length + shift;
    REQUIRE(moved.size() <= new_length);
    moved.append(new_length - moved.size(), '\0');
    std::string rewritten = file.substr(0, 16);
    for (std::size_t i = 0; i < 4; ++i) {
        rewritten[8 + i] = static_cast<char>((new_length >> (8 * i)) & 0xFFU);
    }
    rewritten += moved;
    rewritten += file.substr(16 + length);
    starbench::test::write_file(path, rewritten);
}

starbench::test::DocumentSnapshot expected_after_reading(const Document& document,
                                                         const Image& composite) {
    starbench::test::DocumentSnapshot expected = starbench::test::snapshot(document);
    expected.metadata = composite.metadata();
    return expected;
}

} // namespace

TEST_CASE("Poster: a project separates the source grid from its public composite",
          "[project][poster]") {
    using namespace starbench;
    const auto& process = *find_process("annotate");
    auto parameters = process.default_parameters();
    parameters.set("style", std::string("poster"));
    parameters.set("objects", std::string("galaxy | NGC 1 | | | 150 | 20 | | | | |"));
    parameters.set("poster_zoom", 200.0);
    Image input(1000, 800, 1);
    write_world_coordinates(input.metadata(),
                            WorldCoordinates::from_pointing({150, 20}, 1000, 800, 3, 0, false));
    Document doc(input);
    SECTION("adjustment") {
        doc.add_adjustment_layer(process, parameters, "Poster", doc.layer_count());
    }
    SECTION("duplicate") {
        const auto copy = doc.duplicate_layer(doc.active_layer());
        doc.set_active_layer(copy);
        doc.apply(process, parameters);
    }
    const auto path = starbench::test::fresh_directory("project_poster") / "framed.xisf";
    doc.add_snapshot("Framed", doc.render());
    save_project(doc, doc.flattened_image(), path);
    const auto check = [](const ImageMetadata& header, double expected) {
        const auto reading = read_world_coordinates(header);
        REQUIRE(reading.solution);
        CHECK(std::abs(reading.solution->pixel_scale() - expected) < 1e-8);
    };
    check(load_image(path).metadata(), 1.5);
    auto loaded = read_project(path);
    REQUIRE(loaded.document);
    check(loaded.document->metadata(), 3);
    check(loaded.document->flattened_image().metadata(), 1.5);
    check(loaded.document->archive().snapshots.at(0).composite->metadata(), 1.5);
    auto lazy = read_project(path, HistoryStorage::shared(), {}, SnapshotLoading::on_demand);
    REQUIRE(lazy.document);
    const auto& saved = lazy.document->archive().snapshots.at(0);
    check(saved.load_composite()->metadata(), 1.5);
    check(saved.loaded().composite->metadata(), 1.5);
    const auto again = path.parent_path() / "resaved.xisf";
    save_project(*lazy.document, lazy.document->flattened_image(), again);
    auto reread = read_project(again);
    REQUIRE(reread.document);
    check(reread.document->archive().snapshots.at(0).composite->metadata(), 1.5);
    loaded.document->set_layer_visible(loaded.document->active_layer(), false);
    check(loaded.document->flattened_image().metadata(), 3);
}

TEST_CASE("XXH64 gives the hash zstd checks its frames with", "[project]") {
    // A zstd frame with a checksum ends in the low 32 bits of the XXH64 of its content.
    CHECK(starbench::detail::xxh64({}) == 0xEF46DB3751D8E999ULL);
    for (const std::size_t size : {1U, 3U, 4U, 7U, 8U, 31U, 32U, 33U, 63U, 100U, 1000U, 4097U}) {
        CAPTURE(size);
        std::vector<std::byte> data(size);
        for (std::size_t i = 0; i < size; ++i) {
            data[i] = static_cast<std::byte>((i * 31 + 7) & 0xFFU);
        }
        ZSTD_CCtx* context = ZSTD_createCCtx();
        REQUIRE(context != nullptr);
        ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
        std::vector<std::byte> frame(ZSTD_compressBound(size));
        const std::size_t written =
            ZSTD_compress2(context, frame.data(), frame.size(), data.data(), data.size());
        ZSTD_freeCCtx(context);
        REQUIRE(ZSTD_isError(written) == 0U);
        std::uint32_t checksum = 0;
        std::memcpy(&checksum, frame.data() + written - 4, sizeof(checksum));
        CHECK(checksum == static_cast<std::uint32_t>(starbench::detail::xxh64(data)));
    }
}

TEST_CASE("Projects keep every layer, mask, group, setting and the selection bit for bit",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_round_trip");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);
    starbench::ProjectSaveOptions options;
    options.view = {{"stretch", "on"}, {"choice", "automatic"}, {"together", "true"}};
    // One subblock at a time.
    options.memory_limit = GENERATE(std::size_t{1}, std::size_t{256} << 20U);
    options.compress_composite = GENERATE(false, true);
    const starbench::ProjectSaveResult saved =
        starbench::save_project(document, composite, path, options);
    CHECK(saved.bytes == std::filesystem::file_size(path));
    CHECK(saved.compressed_layer_bytes > 0);
    CHECK(starbench::is_project_file(path));

    const ProjectReading reading = starbench::read_project(path);
    CHECK(reading.problem == ProjectProblem::none);
    CHECK_FALSE(reading.composite_changed);
    CHECK(reading.program == starbench::version());
    CHECK(reading.format_version == "1.1");
    CHECK(reading.reader_version == "1.1");
    CHECK(reading.view == options.view);
    REQUIRE(reading.document.has_value());
    const Document& read = *reading.document;
    CHECK(starbench::test::same_state(starbench::test::snapshot(read),
                                      expected_after_reading(document, composite)));
    CHECK(read.history_position() == 0);
    CHECK(read.history().empty());
    // New layers do not take an identifier the project uses.
    Document copy = read.copy_of_current_state();
    const LayerId added = copy.add_pixel_layer(Image(9, 7, 3), "New", 0);
    for (std::size_t position = 1; position < copy.layer_count(); ++position) {
        CHECK(copy.layer_at(position).id() != added);
    }

    // The image reader returns the composite without loading the project layers.
    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.sample_count() == composite.sample_count());
    CHECK(std::memcmp(loaded.samples().data(), composite.samples().data(),
                      composite.samples().size_bytes()) == 0);
    CHECK(loaded.metadata() == composite.metadata());
    CHECK(starbench::list_images(path).size() == 1);
    CHECK(starbench::inspect_image(path).image_id == "composite");
    CHECK(starbench::inspect_image_header(path).xisf_compressed == options.compress_composite);
    const starbench::ImageRowReader rows(path);
    CHECK(rows.direct() == !options.compress_composite);
    CHECK(rows.read_rows(3, 1).at(2, 0, 1) == composite.at(2, 3, 1));
    if (!options.compress_composite ||
        LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::ZSTD)) {
        LibXISF::XISFReader reader;
        reader.open(new std::ifstream(path, std::ios::binary));
        REQUIRE(reader.imagesCount() == 1);
        const LibXISF::Image& stored = reader.getImage(0, true);
        REQUIRE(stored.imageDataSize() == composite.samples().size_bytes());
        CHECK(std::memcmp(stored.imageData(), composite.samples().data(),
                          composite.samples().size_bytes()) == 0);
        CHECK(stored.fitsKeywords().size() == 3);
    }

    // The header says what the file is, and every block is aligned.
    const std::string xml = header_xml(read_bytes(path));
    CHECK_THAT(xml, ContainsSubstring(R"(<Property id="XISF:CreatorApplication" type="String">)"
                                      "Starbench " +
                                      std::string(starbench::version()) + "</Property>"));
    CHECK_THAT(xml,
               ContainsSubstring("Saving this file in another program may discard the layers"));
    CHECK_THAT(xml, ContainsSubstring(R"(xmlns:sb="urn:x-starbench:project")"));
    static const std::regex location(R"(attachment:(\d+):)");
    for (auto match = std::sregex_iterator(xml.begin(), xml.end(), location);
         match != std::sregex_iterator(); ++match) {
        CHECK(std::stoull((*match)[1].str()) % 4096 == 0);
    }
}

TEST_CASE("Projects keep large layers in several subblocks, and noise stored as it is",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_subblocks");
    const auto path = directory / "large.xisf";
    // 1200 x 1200 x 3 samples are 16.5 MiB: two subblocks.
    Image base(1200, 1200, 3);
    std::mt19937 random(7);
    for (float& sample : base.samples()) {
        // Noise in every bit, NaN among it: no codec makes it smaller, so its subblocks are
        // stored as they are.
        sample = std::bit_cast<float>(static_cast<std::uint32_t>(random()));
    }
    Document document(std::move(base));
    Image smooth(1200, 1200, 3);
    for (std::size_t i = 0; i < smooth.sample_count(); ++i) {
        smooth.samples()[i] = static_cast<float>(i % 1200) / 1200.0F;
    }
    document.add_pixel_layer(std::move(smooth), "Smooth", 1);
    const Image composite = document.flattened_image();
    std::vector<double> values;
    starbench::ExecutionContext context;
    context.progress = [&](double fraction) { values.push_back(fraction); };
    starbench::ProjectSaveOptions options;
    options.compress_composite = GENERATE(false, true);
    options.checksums = options.compress_composite;
    const auto saved = starbench::save_project(document, composite, path, options, context);
    CHECK(starbench::inspect_image_header(path).xisf_compressed == options.compress_composite);
    // The composite and both layers each span two subblocks. Each layer also reports
    // compression, and the final report follows the rename.
    REQUIRE(values.size() >= 9);
    CHECK(std::is_sorted(values.begin(), values.end()));
    CHECK(values.front() > 0.0);
    CHECK(values[values.size() - 2] < 1.0);
    CHECK(values.back() == 1.0);
    CHECK(saved.layer_bytes == 2 * 1200 * 1200 * 3 * sizeof(float));
    const std::string xml = header_xml(read_bytes(path));
    if (options.compress_composite) {
        const auto picture = xml.substr(0, xml.find("</Image>"));
        CHECK_THAT(picture, ContainsSubstring(R"(compression="zstd+sh:17280000:4")"));
        CHECK(picture.find("subblocks=") == std::string::npos);
        if (LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::ZSTD)) {
            LibXISF::XISFReader reader;
            reader.open(new std::ifstream(path, std::ios::binary));
            const auto& stored = reader.getImage(0, true);
            REQUIRE(stored.imageDataSize() == composite.samples().size_bytes());
            CHECK(std::memcmp(stored.imageData(), composite.samples().data(),
                              composite.samples().size_bytes()) == 0);
        }
        CHECK(saved.bytes < saved.compressed_layer_bytes + composite.samples().size_bytes());
    }
    // The noise: two subblocks, each as large as before.
    CHECK_THAT(xml, ContainsSubstring(R"(subblocks="16777216,16777216:502784,502784")"));
    CHECK(checked_blocks(read_bytes(path)) == (options.checksums ? 3U : 0U));
    // Reading reports its progress through the composite and the layers, rising to 1.
    values.clear();
    const ProjectReading reading =
        starbench::read_project(path, starbench::HistoryStorage::shared(), context);
    REQUIRE(reading.document.has_value());
    CHECK(starbench::test::same_state(starbench::test::snapshot(*reading.document),
                                      expected_after_reading(document, composite)));
    REQUIRE(values.size() >= 4);
    CHECK(std::is_sorted(values.begin(), values.end()));
    CHECK(std::any_of(values.begin(), values.end(),
                      [](double value) { return value > 0.0 && value < 0.5; }));
    CHECK(values.back() == 1.0);
}

TEST_CASE("Saving a project gives the final flush and the digest their shares of the progress",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_save_progress");
    const auto path = directory / "noise.xisf";
    // Noise in every bit compresses to nothing less: about 66 MiB in all, the composite and three
    // layers of 16.5 MiB each. The file goes to the disk in pieces of 64 MiB while it is written,
    // and the writer waits only for a piece that has one after it: none here, so that the final
    // flush has it all.
    std::mt19937 random(11);
    const auto noise = [&] {
        Image image(1200, 1200, 3);
        for (float& sample : image.samples()) {
            sample = std::bit_cast<float>(static_cast<std::uint32_t>(random()));
        }
        return image;
    };
    Document document(noise());
    document.add_pixel_layer(noise(), "First", 1);
    document.add_pixel_layer(noise(), "Second", 2);
    const Image composite = document.flattened_image();
    std::vector<double> values;
    std::atomic<bool> cancel{false};
    starbench::ExecutionContext context;
    // As many threads as the costs were measured with, so that the shares do not depend on the
    // computer.
    context.thread_limit = 7;
    context.cancel = &cancel;
    double cancel_above = 2.0;
    std::size_t after_cancel = 0;
    context.progress = [&](double fraction) {
        values.push_back(fraction);
        if (cancel) {
            ++after_cancel;
        }
        if (fraction > cancel_above) {
            cancel = true;
        }
    };
    starbench::ProjectSaveOptions options;
    std::size_t before_publish = 0;
    std::optional<std::string> temporary_digest;
    options.before_publish = [&](const auto& temporary, const auto&) {
        before_publish = values.size();
        temporary_digest = starbench::preprocessing::frame_digest(temporary);
    };
    // The share the writing has before the digest is read, from the costs per byte: at least
    // that of passing each byte to the disk, at most that of every cost of writing for each
    // byte, compressing as slowly as these threads do.
    namespace cost = starbench::detail::save_cost;
    const double factor =
        cost::compress_threads /
        std::min(cost::compress_threads, static_cast<double>(context.thread_count()));
    const double most = cost::hash + cost::copy +
                        (cost::compress_base + cost::compress_ratio) * factor + cost::disk;
    const std::pair<double, double> writing_share{cost::disk / (cost::disk + cost::digest()),
                                                  most / (most + cost::digest())};
    const auto rising = [&] {
        REQUIRE(values.size() >= 2);
        CHECK(std::is_sorted(values.begin(), values.end()));
        CHECK(values[values.size() - 2] < 1.0);
        CHECK(values.back() == 1.0);
    };

    SECTION("the digest is read with progress, and is the file's") {
        options.digest = true;
        const auto saved = starbench::save_project(document, composite, path, options, context);
        rising();
        REQUIRE(saved.digest.has_value());
        CHECK(saved.digest == temporary_digest);
        CHECK(saved.digest == starbench::preprocessing::frame_digest(path));
        CHECK(saved.digest == starbench::detail::sha256_hex(read_bytes(path)));
        // The digest is read before the file is published, to its end.
        CHECK(values[before_publish - 1] >= 0.99);
        // The share of the digest depends on the processor. Its last whole MiB steps are
        // present on either path, after the writing's share and with room for the reading.
        const auto mib = static_cast<std::ptrdiff_t>(saved.bytes >> 20U);
        REQUIRE(saved.bytes > std::uint64_t{64} << 20U);
        REQUIRE(before_publish > static_cast<std::size_t>(mib));
        const auto end = values.begin() + static_cast<std::ptrdiff_t>(before_publish);
        const auto reading = end - mib;
        CHECK(*reading > writing_share.first);
        CHECK(*reading < writing_share.second + 2.0 / static_cast<double>(mib));
        for (auto at = reading; at + 1 != end; ++at) {
            CHECK(*(at + 1) - *at < 0.03);
        }
    }
    SECTION("without a digest, the final flush has its share") {
        const auto saved = starbench::save_project(document, composite, path, options, context);
        rising();
        CHECK_FALSE(saved.digest.has_value());
        REQUIRE(before_publish >= 2);
        // The last report before publication follows the flush; the one before it came before
        // the flush, which writes the whole file to the disk here.
        CHECK(values[before_publish - 1] >= 0.99);
        CHECK(values[before_publish - 2] < 0.75);
    }
    SECTION("a cancellation while the digest is read stops it and leaves no file") {
        options.digest = true;
        // Beyond what the writing reaches, before the end of the reading.
        cancel_above = (writing_share.second + 1.0) / 2.0;
        CHECK_THROWS_AS(starbench::save_project(document, composite, path, options, context),
                        starbench::ProcessCancelled);
        CHECK(before_publish == 0);
        // The next MiB read sees it.
        CHECK(after_cancel <= 1);
        CHECK(std::filesystem::is_empty(directory));
    }
}

namespace {

// The calls of detail::DiskPieces for one test: the system's, counted, with an error number in
// place of the answer of the probe, a start, a wait or the final flush where one is set, and
// with as many probes, waits or final flushes as asked answering EINTR first. Pieces of 1 MiB
// unless another size is given.
class CountedDisk {
  public:
    explicit CountedDisk(std::uint64_t piece = std::uint64_t{1} << 20U)
        : saved_(starbench::detail::disk_calls()) {
        system_ = saved_;
        probe_error_ = 0;
        start_error_ = 0;
        wait_error_ = 0;
        flush_error_ = 0;
        probe_interruptions_ = 0;
        wait_interruptions_ = 0;
        flush_interruptions_ = 0;
        reset();
        starbench::detail::disk_calls() = {probe, start, wait, flush, piece};
    }
    ~CountedDisk() { starbench::detail::disk_calls() = saved_; }
    CountedDisk(const CountedDisk&) = delete;
    CountedDisk& operator=(const CountedDisk&) = delete;

    // Forgets the calls counted so far.
    static void reset() {
        probes_ = 0;
        starts_ = 0;
        waits_ = 0;
        flushes_ = 0;
        started_ = 0;
    }

    static inline int probes_ = 0;
    static inline int starts_ = 0;
    static inline int waits_ = 0;
    static inline int flushes_ = 0;
    static inline int probe_error_ = 0;
    static inline int start_error_ = 0;
    static inline int wait_error_ = 0;
    static inline int flush_error_ = 0;
    static inline int probe_interruptions_ = 0;
    static inline int wait_interruptions_ = 0;
    static inline int flush_interruptions_ = 0;
    // Where the piece whose writing was started last ends: how far the writer has come.
    static inline std::uint64_t started_ = 0;

  private:
    // EINTR in place of the call while count is above 0, which it lowers.
    static bool interrupted(int& count) noexcept {
        if (count == 0) {
            return false;
        }
        --count;
        return true;
    }
    static int probe(int handle) noexcept {
        ++probes_;
        if (interrupted(probe_interruptions_)) {
            return EINTR;
        }
        const int error = system_.probe(handle);
        return probe_error_ != 0 ? probe_error_ : error;
    }
    static int start(int handle, std::uint64_t offset, std::uint64_t size) noexcept {
        ++starts_;
        started_ = offset + size;
        const int error = system_.start(handle, offset, size);
        return start_error_ != 0 ? start_error_ : error;
    }
    static int wait(int handle, std::uint64_t offset, std::uint64_t size) noexcept {
        ++waits_;
        if (interrupted(wait_interruptions_)) {
            return EINTR;
        }
        const int error = system_.wait(handle, offset, size);
        return wait_error_ != 0 ? wait_error_ : error;
    }
    static int flush(int handle) noexcept {
        ++flushes_;
        if (interrupted(flush_interruptions_)) {
            return EINTR;
        }
        const int error = system_.flush(handle);
        return flush_error_ != 0 ? flush_error_ : error;
    }

    static inline starbench::detail::DiskCalls system_{};
    starbench::detail::DiskCalls saved_;
};

} // namespace

namespace {

// The digest of a save taken with the portable code, as on a processor without the
// instructions, while it lives; the processor's instructions again afterwards.
class PortableDigest {
  public:
    explicit PortableDigest(bool portable) {
        starbench::detail::Sha256::use_portable_code(portable);
    }
    ~PortableDigest() { starbench::detail::Sha256::use_portable_code(false); }
    PortableDigest(const PortableDigest&) = delete;
    PortableDigest& operator=(const PortableDigest&) = delete;
};

} // namespace

TEST_CASE("Saving a project passes it to the disk in pieces and fails when the disk does",
          "[project][disk]") {
    const auto directory = starbench::test::fresh_directory("project_disk_pieces");
    const auto path = directory / "pieces.xisf";
    // Four images of 3 MiB of noise, which compresses to nothing less: 12 pieces.
    std::mt19937 random(5);
    const auto noise = [&] {
        Image image(512, 512, 3);
        for (float& sample : image.samples()) {
            sample = std::bit_cast<float>(static_cast<std::uint32_t>(random()));
        }
        return image;
    };
    Document document(noise());
    document.add_pixel_layer(noise(), "First", 1);
    document.add_pixel_layer(noise(), "Second", 2);
    const Image composite = document.flattened_image();
    starbench::ProjectSaveOptions options;
    options.digest = true;
    const CountedDisk disk;

    SECTION("each piece is started and waited for while the file is written") {
        const auto saved = starbench::save_project(document, composite, path, options);
        const auto pieces = static_cast<int>(saved.bytes >> 20U);
        CHECK(pieces >= 12);
        CHECK(CountedDisk::probes_ == 1);
        CHECK(CountedDisk::starts_ == pieces);
        // All but the last piece started, which the final flush writes.
        CHECK(CountedDisk::waits_ == pieces - 1);
        CHECK(CountedDisk::flushes_ == 1);
        CHECK(saved.digest == starbench::detail::sha256_hex(read_bytes(path)));
        CHECK(starbench::read_project(path).document.has_value());
    }
    SECTION("a probe that a signal interrupts is asked again, since nothing is written yet") {
        CountedDisk::probe_interruptions_ = 1;
        const auto saved = starbench::save_project(document, composite, path, options);
        const auto pieces = static_cast<int>(saved.bytes >> 20U);
        CHECK(CountedDisk::probes_ == 2);
        CHECK(CountedDisk::starts_ == pieces);
        CHECK(CountedDisk::waits_ == pieces - 1);
        CHECK(CountedDisk::flushes_ == 1);
        CHECK(saved.digest == starbench::detail::sha256_hex(read_bytes(path)));
    }
    SECTION("an interrupted wait or final flush fails the save, though asking again would pass") {
        // The answer EINTR may have taken the mark of a failed write with it, so that a second
        // answer of success says nothing.
        const bool wait = GENERATE(false, true);
        const bool existing = GENERATE(false, true);
        CAPTURE(wait, existing);
        std::string before;
        if (existing) {
            Document other(noise());
            starbench::save_project(other, other.flattened_image(), path);
            before = read_bytes(path);
        }
        (wait ? CountedDisk::wait_interruptions_ : CountedDisk::flush_interruptions_) = 1;
        CountedDisk::reset();
        CHECK_THROWS_WITH(starbench::save_project(document, composite, path, options),
                          ContainsSubstring("cannot write the file to the disk"));
        CHECK(CountedDisk::waits_ == (wait ? 1 : CountedDisk::starts_ - 1));
        CHECK(CountedDisk::flushes_ == (wait ? 0 : 1));
        if (existing) {
            CHECK((read_bytes(path) == before));
            CHECK(std::distance(std::filesystem::directory_iterator(directory),
                                std::filesystem::directory_iterator()) == 1);
        } else {
            CHECK(std::filesystem::is_empty(directory));
        }
    }
    SECTION("a system that cannot write parts of the file has the final flush write it all") {
        CountedDisk::probe_error_ = GENERATE(EINVAL, ENOSYS, EOPNOTSUPP, ESPIPE);
        CAPTURE(CountedDisk::probe_error_);
        // The largest fraction before the final flush, which writes the whole file here.
        double before_flush = 0;
        starbench::ExecutionContext context;
        context.thread_limit = 7;
        context.progress = [&](double fraction) {
            if (CountedDisk::flushes_ == 0) {
                before_flush = std::max(before_flush, fraction);
            }
        };
        options.digest = false;
        const auto saved = starbench::save_project(document, composite, path, options, context);
        CHECK(CountedDisk::probes_ == 1);
        CHECK(CountedDisk::starts_ == 0);
        CHECK(CountedDisk::waits_ == 0);
        CHECK(CountedDisk::flushes_ == 1);
        CHECK(saved.bytes > std::uint64_t{12} << 20U);
        CHECK(starbench::read_project(path).document.has_value());
        // The writing can have no larger share than every cost of writing a byte has beside
        // passing it to the disk at the end (as in the test of the progress above): a fraction
        // that counts the file as passed on while it is written runs beyond it.
        namespace cost = starbench::detail::save_cost;
        const double factor =
            cost::compress_threads /
            std::min(cost::compress_threads, static_cast<double>(context.thread_count()));
        const double most =
            cost::hash + cost::copy + (cost::compress_base + cost::compress_ratio) * factor;
        CAPTURE(before_flush, most / (most + cost::disk));
        CHECK(before_flush > 0.0);
        CHECK(before_flush <= most / (most + cost::disk));
    }
    SECTION("an error of the probe, a start or a wait fails the save and leaves the folder") {
        // Once the file goes to the disk in pieces, every failure is an error of the disk, also
        // one whose number could mean that a call is not supported. So is a failed probe whose
        // answer does not say so.
        enum Call { probe, start, wait_for_write };
        const Call call = GENERATE(probe, start, wait_for_write);
        const int error = call == wait_for_write ? GENERATE(EINVAL, EOPNOTSUPP, EIO) : EIO;
        const bool existing = GENERATE(false, true);
        CAPTURE(call, error, existing);
        std::string before;
        if (existing) {
            Document other(noise());
            starbench::save_project(other, other.flattened_image(), path);
            before = read_bytes(path);
        }
        (call == probe   ? CountedDisk::probe_error_
         : call == start ? CountedDisk::start_error_
                         : CountedDisk::wait_error_) = error;
        CountedDisk::reset();
        CHECK_THROWS_WITH(starbench::save_project(document, composite, path, options),
                          ContainsSubstring("cannot write the file to the disk"));
        CHECK(CountedDisk::probes_ == 1);
        if (call == wait_for_write) {
            // The first wait follows the second start.
            CHECK(CountedDisk::starts_ >= 2);
        } else {
            CHECK(CountedDisk::starts_ == (call == probe ? 0 : 1));
        }
        CHECK(CountedDisk::waits_ == (call == wait_for_write ? 1 : 0));
        CHECK(CountedDisk::flushes_ == 0);
        if (existing) {
            CHECK(read_bytes(path) == before);
            CHECK(std::distance(std::filesystem::directory_iterator(directory),
                                std::filesystem::directory_iterator()) == 1);
        } else {
            CHECK(std::filesystem::is_empty(directory));
        }
    }
    SECTION("an error of the final flush fails the save and leaves the old file") {
        Document other(noise());
        starbench::save_project(other, other.flattened_image(), path);
        const auto before = read_bytes(path);
        CountedDisk::flush_error_ = EIO;
        CHECK_THROWS_AS(starbench::save_project(document, composite, path, options), ImageIoError);
        CHECK(CountedDisk::flushes_ == 2);
        CHECK(read_bytes(path) == before);
        CHECK(std::distance(std::filesystem::directory_iterator(directory),
                            std::filesystem::directory_iterator()) == 1);
    }
}

TEST_CASE("Saving snapshots from the file keeps the progress moving with the writing",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_snapshot_sizes");
    const auto source = directory / "source.xisf";
    const auto target = directory / "saved.xisf";
    // Samples with two bytes of noise and two of zeros, which compress to about the half the
    // estimate expects before the first block is written.
    std::mt19937 random(23);
    const auto noise = [&](std::size_t width) {
        Image image(width, width, 3);
        for (float& sample : image.samples()) {
            sample = std::bit_cast<float>(static_cast<std::uint32_t>(random()) & 0xFFFF0000U);
        }
        return image;
    };
    // A document of two images of 0.1 MiB, and two snapshots of five images of 1.8 MiB each,
    // forty times what the document holds: a guess from the document's size would fall far
    // short.
    const auto state = [&](std::size_t width) {
        Document made(noise(width));
        for (int i = 0; i < 3; ++i) {
            made.add_pixel_layer(noise(width), "Layer", made.layer_count());
        }
        return made;
    };
    Document document(noise(100));
    document.add_pixel_layer(noise(100), "Layer", 1);
    const Image composite = noise(100);
    auto archive = document.archive();
    const Document first = state(400);
    archive.snapshots.push_back({"First",
                                 std::make_shared<const Document>(first.copy_of_current_state()),
                                 std::make_shared<const Image>(noise(400))});
    const bool shared = GENERATE(false, true);
    Document second = shared ? first.copy_of_current_state() : state(400);
    if (shared) {
        // The second shares the first's four layers and adds one.
        second.add_pixel_layer(noise(400), "Added", second.layer_count());
    }
    archive.snapshots.push_back({"Second", std::make_shared<const Document>(std::move(second)),
                                 std::make_shared<const Image>(noise(400))});
    document.set_archive(std::move(archive));
    starbench::save_project(document, composite, source);
    auto opened = starbench::read_project(source, starbench::HistoryStorage::shared(), {},
                                          starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    CAPTURE(shared);

    // Both digest paths: the share of the digest, and so of the writing, differs.
    const bool portable = GENERATE(false, true);
    CAPTURE(portable);
    const PortableDigest digest_path(portable);
    // Each report with how far the writing has come: the end of the last piece of 64 KiB whose
    // writing to the disk was started.
    const CountedDisk disk(std::uint64_t{64} << 10U);
    std::vector<std::pair<double, std::uint64_t>> reports;
    starbench::ExecutionContext context;
    context.thread_limit = 7;
    context.progress = [&](double fraction) {
        reports.emplace_back(fraction, CountedDisk::started_);
    };
    starbench::ProjectSaveOptions options;
    options.digest = true;
    const auto saved =
        starbench::save_project(*opened.document, composite, target, options, context);
    REQUIRE(starbench::read_project(target).document.has_value());
    REQUIRE(reports.size() >= 3);
    std::vector<double> values;
    for (const auto& report : reports) {
        values.push_back(report.first);
    }
    CHECK(std::is_sorted(values.begin(), values.end()));
    CHECK(values[values.size() - 2] < 1.0);
    CHECK(values.back() == 1.0);
    // The fraction keeps step with the writing. Nearly all of the file is blocks of one kind,
    // each read from the file and written anew, so that each byte has about the same share of
    // the writing's work. At each report before the last piece is reached, the fraction, as a
    // share of the one reached there, is at most the share of the file that is written once the
    // block in hand is (about 0.03 below it here), with 0.05 to spare for another compression.
    // A fraction that counted the snapshots' blocks short would run ahead of the file (by 0.13
    // to 0.15 here), whichever share the digest has after the writing.
    const std::uint64_t piece = std::uint64_t{64} << 10U;
    const auto end = std::find_if(reports.begin(), reports.end(), [&](const auto& report) {
        return report.second + piece >= saved.bytes;
    });
    REQUIRE(end != reports.end());
    REQUIRE(end->first > 0.0);
    double ahead = -1.0;
    for (auto at = reports.begin(); at != end; ++at) {
        const auto next = std::find_if(
            at, end + 1, [&](const auto& report) { return report.second > at->second; });
        const double written = static_cast<double>(next->second) / static_cast<double>(saved.bytes);
        ahead = std::max(ahead, at->first / end->first - written);
    }
    CAPTURE(end->first, ahead);
    CHECK(ahead < 0.05);
    // The fraction moves on with each block written: no stretch of the file is written without
    // a report. Each snapshot image is about a tenth of the file; a fraction that ran ahead
    // while the snapshots were read would hold for much of it.
    reports.emplace_back(1.0, saved.bytes);
    std::uint64_t stretch = 0;
    for (std::size_t i = 1; i < reports.size(); ++i) {
        stretch = std::max(stretch, reports[i].second - reports[i - 1].second);
    }
    CAPTURE(saved.bytes, stretch);
    CHECK(static_cast<double>(stretch) < 0.2 * static_cast<double>(saved.bytes));
}

TEST_CASE("Projects of a newer format or with unknown processes open as their composite",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_newer");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);

    SECTION("a reader version above this build's") {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(reader="1.1")", R"(reader="1.3")");
        const ProjectReading reading = starbench::read_project(path);
        CHECK(reading.problem == ProjectProblem::newer_format);
        CHECK(reading.reader_version == "1.3");
        CHECK_FALSE(reading.document.has_value());
    }
    SECTION("a newer major version") {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(format="1.1" reader="1.1")", R"(format="2.0" reader="2.0")");
        CHECK(starbench::read_project(path).problem == ProjectProblem::newer_format);
    }
    SECTION("an unknown process") {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(process="curves")", R"(process="future_curves")");
        const ProjectReading reading = starbench::read_project(path);
        CHECK(reading.problem == ProjectProblem::unknown_process);
        CHECK(reading.process == "future_curves");
        CHECK(reading.parameter.empty());
        CHECK_FALSE(reading.document.has_value());
    }
    SECTION("an unknown parameter") {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(<sb:Parameter id="midtone")", R"(<sb:Parameter id="midtone_future")");
        const ProjectReading reading = starbench::read_project(path);
        CHECK(reading.problem == ProjectProblem::unknown_process);
        CHECK(reading.process == "midtone_stretch");
        CHECK(reading.parameter == "midtone_future");
    }
    SECTION("a value the process refuses") {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(<sb:Parameter id="midtone" value="0.3")",
                    R"(<sb:Parameter id="midtone" value="7")");
        const ProjectReading reading = starbench::read_project(path);
        CHECK(reading.problem == ProjectProblem::unknown_process);
        CHECK(reading.parameter == "midtone");
    }
    // In every case the composite reads as the picture.
    const Image loaded = starbench::load_image(path);
    CHECK(std::memcmp(loaded.samples().data(), composite.samples().data(),
                      composite.samples().size_bytes()) == 0);
}

TEST_CASE("Projects ignore elements and attributes of a newer minor version", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_minor");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);
    starbench::save_project(document, composite, path);
    edit_header(path, R"(format="1.1")", R"(format="1.4")");
    edit_header(path, "<sb:Selection ",
                R"(<sb:Future kind="x"><sb:Deeper/></sb:Future><sb:Selection newer="yes" )");
    edit_header(path, R"(<sb:Layer kind="pixel")", R"(<sb:Layer newer="1" kind="pixel")");
    edit_header(path, "</sb:Project>", R"(<sb:History steps="3"/></sb:Project>)");
    const ProjectReading reading = starbench::read_project(path);
    CHECK(reading.problem == ProjectProblem::none);
    CHECK(reading.format_version == "1.4");
    CHECK(reading.written_in_newer_format);
    REQUIRE(reading.document.has_value());
    CHECK(starbench::test::same_state(starbench::test::snapshot(*reading.document),
                                      expected_after_reading(document, composite)));
}

TEST_CASE("Projects notice a composite another program changed", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_changed");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);
    starbench::save_project(document, composite, path);
    std::string file = read_bytes(path);
    const auto [position, size] = attachment_of(header_xml(file), "<Image ");
    CHECK(size == composite.samples().size_bytes());
    const float changed = 0.123F;
    std::memcpy(file.data() + position + 4 * 10, &changed, sizeof(changed));
    starbench::test::write_file(path, file);

    const ProjectReading reading = starbench::read_project(path);
    CHECK(reading.composite_changed);
    REQUIRE(reading.document.has_value());
    // The layers are as saved; the changed picture is what the image reader gives.
    CHECK(starbench::test::same_state(starbench::test::snapshot(*reading.document),
                                      expected_after_reading(document, composite)));
    CHECK(starbench::load_image(path).samples()[10] == changed);
}

TEST_CASE("Projects keep the keywords another program added to the header", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_keyword");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);
    starbench::save_project(document, composite, path);
    add_keyword_moving_attachments(path);

    const ProjectReading reading = starbench::read_project(path);
    CHECK(reading.problem == ProjectProblem::none);
    CHECK_FALSE(reading.composite_changed);
    REQUIRE(reading.document.has_value());
    starbench::test::DocumentSnapshot expected = expected_after_reading(document, composite);
    expected.metadata.keywords.insert(expected.metadata.keywords.begin(),
                                      {"OBSERVER", std::string("Somebody"), ""});
    CHECK(starbench::test::same_state(starbench::test::snapshot(*reading.document), expected));
}

TEST_CASE("Damaged, truncated and plain files are no projects that open", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_damaged");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);

    SECTION("truncated") {
        starbench::save_project(document, composite, path);
        std::filesystem::resize_file(path, std::filesystem::file_size(path) - 100);
        CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
        std::filesystem::resize_file(path, 100);
        CHECK_FALSE(starbench::is_project_file(path));
        CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
    }
    SECTION("a damaged layer block") {
        starbench::save_project(document, composite, path);
        std::string file = read_bytes(path);
        const auto [position, size] = attachment_of(header_xml(file), "<sb:Pixels ");
        for (std::size_t i = 0; i < std::min<std::size_t>(size, 64); ++i) {
            file[position + i] = '\xFF';
        }
        starbench::test::write_file(path, file);
        CHECK_THROWS_WITH(starbench::read_project(path), ContainsSubstring("damaged"));
    }
    SECTION("layers that break the rules of the document") {
        starbench::save_project(document, composite, path);
        // The bottom layer clipped: it has no base.
        edit_header(path, R"(<sb:Layer kind="pixel" id="1")",
                    R"(<sb:Layer kind="pixel" clipped="true" id="1")");
        CHECK_THROWS_WITH(starbench::read_project(path), ContainsSubstring("clip"));
    }
    SECTION("an XISF image without project") {
        starbench::save_image(composite, path);
        CHECK_FALSE(starbench::is_project_file(path));
        CHECK_THROWS_WITH(starbench::read_project(path),
                          ContainsSubstring("not a Starbench project"));
    }
    SECTION("an existing file is left as it was when saving fails") {
        starbench::save_image(composite, path);
        const std::string before = read_bytes(path);
        CHECK_THROWS_AS(starbench::save_project(document, Image(2, 2, 3), path), ImageIoError);
        CHECK(read_bytes(path) == before);
        starbench::ProjectSaveOptions keep;
        keep.replace_existing = false;
        CHECK_THROWS_AS(starbench::save_project(document, composite, path, keep), ImageIoError);
        CHECK(read_bytes(path) == before);
        std::size_t files = 0;
        for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(directory)) {
            ++files;
        }
        CHECK(files == 1);
    }
}

namespace {

// A document of one pixel layer of noise in every bit (NaN among it), which no codec makes
// smaller: its block is one subblock stored as it is.
Document noise_document(std::size_t width, std::size_t height) {
    Image base(width, height, 3);
    std::mt19937 random(11);
    for (float& sample : base.samples()) {
        sample = std::bit_cast<float>(static_cast<std::uint32_t>(random()));
    }
    return Document(std::move(base));
}

std::span<const std::byte> as_byte_span(const std::string& text) {
    return std::as_bytes(std::span<const char>(text.data(), text.size()));
}

} // namespace

TEST_CASE("Projects whose blocks have no location are refused", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_no_location");
    const auto path = directory / "work.xisf";
    Document document = rich_document();
    const Image composite = composite_of(document);
    const std::string element = GENERATE(std::string(R"(<sb:Pixels geometry="9:7:3")"),
                                         std::string(R"(<sb:Mask geometry="9:7:1")"),
                                         std::string(R"(enabled="false" geometry="9:7:1")"));
    CAPTURE(element);
    starbench::save_project(document, composite, path);
    // The location renamed: the element keeps its geometry and sample format.
    edit_header(path, element + R"( sampleFormat="Float32" location=)",
                element + R"( sampleFormat="Float32" position=)");
    CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
    CHECK_THROWS_WITH(starbench::read_project(path),
                      ContainsSubstring("has no data block location"));
}

TEST_CASE("Projects take a subblock of equal sizes as stored, also where it would decode",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("project_equal_subblock");
    const auto path = directory / "work.xisf";
    // 9 x 7 x 3 samples: 756 bytes.
    Document document = noise_document(9, 7);
    const Image composite = document.flattened_image();
    starbench::save_project(document, composite, path);
    std::string file = read_bytes(path);
    const std::string xml = header_xml(file);
    CHECK_THAT(xml, ContainsSubstring(R"(subblocks="756,756")"));
    const auto [position, size] = attachment_of(xml, "<sb:Pixels ");
    REQUIRE(size == 756);

    // Stored bytes that are a zstd frame of 756 bytes as well: a frame header with the content
    // size (9 bytes), a raw block of 740 bytes and a block of 16 equal bytes.
    std::string frame = "\x28\xB5\x2F\xFD\xA0";
    for (std::size_t i = 0; i < 4; ++i) {
        frame += static_cast<char>((std::size_t{756} >> (8 * i)) & 0xFFU);
    }
    const auto block_header = [&](std::size_t bytes, unsigned type, bool last) {
        const std::size_t value = (bytes << 3U) | (type << 1U) | (last ? 1U : 0U);
        for (std::size_t i = 0; i < 3; ++i) {
            frame += static_cast<char>((value >> (8 * i)) & 0xFFU);
        }
    };
    block_header(740, 0, false);
    for (std::size_t i = 0; i < 740; ++i) {
        frame += static_cast<char>((i * 13 + 5) & 0xFFU);
    }
    block_header(16, 1, true);
    frame += '\x3C';
    REQUIRE(frame.size() == 756);
    std::string decoded(756, '\0');
    REQUIRE(ZSTD_decompress(decoded.data(), decoded.size(), frame.data(), frame.size()) == 756);
    REQUIRE(decoded != frame);
    file.replace(position, size, frame);
    starbench::test::write_file(path, file);

    const ProjectReading reading = starbench::read_project(path);
    REQUIRE(reading.document.has_value());
    // The layer's samples are the stored bytes with the byte shuffling undone.
    const Image& pixels = *reading.document->layer_at(0).pixels();
    const std::size_t items = 189;
    std::string expected(756, '\0');
    for (std::size_t item = 0; item < items; ++item) {
        for (std::size_t byte = 0; byte < 4; ++byte) {
            expected[item * 4 + byte] = frame[byte * items + item];
        }
    }
    CHECK(std::memcmp(pixels.samples().data(), expected.data(), expected.size()) == 0);
}

TEST_CASE("Projects verify the checksums of their blocks", "[project]") {
    using starbench::detail::ShaAlgorithm;
    const auto directory = starbench::test::fresh_directory("project_checksums");
    const auto path = directory / "work.xisf";
    Document document = noise_document(9, 7);
    const Image composite = document.flattened_image();
    starbench::save_project(document, composite, path);
    std::string file = read_bytes(path);
    const auto [position, size] = attachment_of(header_xml(file), "<sb:Pixels ");
    const auto algorithm = GENERATE(ShaAlgorithm::sha1, ShaAlgorithm::sha256, ShaAlgorithm::sha512,
                                    ShaAlgorithm::sha3_256, ShaAlgorithm::sha3_512);
    const char* name = algorithm == ShaAlgorithm::sha1       ? "sha-1"
                       : algorithm == ShaAlgorithm::sha256   ? "sha-256"
                       : algorithm == ShaAlgorithm::sha512   ? "sha-512"
                       : algorithm == ShaAlgorithm::sha3_256 ? "sha3-256"
                                                             : "sha3-512";
    CAPTURE(name);
    const std::string digest =
        starbench::detail::sha_hex(algorithm, as_byte_span(file.substr(position, size)));
    edit_header(path, "<sb:Pixels ",
                "<sb:Pixels checksum=\"" + std::string(name) + ":" + digest + "\" ");
    const ProjectReading reading = starbench::read_project(path);
    REQUIRE(reading.document.has_value());
    CHECK(std::memcmp(reading.document->layer_at(0).pixels()->samples().data(),
                      document.layer_at(0).pixels()->samples().data(), size) == 0);

    // A changed byte of the layer: the project is refused, naming the block.
    file = read_bytes(path);
    file[position + 100] = static_cast<char>(file[position + 100] ^ 0x10);
    starbench::test::write_file(path, file);
    CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
    CHECK_THROWS_WITH(starbench::read_project(path),
                      ContainsSubstring("sb:Pixels of sb:Layer '1' does not match its checksum"));
}

TEST_CASE("Projects carry checksums of every block when asked for", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_checksums_written");
    const auto path = directory / "work.xisf";
    const auto plain = directory / "plain.xisf";
    Document document = rich_document();
    document.add_snapshot("Before", document.render());
    document.clear_selection();
    const Image composite = composite_of(document);
    starbench::ProjectSaveOptions options;
    options.compress_composite = GENERATE(false, true);
    starbench::save_project(document, composite, plain, options);
    options.checksums = true;
    starbench::save_project(document, composite, path, options);
    CHECK(checked_blocks(read_bytes(plain)) == 0);
    CHECK(checked_blocks(read_bytes(path)) > 10);
    CHECK_FALSE(starbench::inspect_image_header(plain).xisf_checksums);
    CHECK(starbench::inspect_image_header(path).xisf_checksums);

    // Nothing else differs but where the blocks lie and the times.
    const auto stripped = [](const std::filesystem::path& file) {
        static const std::regex changing(
            R"rx( checksum="[^"]*"|attachment:\d+| ms="\d+"|value="[-0-9]+T[:0-9]+Z")rx");
        return std::regex_replace(header_xml(read_bytes(file)), changing, "");
    };
    CHECK(stripped(path) == stripped(plain));

    const auto state = [](const ProjectReading& reading) {
        REQUIRE(reading.document.has_value());
        CHECK_FALSE(reading.composite_changed);
        return starbench::test::snapshot(*reading.document);
    };
    CHECK(starbench::test::same_state(state(starbench::read_project(path)),
                                      state(starbench::read_project(plain))));

    // Saved again from the open file, whose snapshot blocks are copied as they are stored: each
    // save has the checksums it was asked for, whatever the opened file had.
    for (const auto& source : {path, plain}) {
        const auto opened = starbench::read_project(source, starbench::HistoryStorage::shared(), {},
                                                    starbench::SnapshotLoading::on_demand);
        REQUIRE(opened.document);
        const auto again = directory / "again.xisf";
        for (const bool checksums : {false, true}) {
            options.checksums = checksums;
            starbench::save_project(*opened.document, composite, again, options);
            CHECK((checked_blocks(read_bytes(again)) > 0) == checksums);
            const auto read = starbench::read_project(again);
            REQUIRE(read.document);
            REQUIRE(read.document->archive().snapshots.size() == 1);
            CHECK(starbench::test::same_state(
                starbench::test::snapshot(*read.document->archive().snapshots[0].document),
                starbench::test::snapshot(*document.archive().snapshots[0].document)));
        }
    }
}

TEST_CASE("Projects with checksums report damage to each kind of block", "[project]") {
    const auto path = starbench::test::fresh_directory("project_checksums_damage") / "work.xisf";
    // Noise in every bit is stored as it is, so that damaged bytes still decode.
    Document document(test_image(9, 7, 3, 1));
    starbench::ImageMetadata metadata;
    metadata.icc_profile.assign(200, std::byte{7});
    document.set_metadata(metadata);
    const auto layer = document.add_pixel_layer(test_image(9, 7, 3, 2), "Second", 1);
    document.set_layer_mask(layer, test_image(9, 7, 1, 3));
    document.set_selection(test_image(9, 7, 1, 4));
    const Image composite = document.flattened_image();
    // A snapshot that shares no block with the current layers.
    Document other(test_image(9, 7, 3, 5));
    other.set_layer_mask(other.active_layer(), test_image(9, 7, 1, 6));
    other.set_selection(test_image(9, 7, 1, 7));
    auto archive = document.archive();
    archive.snapshots.push_back({"Other", std::make_shared<const Document>(other),
                                 std::make_shared<const Image>(test_image(9, 7, 3, 8))});
    document.set_archive(archive);
    starbench::ProjectSaveOptions options;
    options.checksums = true;
    starbench::save_project(document, composite, path, options);
    const std::string file = read_bytes(path);
    const std::string xml = header_xml(file);
    const auto snapshot = xml.find("<sb:Snapshot ");
    const auto damage = [&](const std::string& tag, std::size_t from) {
        const auto [position, size] = attachment_of(xml.substr(from), tag);
        std::string damaged = file;
        damaged[position + size / 2] = static_cast<char>(damaged[position + size / 2] ^ 1);
        starbench::test::write_file(path, damaged);
        return damaged;
    };
    const auto on_demand = [&] {
        return starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                       starbench::SnapshotLoading::on_demand);
    };

    const auto refused = [](const std::string& block) {
        return Catch::Matchers::Matches(".*" + block + ".* does not match its checksum.*");
    };

    SECTION("current state") {
        const auto [tag, name] = GENERATE(table<std::string, std::string>({
            {"<Image ", "Image 'composite'"},
            {"<ICCProfile ", "ICCProfile"},
            {"<sb:Pixels ", "sb:Pixels"},
            {"<sb:Mask ", "sb:Mask"},
            {"<sb:Selection ", "sb:Selection"},
        }));
        CAPTURE(tag);
        damage(tag, 0);
        const std::string message = "the data block of " + name;
        CHECK_THROWS_WITH(starbench::read_project(path), refused(message));
        CHECK_THROWS_WITH(on_demand(), refused(message));
    }
    SECTION("snapshot") {
        const auto tag = GENERATE(as<std::string>{}, "<sb:Composite ", "<sb:Pixels ", "<sb:Mask ",
                                  "<sb:Selection ");
        CAPTURE(tag);
        const std::string damaged = damage(tag, snapshot);
        const std::string message = "the data block of " + tag.substr(1, tag.size() - 2);
        CHECK_THROWS_WITH(starbench::read_project(path), refused(message));
        // Read on demand, the damage is noticed when the snapshot is used or saved, and the save
        // leaves the file.
        const auto opened = on_demand();
        REQUIRE(opened.document);
        const auto& deferred = opened.document->archive().snapshots.at(0);
        CHECK_THROWS_WITH(deferred.loaded(), refused(message));
        if (tag == "<sb:Composite ") {
            CHECK_THROWS_WITH(deferred.load_composite(), refused(message));
        }
        options.checksums = GENERATE(false, true);
        CHECK_THROWS_WITH(starbench::save_project(*opened.document, composite, path, options),
                          refused(message));
        CHECK(read_bytes(path) == damaged);
    }
    SECTION("without checksums the same damage to a layer is not noticed") {
        starbench::save_project(document, composite, path);
        std::string plain = read_bytes(path);
        const auto [position, size] = attachment_of(header_xml(plain), "<sb:Pixels ");
        plain[position + size / 2] = static_cast<char>(plain[position + size / 2] ^ 1);
        starbench::test::write_file(path, plain);
        CHECK_NOTHROW(starbench::read_project(path));
    }
}

TEST_CASE("Projects keep the groups within the nesting the reader takes", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_nesting");
    const auto path = directory / "work.xisf";
    const auto nested = [](std::size_t groups) {
        Document document(Image(4, 3, 3));
        LayerId inner = document.layer_at(0).id();
        for (std::size_t i = 0; i < groups; ++i) {
            inner = document.group_layer(inner, "Group " + std::to_string(i + 1));
        }
        return document;
    };
    // 60 groups about the layer: xisf, sb:Project, the groups, sb:Layer and sb:Pixels are 64
    // levels, the most the reader takes.
    Document deepest = nested(60);
    starbench::save_project(deepest, deepest.flattened_image(), path);
    const ProjectReading reading = starbench::read_project(path);
    REQUIRE(reading.document.has_value());
    CHECK(reading.document->layer_count() == 61);

    // One more is refused before the file is touched.
    const std::string before = read_bytes(path);
    Document deeper = nested(61);
    CHECK_THROWS_AS(starbench::save_project(deeper, deeper.flattened_image(), path), ImageIoError);
    CHECK_THROWS_WITH(starbench::save_project(deeper, deeper.flattened_image(), path),
                      ContainsSubstring("lies in 61 groups") && ContainsSubstring("at most 60"));
    CHECK(read_bytes(path) == before);
}

TEST_CASE("Projects with identifiers beyond what a document takes are refused", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_identifiers");
    const auto path = directory / "work.xisf";
    Document document(Image(4, 3, 3));
    const Image composite = document.flattened_image();
    const auto with_identifier = [&](const std::string& id) {
        starbench::save_project(document, composite, path);
        edit_header(path, R"(active="1")", "active=\"" + id + "\"");
        edit_header(path, R"(<sb:Layer kind="pixel" id="1")",
                    "<sb:Layer kind=\"pixel\" id=\"" + id + "\"");
    };
    // The largest: the document goes on numbering above it.
    with_identifier("9223372036854775807");
    const ProjectReading reading = starbench::read_project(path);
    REQUIRE(reading.document.has_value());
    Document read = reading.document->copy_of_current_state();
    const LayerId added = read.add_pixel_layer(Image(4, 3, 3), "New", 1);
    CHECK(static_cast<std::uint64_t>(added) == 9223372036854775808ULL);
    // Above it, up to the largest number an attribute can hold, the project is refused: the
    // numbers of new layers would come round to 0.
    for (const std::string id : {"9223372036854775808", "18446744073709551615"}) {
        CAPTURE(id);
        with_identifier(id);
        CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
        CHECK_THROWS_WITH(starbench::read_project(path),
                          ContainsSubstring("above the largest a document takes"));
    }
}

TEST_CASE("Reading a project stops at the cancellation flag", "[project]") {
    const auto directory = starbench::test::fresh_directory("project_cancelled");
    const auto path = directory / "work.xisf";
    Document document(Image(64, 48, 3));
    starbench::save_project(document, document.flattened_image(), path);
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    SECTION("during the last block") {
        cancel = false;
        context.progress = [&](double value) {
            if (value > 0.9 && value < 1.0) {
                cancel = true;
            }
        };
    }
    SECTION("before reading") {}
    CHECK_THROWS_AS(starbench::read_project(path, starbench::HistoryStorage::shared(), context),
                    starbench::ProcessCancelled);
}

TEST_CASE("Project history survives repeated saves independently of undo and named snapshots",
          "[project]") {
    const auto path = starbench::test::fresh_directory("archive_round_trip") / "steps.xisf";
    Document document(test_image(13, 9, 3, 5));
    const auto& curves = listed("curves");
    document.apply(curves, curves.default_parameters());
    document.comment_step(0, "Test <&>\nRGB");
    document.link_step(0, "step-a");
    document.set_archive({{}, {}, "workflow A"});
    document.add_snapshot("Before <crop>", document.render());
    document.rename_layer(document.active_layer(), "First");
    document.rename_layer(document.active_layer(), "Undone");
    document.undo();
    starbench::save_project(document, document.flattened_image(), path);
    auto opened = starbench::read_project(path);
    REQUIRE(opened.document);
    auto& next = *opened.document;
    CHECK_FALSE(next.can_undo());
    CHECK(next.archive().workflow == "workflow A");
    REQUIRE(next.archive().steps.size() == 2);
    const auto& first = next.archive().steps.front();
    CHECK(first.comment == "Test <&>\nRGB");
    CHECK(first.program == starbench::version());
    CHECK(first.workflow_step == "step-a");
    CHECK(first.target == document.history()[0].target);
    CHECK(first.process == document.history()[0].process);
    CHECK(first.recorded.has_value());
    CHECK(next.archive().steps.back().description == document.history()[1].description);
    next.rename_layer(next.active_layer(), "Second");
    starbench::save_project(next, next.flattened_image(), path);
    const auto again = starbench::read_project(path);
    REQUIRE(again.document);
    CHECK(again.document->archive().steps.size() == 3);
    REQUIRE(again.document->archive().snapshots.size() == 1);
    const auto& saved = again.document->archive().snapshots.front();
    CHECK(saved.name == "Before <crop>");
    REQUIRE(saved.created);
    REQUIRE(document.archive().snapshots.front().created);
    CHECK(std::chrono::time_point_cast<std::chrono::milliseconds>(
              *document.archive().snapshots.front().created) == *saved.created);
    CHECK(starbench::snapshot_position(*again.document, saved) == 1);
    CHECK(saved.document->archive().steps.size() == 1);
    CHECK(saved.document->archive().snapshots.empty());
    CHECK(saved.document->archive().workflow == "workflow A");
    CHECK(saved.document->layer_at(0).name() != "Second");
    CHECK(std::ranges::equal(saved.composite->samples(), document.render()->samples()));
}

TEST_CASE("Shared snapshot pixels are written and loaded once", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_sharing") / "shared.xisf";
    Document document(test_image(13, 9, 3, 5));
    const auto picture = document.render();
    document.add_snapshot("First", picture);
    document.add_snapshot("Second", picture);
    starbench::ProjectSaveOptions options;
    options.checksums = GENERATE(false, true);
    starbench::save_project(document, document.flattened_image(), path, options);
    const auto opened = starbench::read_project(path);
    REQUIRE(opened.document);
    const auto& snapshots = opened.document->archive().snapshots;
    REQUIRE(snapshots.size() == 2);
    CHECK(snapshots[0].composite == snapshots[1].composite);
    const auto& pixels = opened.document->layer_at(0).pixels();
    REQUIRE(pixels);
    CHECK(snapshots[0].document->layer_at(0).pixels() == pixels);
    CHECK(snapshots[1].document->layer_at(0).pixels() == pixels);
    CHECK(std::ranges::equal(picture->samples(), snapshots[0].composite->samples()));

    // Saved again from the open file, the shared blocks are still written once.
    const auto size = std::filesystem::file_size(path);
    const auto deferred = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                  starbench::SnapshotLoading::on_demand);
    REQUIRE(deferred.document);
    starbench::save_project(*deferred.document, document.flattened_image(), path, options);
    CHECK(std::filesystem::file_size(path) == size);
}

TEST_CASE("Shared snapshot pixels with another checksum are verified themselves", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_sharing_checksum") / "shared.xisf";
    Document document(test_image(13, 9, 3, 5));
    document.add_snapshot("First", document.render());
    starbench::ProjectSaveOptions options;
    options.checksums = true;
    starbench::save_project(document, document.flattened_image(), path, options);
    // The snapshot's layer names the attachment of the current one with a wrong digest.
    std::string file = read_bytes(path);
    const auto pixels = file.find("<sb:Pixels ", file.find("<sb:Snapshot "));
    const auto digest = file.find("sha-256:", pixels) + 8;
    file[digest] = file[digest] == '0' ? '1' : '0';
    starbench::test::write_file(path, file);
    CHECK_THROWS_WITH(starbench::read_project(path),
                      ContainsSubstring("does not match its checksum"));
}

TEST_CASE("Project variants keep their tree and share pixels across deferred saves", "[project]") {
    const auto path = starbench::test::fresh_directory("variant_tree") / "tree.xisf";
    Document document(test_image(13, 9, 3, 5));
    const auto picture = document.render();
    document.add_snapshot("Original", picture);
    document.add_snapshot("Other", std::make_shared<const Image>(*picture));
    Image different = *picture;
    different.samples().back() = -0.0F;
    document.add_snapshot("Checkpoint", std::make_shared<const Image>(std::move(different)));
    auto archive = document.archive();
    archive.snapshots[0].variant = starbench::ProjectVariant{"a", "", "a & b", "", true};
    archive.snapshots[1].variant = starbench::ProjectVariant{"b", "a", "<test>", "AQID", false};
    archive.active_variant = "b";
    document.set_archive(archive);
    starbench::save_project(document, document.flattened_image(), path);

    SECTION("metadata is available before loading pixels") {
        auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                              starbench::SnapshotLoading::on_demand);
        REQUIRE(opened.document);
        CHECK(opened.format_version == starbench::project_format_version);
        CHECK(opened.reader_version == "1.2");
        const auto& tree = opened.document->archive();
        CHECK(tree.active_variant == "b");
        REQUIRE(tree.snapshots.size() == 3);
        CHECK_FALSE(tree.snapshots[1].document);
        CHECK(tree.snapshots[1].variant == archive.snapshots[1].variant);
        CHECK(tree.snapshots[1].loaded().variant == archive.snapshots[1].variant);
        starbench::save_project(*opened.document, opened.document->flattened_image(), path);
        const auto again = starbench::read_project(path);
        REQUIRE(again.document);
        const auto& saved = again.document->archive().snapshots;
        REQUIRE(saved.size() == 3);
        CHECK(saved[0].variant == archive.snapshots[0].variant);
        CHECK(saved[1].variant == archive.snapshots[1].variant);
        CHECK_FALSE(saved[2].variant);
        CHECK(saved[0].composite == saved[1].composite);
        CHECK(saved[0].composite != saved[2].composite);
        CHECK(std::signbit(saved[2].composite->samples().back()));
        CHECK(saved[0].document->layer_at(0).pixels() == again.document->layer_at(0).pixels());
    }
    SECTION("malformed trees are refused on input") {
        const auto replacement = GENERATE(R"(parent="b")", R"(parent="z")", R"(parent="")");
        edit_header(path, R"(parent="a")", replacement);
        CHECK_THROWS_AS(starbench::read_project(path), ImageIoError);
    }
    SECTION("invalid metadata cannot replace the original") {
        SECTION("duplicate identifiers") { archive.snapshots[1].variant->id = "a"; }
        SECTION("missing active variant") { archive.active_variant = "gone"; }
        SECTION("two main variants") { archive.snapshots[1].variant->primary = true; }
        SECTION("oversized thumbnail") { archive.snapshots[1].variant->thumbnail.resize(131073); }
        document.set_archive(std::move(archive));
        CHECK_THROWS_AS(starbench::save_project(document, *picture, path), ImageIoError);
        CHECK(starbench::read_project(path).document->archive().active_variant == "b");
    }
}

TEST_CASE("Project saves release each deferred variant before reading the next", "[project]") {
    const auto path = starbench::test::fresh_directory("variant_memory") / "tree.xisf";
    Document document(test_image(32, 24, 1, 5));
    // The last composite repeats the first after its pixels have gone out of scope.
    for (unsigned seed : {1U, 2U, 3U, 1U}) {
        Image picture(32, 24, 1);
        picture.samples().front() = static_cast<float>(seed);
        picture.samples().back() = payload_nan();
        document.add_snapshot("Branch", std::make_shared<const Image>(std::move(picture)));
    }
    auto tree = document.archive();
    tree.active_variant = "0";
    for (std::size_t i = 0; i < tree.snapshots.size(); ++i) {
        tree.snapshots[i].variant =
            starbench::ProjectVariant{std::to_string(i), i ? "0" : "", "", "", i == 0};
    }
    document.set_archive(std::move(tree));
    const auto first = starbench::save_project(document, document.flattened_image(), path);
    auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                          starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    std::weak_ptr<const Document> previous;
    std::weak_ptr<const Image> pixels;
    bool overlap = false;
    std::size_t reads = 0;
    auto archive = opened.document->archive();
    for (auto& branch : archive.snapshots) {
        REQUIRE(branch.source);
        auto source = std::make_shared<starbench::SnapshotSource>(*branch.source);
        source->read = [&, read = source->read](const auto& steps, const auto& context) {
            overlap |= !previous.expired() || !pixels.expired();
            auto state = read(steps, context);
            previous = state.first;
            pixels = state.second;
            ++reads;
            return state;
        };
        branch.source = std::move(source);
    }
    opened.document->set_archive(std::move(archive));
    const auto saved =
        starbench::save_project(*opened.document, opened.document->flattened_image(), path);
    // Each source is read twice: once to size the header, once to write its blocks.
    CHECK(reads == 8);
    CHECK_FALSE(overlap);
    CHECK(previous.expired());
    CHECK(pixels.expired());
    CHECK(saved.layer_bytes == first.layer_bytes);
    const auto again = starbench::read_project(path);
    REQUIRE(again.document);
    const auto& branches = again.document->archive().snapshots;
    REQUIRE(branches.size() == 4);
    CHECK(branches.front().composite == branches.back().composite);
    CHECK(branches[1].composite->samples().front() == 2.0F);
    CHECK(branches[2].composite->samples().front() == 3.0F);
}

TEST_CASE("Project saves refuse a snapshot source that gives other images when read again",
          "[project]") {
    const auto directory = starbench::test::fresh_directory("snapshot_changing_source");
    const auto path = directory / "changing.xisf";
    Document document(test_image(1, 1, 1, 1));
    document.add_pixel_layer(test_image(1, 1, 1, 2), "Layer", 1);
    const bool changing = GENERATE(false, true);
    CAPTURE(changing);
    // A source of one pixel that gives 512 by 512 pixels when it is read the second time, where
    // it changes.
    std::size_t reads = 0;
    auto source = std::make_shared<starbench::SnapshotSource>();
    source->read = [&](const auto&, const auto&) {
        const std::size_t width = changing && reads++ > 0 ? 512 : 1;
        auto state = std::make_shared<Document>(test_image(width, width, 1, 3));
        state->add_pixel_layer(test_image(width, width, 1, 4), "Layer", 1);
        auto picture = std::make_shared<const Image>(state->flattened_image());
        return starbench::SnapshotSource::State{std::move(state), std::move(picture)};
    };
    auto archive = document.archive();
    archive.snapshots.push_back({"Source", {}, {}, std::nullopt, source});
    document.set_archive(std::move(archive));
    std::vector<double> progress;
    starbench::ExecutionContext context;
    context.progress = [&](double fraction) { progress.push_back(fraction); };
    if (changing) {
        CHECK_THROWS_WITH(
            starbench::save_project(document, document.flattened_image(), path, {}, context),
            ContainsSubstring("other images when it was read again"));
        CHECK(reads == 2);
        CHECK(std::filesystem::is_empty(directory));
    } else {
        starbench::save_project(document, document.flattened_image(), path, {}, context);
        const auto saved = starbench::read_project(path);
        REQUIRE(saved.document);
        CHECK(saved.document->archive().snapshots.at(0).composite->width() == 1);
        CHECK(progress.back() == 1.0);
    }
}

TEST_CASE("Project saves compare released attachments across subblocks", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_blocks") / "parts.xisf";
    Document document(Image(1400, 1400, 3));
    // The first shuffled subblock is noise. The last includes a constant byte plane.
    auto picture = std::make_shared<Image>(1400, 1400, 3);
    std::mt19937 random(17);
    for (float& sample : picture->samples()) {
        sample = std::bit_cast<float>(static_cast<std::uint32_t>(random() & 0x00FFFFFFU));
    }
    document.add_snapshot("First", picture);
    // Separate attachments force the deferred save to compare the released first block
    // with the second, rather than recognising a repeated offset in the source file.
    document.add_snapshot("Repeat", std::make_shared<const Image>(*picture));
    auto last = std::make_shared<Image>(1400, 1400, 3);
    last->samples().back() = 0.5F;
    document.add_snapshot("Last", last);
    starbench::ProjectSaveOptions options;
    options.compress_composite = true;
    const auto first = starbench::save_project(document, document.flattened_image(), path, options);
    auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                          starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    const auto saved = starbench::save_project(*opened.document, opened.document->flattened_image(),
                                               path, options);
    CHECK(saved.layer_bytes + picture->samples().size_bytes() == first.layer_bytes);
    const auto again = starbench::read_project(path);
    REQUIRE(again.document);
    const auto& branches = again.document->archive().snapshots;
    REQUIRE(branches.size() == 3);
    CHECK(branches[0].composite == branches[1].composite);
    CHECK(std::ranges::equal(std::as_bytes(branches[1].composite->samples()),
                             std::as_bytes(picture->samples())));
    CHECK(branches[2].composite->samples().back() == 0.5F);
}

TEST_CASE("Project progress accounts for shared deferred layers before the final flush",
          "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_progress") / "tree.xisf";
    Document document(test_image(256, 256, 1, 1));
    document.add_pixel_layer(test_image(256, 256, 1, 2), "Shared", 1);
    document.set_selection(test_image(256, 256, 1, 3));
    for (unsigned i = 0; i < 32; ++i) {
        document.add_snapshot("Branch",
                              std::make_shared<const Image>(test_image(256, 256, 1, 4 + i)));
    }
    auto archive = document.archive();
    archive.active_variant = "0";
    for (std::size_t i = 0; i < archive.snapshots.size(); ++i) {
        archive.snapshots[i].variant =
            starbench::ProjectVariant{std::to_string(i), i ? "0" : "", "", "", i == 0};
    }
    document.set_archive(std::move(archive));
    starbench::save_project(document, document.flattened_image(), path);
    auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                          starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    starbench::ExecutionContext context;
    context.thread_limit = 7;
    std::vector<double> progress;
    context.progress = [&](double value) { progress.push_back(value); };
    starbench::ProjectSaveOptions options;
    options.digest = true;
    starbench::save_project(*opened.document, opened.document->flattened_image(), path, options,
                            context);
    REQUIRE(progress.size() > 32);
    CHECK(std::is_sorted(progress.begin(), progress.end()));
    CHECK(progress.back() == 1.0);
    CHECK(progress[progress.size() - 2] < 1.0);
    // The shares depend on compression and the digest implementation. Even flushing the
    // entire small file at once must not include the unused copies of the shared layers.
    for (std::size_t i = 1; i < progress.size(); ++i)
        CHECK(progress[i] - progress[i - 1] < 0.2);
}

TEST_CASE("Project saves omit the default Multiscale Detail blend for earlier readers",
          "[project]") {
    const auto path = starbench::test::fresh_directory("multiscale_blend") / "detail.xisf";
    Document document(test_image(64, 48, 1, 3));
    const auto& detail = listed("multiscale_detail");
    auto parameters = detail.default_parameters();
    const std::string blend = GENERATE(std::string("add"), std::string("hard_light"));
    parameters.set("blend", blend);
    parameters.set("scale_1_amount", 1.0);
    const auto layer = document.add_adjustment_layer(detail, parameters, "Detail", 1);
    const auto picture = document.render();
    starbench::save_project(document, *picture, path);
    const auto xml = header_xml(read_bytes(path));
    CHECK((xml.find(R"(<sb:Parameter id="blend")") == std::string::npos) == (blend == "add"));
    auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    CHECK(saved.document->layer(layer).parameters()->choice("blend") == blend);
    CHECK(std::ranges::equal(saved.document->render()->samples(), picture->samples()));
}

TEST_CASE("Project saves retain automatic and edited Faint Stars layers in deferred snapshots",
          "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_stars") / "stars.xisf";
    Document document(test_image(64, 48, 1, 3));
    const auto& stars = listed("faint_stars");
    auto parameters = stars.default_parameters();
    const std::string edits = GENERATE(std::string{}, std::string("64x48:-914,+1623"));
    parameters.set("star_edits", edits);
    const auto layer = document.add_adjustment_layer(stars, parameters, "Stars", 1);
    const auto picture = document.render();
    document.add_snapshot("Before", picture);
    starbench::save_project(document, *picture, path);
    const auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    REQUIRE(opened.document->archive().snapshots.at(0).source);
    starbench::save_project(*opened.document, *picture, path);
    const auto xml = header_xml(read_bytes(path));
    CHECK((xml.find(R"(<sb:Parameter id="star_edits")") == std::string::npos) == edits.empty());
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    const auto& snapshot = saved.document->archive().snapshots.at(0);
    REQUIRE(snapshot.document);
    CHECK(snapshot.document->layer(layer).parameters()->text("star_edits") == edits);
    auto restored = *snapshot.document;
    CHECK(std::ranges::equal(restored.render()->samples(), picture->samples()));
}

TEST_CASE("Project saves validate deferred weights even when the picture uses the same block",
          "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_weights") / "weights.xisf";
    Document document(test_image(32, 32, 1, 1));
    document.set_selection(test_image(32, 32, 1, 2));
    auto picture = std::make_shared<Image>(32, 32, 1);
    picture->samples().back() = 2.0F;
    document.add_snapshot("Before", picture);
    document.clear_selection();
    starbench::save_project(document, document.flattened_image(), path);
    // Point the selection at a perfectly readable composite with an out-of-range value.
    const auto xml = header_xml(read_bytes(path));
    const auto attributes = [&](const std::string& tag) {
        const auto start = xml.find(" geometry=", xml.find(tag));
        return xml.substr(start, xml.find_first_of("/>", start) - start);
    };
    edit_header(path, attributes("<sb:Selection "), attributes("<sb:Composite "));
    const auto original = read_bytes(path);
    const auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    // A comparison only needs the stored composite. Restoring or saving must also
    // read and validate the selection.
    const auto& deferred = opened.document->archive().snapshots.at(0);
    CHECK(std::ranges::equal(deferred.load_composite()->samples(), picture->samples()));
    CHECK_THROWS_AS(deferred.loaded(), ImageIoError);
    CHECK_THROWS_AS(starbench::save_project(*opened.document, document.flattened_image(), path),
                    ImageIoError);
    CHECK(read_bytes(path) == original);
}

TEST_CASE("Project saves retain a verified deferred zstd frame", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_frame") / "frame.xisf";
    Document document(test_image(32, 32, 1, 1));
    document.add_snapshot("Black", std::make_shared<const Image>(32, 32, 1));
    starbench::save_project(document, document.flattened_image(), path);
    auto file = read_bytes(path);
    const auto xml = header_xml(file);
    const auto [offset, size] = attachment_of(xml, "<sb:Composite ");
    // A frame with a checksum can be told apart from one made by the project compressor.
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> encoder(ZSTD_createCCtx(), ZSTD_freeCCtx);
    REQUIRE(encoder);
    REQUIRE_FALSE(ZSTD_isError(ZSTD_CCtx_setParameter(encoder.get(), ZSTD_c_checksumFlag, 1)));
    const std::string black(4096, '\0');
    std::string frame(ZSTD_compressBound(black.size()), '\0');
    const auto count =
        ZSTD_compress2(encoder.get(), frame.data(), frame.size(), black.data(), black.size());
    REQUIRE_FALSE(ZSTD_isError(count));
    frame.resize(count);
    REQUIRE(frame != file.substr(offset, size));
    const auto location = xml.find("attachment:", xml.find("<sb:Composite "));
    const auto end = xml.find('>', location);
    file.append(frame);
    starbench::test::write_file(path, file);
    edit_header(path, xml.substr(location, end - location),
                "attachment:" + std::to_string(file.size() - count) + ":" + std::to_string(count) +
                    R"(" compression="zstd+sh:4096:4" subblocks=")" + std::to_string(count) +
                    R"(,4096")");
    const auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    starbench::save_project(*opened.document, document.flattened_image(), path);
    const auto saved = read_bytes(path);
    const auto [start, length] = attachment_of(header_xml(saved), "<sb:Composite ");
    CHECK(saved.substr(start, length) == frame);
}

TEST_CASE("Project saves encode a deferred block anew whose subblock list the writer would not "
          "write",
          "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_subblock_list") / "list.xisf";
    Document document(test_image(32, 32, 1, 1));
    const auto picture = std::make_shared<const Image>(test_image(32, 32, 1, 2));
    document.add_snapshot("Before", picture);
    starbench::save_project(document, document.flattened_image(), path);
    // Subblocks of size 0 after the last one: the sizes still add up and the block reads as
    // before, but its list needs far more room in the header than the writer keeps for it.
    const auto xml = header_xml(read_bytes(path));
    const auto start = xml.find(R"(subblocks=")", xml.find("<sb:Composite "));
    REQUIRE(start != std::string::npos);
    const auto list = xml.substr(start, xml.find('"', start + 11) + 1 - start);
    std::string longer = list.substr(0, list.size() - 1);
    for (int i = 0; i < 3000; ++i) {
        longer += ":0,0";
    }
    edit_header_moving_attachments(path, list, longer + '"');
    const auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    REQUIRE(opened.document->archive().snapshots.at(0).source);
    CHECK_NOTHROW(starbench::save_project(*opened.document, document.flattened_image(), path));
    // Encoded anew: one subblock, as the writer writes it.
    const auto saved_xml = header_xml(read_bytes(path));
    const auto saved_start = saved_xml.find(R"(subblocks=")", saved_xml.find("<sb:Composite "));
    REQUIRE(saved_start != std::string::npos);
    const auto saved_list =
        saved_xml.substr(saved_start, saved_xml.find('"', saved_start + 11) + 1 - saved_start);
    CHECK(saved_list.find(':') == std::string::npos);
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    CHECK(std::ranges::equal(saved.document->archive().snapshots.at(0).composite->samples(),
                             picture->samples()));
}

TEST_CASE("A damaged deferred snapshot cannot replace a project on save", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_failure") / "saved.xisf";
    Document document(test_image(100, 100, 1, 5));
    document.add_snapshot("Separate picture", std::make_shared<const Image>(100, 100, 1));
    starbench::save_project(document, document.flattened_image(), path);
    auto bytes = read_bytes(path);
    const auto [offset, size] = attachment_of(header_xml(bytes), "<sb:Composite ");
    REQUIRE(size > 0);
    bytes[offset] = '\xFF';
    starbench::test::write_file(path, bytes);
    const auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                                starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    REQUIRE(opened.document->archive().snapshots.size() == 1);
    CHECK_THROWS_AS(opened.document->archive().snapshots.front().loaded(), ImageIoError);
    CHECK_THROWS_AS(starbench::save_project(*opened.document, document.flattened_image(), path),
                    ImageIoError);
    CHECK(read_bytes(path) == bytes);
}

TEST_CASE("On-demand snapshots retain their history and survive project replacement", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_lazy") / "saved.xisf";
    auto document = rich_document();
    const auto before = starbench::test::snapshot(document);
    const auto picture = document.render();
    document.add_snapshot("Before", picture);
    document.clear_selection();
    starbench::save_project(document, document.flattened_image(), path);
    auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {},
                                          starbench::SnapshotLoading::on_demand);
    REQUIRE(opened.document);
    auto archive = opened.document->archive();
    REQUIRE(archive.snapshots.size() == 1);
    auto& deferred = archive.snapshots.front();
    REQUIRE(deferred.source);
    CHECK(starbench::snapshot_position(*opened.document, deferred) ==
          starbench::snapshot_position(document, document.archive().snapshots.front()));
    CHECK_FALSE(deferred.document);
    CHECK_FALSE(deferred.composite);
    deferred.name = "Renamed";
    opened.document->set_archive(archive);
    std::atomic<bool> stop{true};
    starbench::ExecutionContext context;
    context.cancel = &stop;
    CHECK_THROWS_AS(deferred.loaded(context), starbench::ProcessCancelled);
    CHECK_THROWS_AS(deferred.load_composite(context), starbench::ProcessCancelled);
    starbench::save_project(*opened.document, opened.document->flattened_image(), path);
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    REQUIRE(saved.document->archive().snapshots.size() == 1);
    const auto& copy = saved.document->archive().snapshots.front();
    CHECK(copy.name == "Renamed");
    CHECK(starbench::test::same_state(starbench::test::snapshot(*copy.document), before));
    // Replace the path with unrelated contents before the first explicit open.
    Document other(test_image(13, 9, 3, 5));
    starbench::save_project(other, other.flattened_image(), path);
    const auto loaded = deferred.loaded();
    CHECK(loaded.name == "Renamed");
    CHECK(starbench::test::same_state(starbench::test::snapshot(*loaded.document), before));
    CHECK(std::ranges::equal(std::as_bytes(loaded.composite->samples()),
                             std::as_bytes(picture->samples())));
    CHECK_FALSE(deferred.document);
}

TEST_CASE("Snapshots keep an independent stack, selection and metadata", "[project]") {
    const auto path = starbench::test::fresh_directory("archive_snapshot") / "snapshot.xisf";
    auto document = rich_document();
    const auto before = starbench::test::snapshot(document);
    document.add_snapshot("Layers", document.render());
    document.clear_selection();
    starbench::save_project(document, document.flattened_image(), path);
    const auto opened = starbench::read_project(path);
    REQUIRE(opened.document);
    REQUIRE(opened.document->archive().snapshots.size() == 1);
    const auto& saved = opened.document->archive().snapshots.front();
    CHECK(starbench::test::same_state(starbench::test::snapshot(*saved.document), before));
    CHECK_FALSE(opened.document->selection());
}

TEST_CASE("A project archive is optional and does not require the recorded processes",
          "[project]") {
    const auto path = starbench::test::fresh_directory("archive_reader") / "steps.xisf";
    Document document(test_image(13, 9, 3, 7));
    SECTION("original format") {
        starbench::save_project(document, document.flattened_image(), path);
        edit_header(path, R"(format="1.1" reader="1.1")", R"(format="1.0" reader="1.0")");
        const auto opened = starbench::read_project(path);
        REQUIRE(opened.document);
        CHECK(opened.document->archive().steps.empty());
    }
    SECTION("uninstalled process") {
        const auto& curves = listed("curves");
        document.apply(curves, curves.default_parameters());
        starbench::save_project(document, document.flattened_image(), path);
        edit_header(path, R"(process="curves")", R"(process="absent")");
        const auto opened = starbench::read_project(path);
        REQUIRE(opened.document);
        REQUIRE(opened.document->archive().steps.size() == 1);
        const auto& step = opened.document->archive().steps.front();
        REQUIRE(step.process);
        CHECK(step.process->process == "absent");
        CHECK(step.process->parameters == document.history().front().process->parameters);
    }
}

TEST_CASE("Snapshots follow their own branch across undo and saving", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_branch") / "branch.xisf";
    Document document(test_image(13, 9, 3, 5));
    // Even a coarse clock cannot make two edits with different parameters the same edit.
    document.set_step_clock([] { return starbench::StepTime{}; });
    const auto& stretch = listed("midtone_stretch");
    auto settings = stretch.default_parameters();
    settings.set("midtone", 0.3);
    document.apply(stretch, settings);
    document.add_snapshot("First", document.render());
    document.comment_step(0, "A later note");
    document.undo();
    CHECK(starbench::snapshot_position(document, document.archive().snapshots.front()) == 1);
    settings.set("midtone", 0.7);
    document.apply(stretch, settings);
    CHECK_FALSE(starbench::snapshot_position(document, document.archive().snapshots.front()));
    document.add_snapshot("Second", document.render());
    auto archive = document.archive();
    archive.snapshots.front().created.reset();
    document.set_archive(std::move(archive));
    starbench::save_project(document, document.flattened_image(), path);
    const auto read = starbench::read_project(path);
    REQUIRE(read.document);
    const auto& saved = read.document->archive().snapshots;
    REQUIRE(saved.size() == 2);
    CHECK_FALSE(saved.front().created);
    CHECK_FALSE(starbench::snapshot_position(*read.document, saved.front()));
    CHECK(starbench::snapshot_position(*read.document, saved.back()) == 1);
}

TEST_CASE("Project identifiers remain reserved across saves and snapshots", "[project]") {
    const auto path = starbench::test::fresh_directory("layer_ids") / "input.xisf";
    Document document(test_image(13, 9, 3, 5));
    const auto id = document.add_pixel_layer(test_image(13, 9, 3, 7), "Stars", 1);
    document.remove_layer(id);
    SECTION("archived targets in older projects") {
        starbench::save_project(document, document.flattened_image(), path);
        edit_header(path, R"(next-layer="3")", R"(other="3")");
    }
    SECTION("the limit survives even without applied steps") {
        document.undo();
        document.undo();
        document.add_snapshot("Base", document.render());
        starbench::save_project(document, document.flattened_image(), path);
    }
    auto opened = starbench::read_project(path);
    REQUIRE(opened.document);
    if (!opened.document->archive().snapshots.empty()) {
        auto copy = *opened.document->archive().snapshots.front().document;
        CHECK(copy.add_pixel_layer(test_image(13, 9, 3, 1), "Dust", 1) != id);
    }
    CHECK(opened.document->add_pixel_layer(test_image(13, 9, 3, 1), "Dust", 1) != id);
}

TEST_CASE("Project and picture publication can veto a late change", "[project]") {
    const auto path = starbench::test::fresh_directory("late_save") / "input.xisf";
    Document document(test_image(13, 9, 3, 5));
    document.add_snapshot("Kept", document.render());
    starbench::save_project(document, document.flattened_image(), path);
    Document replacement(test_image(13, 9, 3, 8));
    bool checked = false;
    const auto veto = [&](const auto& temporary, const auto& destination) {
        checked = std::filesystem::exists(temporary) && destination == path;
        throw std::runtime_error("changed destination");
    };
    SECTION("project") {
        starbench::ProjectSaveOptions options;
        options.before_publish = veto;
        CHECK_THROWS_AS(
            starbench::save_project(replacement, replacement.flattened_image(), path, options),
            ImageIoError);
    }
    SECTION("picture") {
        starbench::SaveOptions options;
        options.before_publish = veto;
        CHECK_THROWS_AS(starbench::save_image(replacement.flattened_image(), path, options),
                        ImageIoError);
    }
    CHECK(checked);
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    CHECK(saved.document->archive().snapshots.size() == 1);
}

TEST_CASE("Projects keep the snapshots and variants of any number of channels", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_channels") / "channels.xisf";
    const std::size_t channels = GENERATE(std::size_t{2}, std::size_t{4}, std::size_t{5});
    const bool variant = GENERATE(false, true);
    const auto mode =
        GENERATE(starbench::SnapshotLoading::immediate, starbench::SnapshotLoading::on_demand);
    CAPTURE(channels, variant, mode == starbench::SnapshotLoading::on_demand);
    Document document(test_image(13, 9, channels, 5, {payload_nan(), -0.0F}));
    document.set_layer_mask(document.active_layer(), test_image(13, 9, 1, 6));
    document.add_pixel_layer(test_image(13, 9, channels, 7), "Second", 1);
    const auto before = starbench::test::snapshot(document);
    const auto picture = document.render();
    document.add_snapshot("Before", picture);
    if (variant) {
        auto archive = document.archive();
        archive.snapshots.front().variant = starbench::ProjectVariant{"a", "", "", "", true};
        archive.active_variant = "a";
        document.set_archive(std::move(archive));
    }
    document.set_layer_opacity(document.active_layer(), 0.5);
    const auto after = starbench::test::snapshot(document);
    starbench::save_project(document, document.flattened_image(), path);
    // Opened, then opened again as the opened project was saved.
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        auto opened = starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode);
        CHECK(opened.problem == ProjectProblem::none);
        REQUIRE(opened.document);
        CHECK(starbench::test::same_state(starbench::test::snapshot(*opened.document), after));
        CHECK(opened.document->archive().active_variant == (variant ? "a" : ""));
        REQUIRE(opened.document->archive().snapshots.size() == 1);
        const auto saved = opened.document->archive().snapshots.front().loaded();
        CHECK(saved.variant.has_value() == variant);
        CHECK(starbench::test::same_state(starbench::test::snapshot(*saved.document), before));
        CHECK(std::ranges::equal(std::as_bytes(saved.composite->samples()),
                                 std::as_bytes(picture->samples())));
        starbench::save_project(*opened.document, opened.document->flattened_image(), path);
    }
}

TEST_CASE("Projects with a step of an unknown kind open as their composite", "[project]") {
    const auto path = starbench::test::fresh_directory("unknown_step") / "steps.xisf";
    Document document(test_image(13, 9, 3, 5));
    document.rename_layer(document.active_layer(), "In the snapshot");
    document.add_snapshot("Before", document.render());
    document.undo();
    document.set_layer_opacity(document.active_layer(), 0.5);
    const Image composite = document.flattened_image();
    starbench::save_project(document, composite, path);
    // Rename (6) is the only step of the snapshot, and opacity (7) that of the current layers.
    const bool in_snapshot = GENERATE(false, true);
    const std::string kind = in_snapshot ? R"(<sb:Step kind="6")" : R"(<sb:Step kind="7")";
    const auto mode =
        GENERATE(starbench::SnapshotLoading::immediate, starbench::SnapshotLoading::on_demand);
    CAPTURE(in_snapshot, mode == starbench::SnapshotLoading::on_demand);
    SECTION("a number above the last kind") {
        edit_header(path, kind, R"(<sb:Step kind="99")");
        const auto reading =
            starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode);
        CHECK(reading.problem == ProjectProblem::newer_format);
        CHECK(reading.step_kind == 99U);
        CHECK_FALSE(reading.document.has_value());
        const Image loaded = starbench::load_image(path);
        CHECK(std::ranges::equal(loaded.samples(), composite.samples()));
    }
    SECTION("no number is damage") {
        edit_header(path, kind, R"(<sb:Step kind="x")");
        CHECK_THROWS_WITH(
            starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode),
            ContainsSubstring("invalid project history kind"));
    }
}

TEST_CASE("Projects leave out just the snapshots with an unknown process", "[project]") {
    const auto path = starbench::test::fresh_directory("snapshot_unknown") / "work.xisf";
    Document document(test_image(13, 9, 3, 5));
    document.add_snapshot("First", document.render());
    const auto& curves = listed("curves");
    document.add_adjustment_layer(curves, curves.default_parameters(), "Curves", 1);
    document.add_snapshot("With curves", document.render());
    document.undo();
    document.rename_layer(document.active_layer(), "Renamed");
    document.add_snapshot("Last", document.render());
    const auto current = starbench::test::snapshot(document);
    starbench::save_project(document, document.flattened_image(), path);
    const auto mode =
        GENERATE(starbench::SnapshotLoading::immediate, starbench::SnapshotLoading::on_demand);
    CAPTURE(mode == starbench::SnapshotLoading::on_demand);
    std::string unknown_process = "curves";
    std::string unknown_parameter;
    SECTION("an unknown process") {
        unknown_process = "future_curves";
        edit_header(path, R"(process="curves")", R"(process="future_curves")");
    }
    SECTION("an unknown parameter") {
        unknown_parameter = "future";
        edit_header(path, R"(<sb:Parameter id="interpolation")", R"(<sb:Parameter id="future")");
    }
    auto reading = starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode);
    CHECK(reading.problem == ProjectProblem::none);
    CHECK(reading.process.empty());
    CHECK(reading.parameter.empty());
    CHECK_FALSE(reading.composite_changed);
    CHECK(reading.incomplete());
    REQUIRE(reading.left_out.size() == 1);
    CHECK(reading.left_out[0].name == "With curves");
    CHECK_FALSE(reading.left_out[0].variant);
    CHECK(reading.left_out[0].process == unknown_process);
    CHECK(reading.left_out[0].parameter == unknown_parameter);
    REQUIRE(reading.document);
    CHECK(starbench::test::same_state(starbench::test::snapshot(*reading.document), current));
    const auto& kept = reading.document->archive().snapshots;
    REQUIRE(kept.size() == 2);
    CHECK(kept[0].name == "First");
    CHECK(kept[1].name == "Last");
    CHECK(kept[1].loaded().document->layer_at(0).name() == "Renamed");
    CHECK(starbench::snapshot_position(*reading.document, kept[1]) == 1);

    // Saved again, the project no longer holds it, and there is nothing to report.
    starbench::save_project(*reading.document, reading.document->flattened_image(), path);
    const auto again = starbench::read_project(path);
    REQUIRE(again.document);
    CHECK_FALSE(again.incomplete());
    CHECK(again.document->archive().snapshots.size() == 2);
}

TEST_CASE("Projects without a variant of an unknown process keep a whole tree", "[project]") {
    const auto path = starbench::test::fresh_directory("variant_unknown") / "tree.xisf";
    // Root a, the main variant, with the children b (open) and c; d is a child of c.
    struct Branch {
        std::string id, parent;
    };
    const std::vector<Branch> branches{{"a", ""}, {"b", "a"}, {"c", "a"}, {"d", "c"}};
    const std::string unknown = GENERATE("a", "b", "c", "d");
    const auto mode =
        GENERATE(starbench::SnapshotLoading::immediate, starbench::SnapshotLoading::on_demand);
    CAPTURE(unknown, mode == starbench::SnapshotLoading::on_demand);
    Document document(test_image(13, 9, 3, 5));
    starbench::ProjectArchive archive;
    archive.active_variant = "b";
    for (const auto& [id, parent] : branches) {
        auto state = std::make_shared<Document>(test_image(13, 9, 3, 5));
        if (id == unknown) {
            const auto& curves = listed("curves");
            state->add_adjustment_layer(curves, curves.default_parameters(), "Curves", 1);
        }
        const auto picture = state->render();
        archive.snapshots.push_back({"Variant " + id,
                                     state,
                                     picture,
                                     std::nullopt,
                                     {},
                                     starbench::ProjectVariant{id, parent, "", "", id == "a"}});
    }
    document.set_archive(std::move(archive));
    starbench::save_project(document, document.flattened_image(), path);
    edit_header(path, R"(process="curves")", R"(process="future_curves")");

    auto reading = starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode);
    if (unknown == "b") {
        // The open variant is the state of the current layers.
        CHECK(reading.problem == ProjectProblem::unknown_process);
        CHECK(reading.process == "future_curves");
        CHECK_FALSE(reading.document);
        return;
    }
    CHECK(reading.problem == ProjectProblem::none);
    REQUIRE(reading.left_out.size() == 1);
    CHECK(reading.left_out[0].name == "Variant " + unknown);
    CHECK(reading.left_out[0].variant);
    REQUIRE(reading.document);
    const auto tree = [](const Document& opened) {
        std::string text;
        for (const auto& saved : opened.archive().snapshots) {
            text += saved.variant->id + "<" + saved.variant->parent +
                    (saved.variant->primary ? "! " : " ");
        }
        return text;
    };
    const std::string expected = unknown == "a"   ? "b<! c<b d<c "
                                 : unknown == "c" ? "a<! b<a d<a "
                                                  : "a<! b<a c<a ";
    CHECK(tree(*reading.document) == expected);
    // The writer and the reader check the tree.
    starbench::save_project(*reading.document, reading.document->flattened_image(), path);
    const auto again = starbench::read_project(path);
    REQUIRE(again.document);
    CHECK_FALSE(again.incomplete());
    CHECK(tree(*again.document) == expected);
    CHECK(again.document->archive().active_variant == "b");
}

TEST_CASE("Projects say whether their format is newer than this build's", "[project]") {
    const auto path = starbench::test::fresh_directory("project_newer_minor") / "work.xisf";
    Document document(test_image(13, 9, 3, 5));
    starbench::save_project(document, document.flattened_image(), path);
    const auto own = std::string(starbench::project_format_version);
    const auto [format, newer] = GENERATE_COPY(
        table<std::string, bool>({{"1.0", false}, {own, false}, {"1.10", true}, {"2.0", true}}));
    CAPTURE(format);
    edit_header(path, R"(format="1.1")", "format=\"" + format + "\"");
    const auto reading = starbench::read_project(path);
    CHECK(reading.problem == ProjectProblem::none);
    REQUIRE(reading.document);
    CHECK(reading.format_version == format);
    CHECK(reading.written_in_newer_format == newer);
    CHECK(reading.incomplete() == newer);
}

TEST_CASE("Projects as version 0.2.1 wrote them open unchanged", "[project]") {
    // The headers and blocks of files that version 0.2.1 wrote, with most of the parameters left
    // out: formats 1.1 and 1.2, each with steps, a workflow, a mask, an adjustment layer and a
    // snapshot, which is a variant in 1.2. They stand for the files in the field: this text must
    // not be brought in step with a changed writer.
    const bool variants = GENERATE(false, true);
    const auto mode =
        GENERATE(starbench::SnapshotLoading::immediate, starbench::SnapshotLoading::on_demand);
    CAPTURE(variants, mode == starbench::SnapshotLoading::on_demand);
    const std::string steps =
        R"(<sb:Step kind="0" text="Histogram Stretch on &apos;Image&apos;" program="0.2.1" )"
        R"(comment="A note" ms="1800000000000" layer="1" hidden="" disabled-masks="" )"
        R"(process="midtone_stretch" label="Histogram Stretch on &apos;Image&apos;" model="0">)"
        R"(<sb:Value id="midtone" type="real" value="0.25"/>)"
        R"(<sb:Value id="channels_apart" type="bool" value="false"/></sb:Step>)"
        R"(<sb:Step kind="9" text="Add a mask to the layer &apos;Image&apos;" program="0.2.1" )"
        R"(ms="1800000000000" layer="1" mask="true"/><sb:Step kind="2" )"
        R"xml(text="Add the adjustment layer &apos;Curves&apos; (Curves)" program="0.2.1" )xml"
        R"(ms="1800000000000" layer="2"/>)";
    const std::string workflow = R"(<sb:Workflow json="{&quot;steps&quot;:[]}"/>)";
    const auto layers = [](const std::string& opacity) {
        return R"(<sb:Layer kind="pixel" id="1" name="Image" visible="true" opacity="1" )"
               R"(mask-enabled="true" blend="normal"><sb:Mask geometry="1:1:1" )"
               R"(sampleFormat="Float32" location="attachment:12288:4" )"
               R"(compression="zstd+sh:4:4" subblocks="4,4"/><sb:Pixels geometry="1:1:1" )"
               R"(sampleFormat="Float32" location="attachment:16384:4" )"
               R"(compression="zstd+sh:4:4" subblocks="4,4"/></sb:Layer>)"
               R"(<sb:Layer kind="adjustment" id="2" name="Curves" visible="true" opacity=")" +
               opacity +
               R"(" blend="normal" process="curves"><sb:Parameter id="points" value="0,0; 1,1"/>)"
               R"(<sb:Parameter id="interpolation" value="akima"/></sb:Layer>)";
    };
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0" )"
        R"(xmlns="http://www.pixinsight.com/xisf" )"
        R"(xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" )"
        R"(xsi:schemaLocation="http://www.pixinsight.com/xisf )"
        R"(http://pixinsight.com/xisf/xisf-1.0.xsd" xmlns:sb="urn:x-starbench:project">)"
        R"(<Image id="composite" geometry="1:1:1" sampleFormat="Float32" bounds="0:1" )"
        R"(colorSpace="Gray" location="attachment:8192:4"></Image>)" +
        std::string(variants ? R"(<sb:Project format="1.2" reader="1.2" program="0.2.1" )"
                               R"(active="2" next-layer="3" active-variant="a" )"
                             : R"(<sb:Project format="1.1" reader="1.1" program="0.2.1" )"
                               R"(active="2" next-layer="3" )") +
        R"(composite-hash="xxh64:b1963ace30a08b7f"><sb:View stretch="on"/>)" + steps +
        R"(<sb:Step kind="7" text="Set the opacity of the layer &apos;Curves&apos; to 0.5" )"
        R"(program="0.2.1" ms="1800000000000" layer="2"/>)" +
        workflow + layers("0.5") +
        R"(<sb:Snapshot name="Before" ms="1800000000000" active="2" next-layer="3" )"
        R"(active-mask="false")" +
        (variants ? R"( variant="a" parent="" comment="Root" thumbnail="AQID" primary="true")"
                  : "") +
        R"(><sb:Composite geometry="1:1:1" sampleFormat="Float32" )"
        R"(location="attachment:20480:4" compression="zstd+sh:4:4" subblocks="4,4">)"
        R"(</sb:Composite>)" +
        steps + workflow + layers("1") +
        R"(</sb:Snapshot></sb:Project><Metadata>)"
        R"(<Property id="XISF:CreationTime" type="TimePoint" value="2026-12-22T17:38:34Z"/>)"
        R"(<Property id="XISF:CreatorApplication" type="String">Starbench 0.2.1</Property>)"
        R"(</Metadata></xisf>)";
    const auto composite = std::bit_cast<float>(std::uint32_t{0x3E66ABE3});
    const auto weight = std::bit_cast<float>(std::uint32_t{0x3EBC2122});
    const auto pixel = std::bit_cast<float>(std::uint32_t{0x3F1CF1E1});
    std::string file(20484, '\0');
    const std::uint32_t length = 8176;
    REQUIRE(xml.size() <= length);
    file.replace(0, 8, "XISF0100");
    std::memcpy(file.data() + 8, &length, sizeof(length));
    file.replace(16, xml.size(), xml);
    for (const auto& [position, sample] : {std::pair(8192, composite), std::pair(12288, weight),
                                           std::pair(16384, pixel), std::pair(20480, composite)}) {
        std::memcpy(file.data() + position, &sample, sizeof(sample));
    }
    const auto path = starbench::test::fresh_directory("project_in_the_field") / "work.xisf";
    starbench::test::write_file(path, file);

    const auto reading =
        starbench::read_project(path, starbench::HistoryStorage::shared(), {}, mode);
    CHECK(reading.problem == ProjectProblem::none);
    CHECK_FALSE(reading.incomplete());
    CHECK_FALSE(reading.composite_changed);
    CHECK(reading.view == starbench::ProjectViewSettings{{"stretch", "on"}});
    REQUIRE(reading.document);
    const auto check_layers = [&](const Document& document, double opacity) {
        REQUIRE(document.layer_count() == 2);
        CHECK(document.layer_at(0).pixels()->samples()[0] == pixel);
        CHECK(document.layer_at(0).mask()->samples()[0] == weight);
        CHECK(document.layer_at(1).process() == &listed("curves"));
        CHECK(document.layer_at(1).opacity() == opacity);
        CHECK(document.active_layer() == LayerId{2});
        CHECK(document.next_layer_id() == 3);
        CHECK(document.archive().workflow == R"({"steps":[]})");
    };
    check_layers(*reading.document, 0.5);
    const auto& archive = reading.document->archive();
    REQUIRE(archive.steps.size() == 4);
    CHECK(archive.steps[0].comment == "A note");
    CHECK(archive.steps[0].process->process == "midtone_stretch");
    CHECK(archive.steps[3].kind == starbench::StepKind::set_opacity);
    CHECK(archive.active_variant == (variants ? "a" : ""));
    REQUIRE(archive.snapshots.size() == 1);
    CHECK(starbench::snapshot_position(*reading.document, archive.snapshots[0]) == 3);
    const auto saved = archive.snapshots[0].loaded();
    CHECK(saved.name == "Before");
    CHECK(saved.composite->samples()[0] == composite);
    CHECK(saved.variant ==
          (variants ? std::optional(starbench::ProjectVariant{"a", "", "Root", "AQID", true})
                    : std::nullopt));
    check_layers(*saved.document, 1.0);
}
