// SPDX-License-Identifier: GPL-3.0-or-later

// The format-independent part of image file input and output: detection, file names, saving
// through a temporary file, errors.

#include "test_support.h"

#include "io/binary_file.h"
#include "io/format.h"

#include <starbench/frame_weight.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/project_file.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FileFormat;
using starbench::Image;
using starbench::ImageIoError;
using starbench::SampleFormat;
using starbench::SaveOptions;

namespace {

Image small_image(float value) {
    Image image(4, 3, 1);
    for (float& sample : image.samples()) {
        sample = value;
    }
    return image;
}

std::string error_message(const std::function<void()>& action) {
    try {
        action();
    } catch (const ImageIoError& error) {
        return error.what();
    }
    FAIL("no ImageIoError thrown");
    return {};
}

} // namespace

TEST_CASE("file formats are named by their extension", "[image_io]") {
    using starbench::format_from_extension;
    CHECK(format_from_extension("a.fits") == FileFormat::fits);
    CHECK(format_from_extension("a.FIT") == FileFormat::fits);
    CHECK(format_from_extension("dir.x/a.Fts") == FileFormat::fits);
    CHECK(format_from_extension("a.xisf") == FileFormat::xisf);
    CHECK(format_from_extension("a.tif") == FileFormat::tiff);
    CHECK(format_from_extension("a.TIFF") == FileFormat::tiff);
    CHECK_FALSE(format_from_extension("a.png").has_value());
    CHECK_FALSE(format_from_extension("fits").has_value());
    CHECK(starbench::format_available(FileFormat::fits));
    CHECK(starbench::format_name(FileFormat::xisf) == "XISF");
    CHECK(starbench::sample_format_name(SampleFormat::uint16) == "u16");
}

TEST_CASE("the format is detected from the content, not the name", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_detection");
    SaveOptions options;
    options.format = FileFormat::fits;
    starbench::save_image(small_image(0.5F), directory / "image.dat", options);
    CHECK(starbench::inspect_image(directory / "image.dat").format == FileFormat::fits);

    std::filesystem::copy_file(directory / "image.dat", directory / "misnamed.tif");
    const Image image = starbench::load_image(directory / "misnamed.tif");
    CHECK(image.at(0, 0) == 0.5F);
}

TEST_CASE("saving needs a known format and a savable image", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_save_errors");

    CHECK_THAT(
        error_message([&] { starbench::save_image(small_image(0.0F), directory / "x.png"); }),
        ContainsSubstring("cannot tell the file format"));
    CHECK_THAT(error_message([&] { starbench::save_image(Image{}, directory / "x.fits"); }),
               ContainsSubstring("empty image"));
    SaveOptions options;
    options.sample_format = SampleFormat::int16;
    CHECK_THAT(error_message([&] {
                   starbench::save_image(small_image(0.0F), directory / "x.fits", options);
               }),
               ContainsSubstring("cannot save samples as i16"));
    CHECK_THAT(error_message([&] {
                   starbench::save_image(small_image(0.0F), directory / "missing" / "x.fits");
               }),
               ContainsSubstring("x.fits"));
    CHECK(starbench::test::directory_entries(directory).empty());
}

TEST_CASE("load errors name the file and the problem", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_load_errors");
    const auto missing = directory / "missing.fits";
    const std::string message =
        error_message([&] { static_cast<void>(starbench::load_image(missing)); });
    CHECK_THAT(message, ContainsSubstring("missing.fits"));
    CHECK_THAT(message, ContainsSubstring("does not exist"));
    CHECK(message.find('\n') == std::string::npos);

    CHECK_THAT(error_message([&] { static_cast<void>(starbench::load_image(directory)); }),
               ContainsSubstring("directory"));
    CHECK_THROWS_AS(starbench::inspect_image(missing), ImageIoError);
}

TEST_CASE("saving replaces an existing file", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_replace");
    const auto path = directory / "image.fits";
    starbench::save_image(small_image(0.25F), path);
    starbench::save_image(small_image(0.75F), path);
    CHECK(starbench::load_image(path).at(0, 0) == 0.75F);
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"image.fits"});
}

TEST_CASE("a retained reader keeps the old contents across a save", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_retained");
    const auto path = directory / "image.fits";
    starbench::save_image(small_image(0.25F), path);
    const std::string before = starbench::test::read_file(path);
    {
        auto reader = starbench::detail::InputFile::retained(path);
        starbench::save_image(small_image(0.75F), path);
        CHECK(starbench::load_image(path).at(0, 0) == 0.75F);
        std::string contents(before.size(), '\0');
        reader.read_at(0, std::as_writable_bytes(std::span(contents)));
        CHECK(contents == before);
    }
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"image.fits"});
}

TEST_CASE("a failing save leaves the existing file intact", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_failed_save");
    const auto path = directory / "image.fits";
    starbench::save_image(small_image(0.25F), path);
    const std::string before = starbench::test::read_file(path);

    // A writer that fails half way through, after writing part of the temporary file.
    std::filesystem::path used_temporary;
    const auto failing_writer = [&](const std::filesystem::path& temporary) {
        used_temporary = temporary;
        std::ofstream file(temporary, std::ios::binary);
        file << "partial content";
        file.close();
        throw std::runtime_error("simulated failure");
    };
    const std::string message = error_message(
        [&] { starbench::detail::save_through_temporary_file(path, failing_writer); });
    CHECK_THAT(message, ContainsSubstring("image.fits: simulated failure"));
    CHECK(used_temporary.parent_path() == directory);
    CHECK(used_temporary != path);

    CHECK(starbench::test::read_file(path) == before);
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"image.fits"});
    CHECK(starbench::load_image(path).at(0, 0) == 0.25F);
}

TEST_CASE("a save that must not replace keeps a file that appears while it writes", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_no_replace");
    const auto path = directory / "image.fits";
    SaveOptions keep;
    keep.replace_existing = false;
    starbench::save_image(small_image(0.25F), path, keep);
    CHECK(starbench::load_image(path).at(0, 0) == 0.25F);
    CHECK_THAT(error_message([&] { starbench::save_image(small_image(0.75F), path, keep); }),
               ContainsSubstring("image.fits: the file exists"));
    CHECK(starbench::load_image(path).at(0, 0) == 0.25F);

    // Another writer takes the name between the start of the save and its end.
    const auto other = directory / "other.fits";
    const auto writer = [&](const std::filesystem::path& temporary) {
        std::ofstream(temporary, std::ios::binary) << "the save";
        std::ofstream(other, std::ios::binary) << "another writer";
    };
    CHECK_THAT(error_message(
                   [&] { starbench::detail::save_through_temporary_file(other, writer, false); }),
               ContainsSubstring("other.fits: the file exists"));
    CHECK(starbench::test::read_file(other) == "another writer");
    CHECK(starbench::test::directory_entries(directory) ==
          std::vector<std::string>{"image.fits", "other.fits"});
}

TEST_CASE("a new sidecar cannot replace an existing file", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("new_sidecar");
    const auto target = directory / "plan.json";
    starbench::write_new_file(target, "original");
    CHECK_THROWS_AS(starbench::write_new_file(target, "replacement"), starbench::ImageIoError);
    CHECK(starbench::test::read_file(target) == "original");
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"plan.json"});
}

TEST_CASE("a save that must not replace fails where the file system has no exclusive step",
          "[image_io]") {
    // Neither an exclusive rename nor a hard link: no check-then-rename, which another writer
    // could come between, but a failure that says why; the temporary file stays for the caller.
    const auto directory = starbench::test::fresh_directory("io_no_exclusive_step");
    const auto temporary = directory / "written.tmp";
    const auto target = directory / "image.fits";
    starbench::test::write_file(temporary, "the save");
    CHECK_THROWS_WITH(starbench::detail::rename_without_replacing(temporary, target, false),
                      ContainsSubstring("the file system offers no way to add the file"));
    CHECK_FALSE(std::filesystem::exists(target));
    CHECK(starbench::test::read_file(temporary) == "the save");
    // A file there already is said as such.
    starbench::test::write_file(target, "another writer");
    CHECK_THROWS_WITH(starbench::detail::rename_without_replacing(temporary, target, false),
                      ContainsSubstring("the file exists"));
    CHECK(starbench::test::read_file(target) == "another writer");
    // With the system's steps the name is taken.
    std::filesystem::remove(target);
    starbench::detail::rename_without_replacing(temporary, target);
    CHECK(starbench::test::read_file(target) == "the save");
    CHECK_FALSE(std::filesystem::exists(temporary));
}

TEST_CASE("file names with non-ASCII characters work", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_unicode");
    const auto subdirectory = directory / std::filesystem::path(u8"étoiles 星");
    std::filesystem::create_directories(subdirectory);
    const auto path = subdirectory / std::filesystem::path(u8"nébuleuse 星雲.fits");

    starbench::save_image(small_image(0.5F), path);
    CHECK(std::filesystem::exists(path));
    CHECK(starbench::inspect_image(path).width == 4);
    CHECK(starbench::load_image(path).at(3, 2) == 0.5F);
    starbench::save_image(small_image(0.125F), path);
    CHECK(starbench::load_image(path).at(3, 2) == 0.125F);
    CHECK(starbench::test::directory_entries(subdirectory).size() == 1);
}

TEST_CASE("formats that are not built in give a clear error", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_not_built_in");
    struct Case {
        FileFormat format;
        std::string extension;
        std::string signature;
        std::string message;
    };
    const std::vector<Case> cases{
        {FileFormat::xisf, ".xisf", std::string("XISF0100") + std::string(16, '\0'),
         "built without XISF support"},
        {FileFormat::tiff, ".tif", std::string("II*\0\x08\0\0\0", 8), "built without TIFF support"},
        {FileFormat::tiff, ".tiff", std::string("MM\0*\0\0\0\x08", 8),
         "built without TIFF support"},
    };
    for (const auto& c : cases) {
        CAPTURE(c.extension);
        if (starbench::format_available(c.format)) {
            continue; // covered by the tests of that format
        }
        const auto path = directory / ("file" + c.extension);
        starbench::test::write_file(path, c.signature);
        CHECK_THAT(error_message([&] { static_cast<void>(starbench::load_image(path)); }),
                   ContainsSubstring(c.message));
        CHECK_THAT(error_message([&] { static_cast<void>(starbench::inspect_image(path)); }),
                   ContainsSubstring(c.message));

        const auto target = directory / ("saved" + c.extension);
        CHECK_THAT(error_message([&] { starbench::save_image(small_image(0.0F), target); }),
                   ContainsSubstring(c.message));
        CHECK_FALSE(std::filesystem::exists(target));
    }
}

TEST_CASE("camera raw files are recognised, and never written, in every build", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("io_raw");
    CHECK(starbench::format_from_extension("IMG_0001.CR2") == FileFormat::raw);
    CHECK_FALSE(starbench::format_available(FileFormat::raw));
    CHECK_FALSE(starbench::format_writable(FileFormat::raw));
    CHECK_FALSE(starbench::format_keeps_header(FileFormat::raw));
    CHECK(starbench::format_keeps_header(FileFormat::fits));
    CHECK_FALSE(starbench::format_keeps_header(FileFormat::tiff));

    const auto target = directory / "saved.dng";
    const std::string message =
        error_message([&] { starbench::save_image(small_image(0.0F), target); });
    CHECK_THAT(message, ContainsSubstring("can only be read, not written"));
    CHECK_THAT(message, !ContainsSubstring(".cr2"));
    CHECK_FALSE(std::filesystem::exists(target));

    starbench::test::write_file(target, "original");
    starbench::Document document(small_image(0.0F));
    const auto image = document.flattened_image();
    for (auto format : {starbench::ExportFormat::png, starbench::ExportFormat::jpeg}) {
        starbench::ExportOptions options;
        options.format = format;
        CHECK(error_message([&] { starbench::export_image(image, target, options); }) == message);
    }
    CHECK(error_message([&] { starbench::save_project(document, image, target); }) == message);
    CHECK(starbench::test::read_file(target) == "original");

    if (!starbench::format_readable(FileFormat::raw)) {
        const auto path = directory / "frame.cr2";
        starbench::test::write_file(path, std::string("II*\0\x10\0\0\0CR\x02\0", 12));
        CHECK_THAT(error_message([&] { static_cast<void>(starbench::load_image(path)); }),
                   ContainsSubstring("built without camera raw support"));
    }
}

TEST_CASE("loading reports its progress, rising to 1", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("load_progress");
    // 36 MB of samples: several blocks for every reader.
    Image image(2000, 1500, 3);
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        image.samples()[i] = static_cast<float>(i % 1000) / 1000.0F;
    }
    for (const auto format : {FileFormat::fits, FileFormat::tiff, FileFormat::xisf}) {
        if (!starbench::format_available(format)) {
            continue;
        }
        CAPTURE(static_cast<int>(format));
        const auto path = directory / ("image" + std::to_string(static_cast<int>(format)));
        SaveOptions options;
        options.format = format;
        starbench::save_image(image, path, options);
        std::vector<double> values;
        starbench::ExecutionContext context;
        context.progress = [&](double fraction) { values.push_back(fraction); };
        const Image loaded = starbench::load_image(path, {}, context);
        CHECK(loaded.sample_count() == image.sample_count());
        REQUIRE(values.size() >= 2);
        CHECK(std::is_sorted(values.begin(), values.end()));
        CHECK(std::any_of(values.begin(), values.end(),
                          [](double value) { return value > 0.0 && value < 1.0; }));
        CHECK(values.back() == 1.0);
        CHECK(std::count(values.begin(), values.end(), 1.0) == 1);
    }
}

TEST_CASE("loading stops at the cancellation flag and says so as a cancellation", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("load_cancelled");
    const Image image(64, 48, 3);
    for (const auto format : {FileFormat::fits, FileFormat::tiff, FileFormat::xisf}) {
        if (!starbench::format_available(format)) {
            continue;
        }
        CAPTURE(static_cast<int>(format));
        const auto path = directory / std::to_string(static_cast<int>(format));
        SaveOptions options;
        options.format = format;
        starbench::save_image(image, path, options);
        const std::atomic<bool> cancel{true};
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        // Not as an unreadable file.
        CHECK_THROWS_AS(starbench::load_image(path, {}, context), starbench::ProcessCancelled);
    }
}

TEST_CASE("saving reports progress and only reaches completion at the destination", "[image_io]") {
    const auto directory = starbench::test::fresh_directory("save_progress");
    const Image image(1100, 1000, 1);
    for (const auto format : {FileFormat::fits, FileFormat::tiff, FileFormat::xisf}) {
        if (!starbench::format_available(format)) {
            continue;
        }
        const auto path = directory / std::to_string(static_cast<int>(format));
        SaveOptions options;
        options.format = format;
        options.replace_existing = false;
        std::vector<double> values;
        bool premature = false;
        starbench::ExecutionContext context;
        context.progress = [&](double fraction) {
            values.push_back(fraction);
            if (fraction >= 1.0 && !std::filesystem::exists(path)) {
                premature = true;
            }
        };
        starbench::save_image(image, path, options, context);
        REQUIRE(values.size() >= 3);
        CHECK(std::is_sorted(values.begin(), values.end()));
        CHECK(values.front() > 0.0);
        CHECK(values[values.size() - 2] < 1.0);
        CHECK(values.back() == 1.0);
        CHECK_FALSE(premature);

        values.clear();
        CHECK_THROWS_AS(starbench::save_image(image, path, options, context), ImageIoError);
        CHECK(std::all_of(values.begin(), values.end(), [](double value) { return value < 1.0; }));
    }
}

TEST_CASE("saving a picture with its digest gives the reading its share of the progress",
          "[image_io]") {
    const auto directory = starbench::test::fresh_directory("save_digest_progress");
    const auto path = directory / "picture.fits";
    // 8 MiB of samples.
    const Image image(2048, 1024, 1);
    std::vector<double> values;
    std::atomic<bool> cancel{false};
    double cancel_above = 2.0;
    std::size_t after_cancel = 0;
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        values.push_back(fraction);
        if (cancel) {
            ++after_cancel;
        }
        if (fraction > cancel_above) {
            cancel = true;
        }
    };
    SaveOptions options;
    options.digest = true;
    std::size_t before_publish = 0;
    options.before_publish = [&](const auto&, const auto&) { before_publish = values.size(); };

    SECTION("the digest is the file's, read before it is published") {
        const auto saved = starbench::save_image(image, path, options, context);
        REQUIRE(saved.digest.has_value());
        CHECK(saved.digest == starbench::preprocessing::frame_digest(path));
        CHECK(std::is_sorted(values.begin(), values.end()));
        CHECK(values.back() == 1.0);
        REQUIRE(before_publish >= 2);
        CHECK(values[before_publish - 1] >= 0.99);
        // Completion comes only once the file has its name.
        CHECK(std::all_of(values.begin(),
                          values.begin() + static_cast<std::ptrdiff_t>(before_publish),
                          [](double value) { return value < 1.0; }));
        // The digest reports the eight MiB even when the processor makes its share smaller.
        REQUIRE(before_publish >= 8);
        CHECK(values[before_publish - 8] < 0.65);
        for (auto i = before_publish - 7; i < before_publish; ++i) {
            CHECK(values[i] - values[i - 1] < 0.13);
        }
        options.digest = false;
        CHECK_FALSE(starbench::save_image(image, path, options).digest.has_value());
    }
    SECTION("a cancellation while the digest is read leaves no file") {
        cancel_above = 0.65;
        CHECK_THROWS_AS(starbench::save_image(image, path, options, context),
                        starbench::ProcessCancelled);
        CHECK(before_publish == 0);
        CHECK(after_cancel <= 1);
        CHECK(std::filesystem::is_empty(directory));
    }
}

TEST_CASE("the losses of a format are told as a list and as sentences", "[image_io]") {
    using starbench::FormatLoss;
    using starbench::LostPart;
    Image image(4, 3, 1);
    CHECK(starbench::format_losses(image, FileFormat::fits).empty());
    CHECK(starbench::format_losses(image, FileFormat::xisf).empty());
    CHECK(starbench::format_losses(image, FileFormat::tiff).empty());

    image.metadata().keywords = {{"FILTER", std::string("Ha"), "the filter"},
                                 {"MADE-UP-NAME", std::int64_t{1}, ""},
                                 {"BITPIX", std::int64_t{16}, ""}};
    const std::array<double, 1> weight{0.5};
    starbench::set_image_weights(image.metadata(), weight);
    image.metadata().display_function = starbench::DisplayFunction{};
    // The identity display function changes nothing that is seen, and the writers set BITPIX. One
    // weight stands in two keywords, SBWGT00 and SSWEIGHT.
    std::vector<FileFormat> headers{FileFormat::fits};
    std::vector<FileFormat> functions;
    if (starbench::format_available(FileFormat::xisf)) {
        headers.push_back(FileFormat::xisf);
        functions.push_back(FileFormat::xisf);
    }
    CHECK(starbench::format_losses(image, FileFormat::tiff) ==
          std::vector<FormatLoss>{{LostPart::keywords, 3, {}, headers},
                                  {LostPart::weights, 1, {}, headers}});
    CHECK(starbench::format_losses(image, FileFormat::fits) ==
          std::vector<FormatLoss>{{LostPart::invalid_names, 1, {"MADE-UP-NAME"}, {}}});
    image.metadata().display_function->channels[0].midtones = 0.1;
    const auto losses = starbench::format_losses(image, FileFormat::fits);
    REQUIRE(losses.size() == 2);
    CHECK(losses[0] == FormatLoss{LostPart::display_function, 1, {}, functions});

    // The names of many keywords are cut to the first three.
    const std::vector<FormatLoss> many{
        {LostPart::invalid_names, 5, {"FIRST-NAME", "OTHER-NAME", "THIRD-NAME", "A", "B"}, {}}};
    const auto notes = starbench::format_loss_notes(FileFormat::fits, many);
    REQUIRE(notes.size() == 1);
    CHECK_THAT(notes[0], ContainsSubstring("5 header keywords (FIRST-NAME, OTHER-NAME, THIRD-NAME "
                                           "and 2 more) are not written"));
}

TEST_CASE("a file tells what it holds beside its image", "[image_io]") {
    using starbench::LeftOut;
    using starbench::LeftOutKind;
    const auto directory = starbench::test::fresh_directory("image_io_left_out");
    // What Starbench writes holds nothing else, in any format, and may be replaced.
    Image image = starbench::test::varied_image(5, 4, 3);
    for (const char* name : {"image.fits", "image.xisf", "image.tif"}) {
        const auto path = directory / name;
        if (!starbench::format_available(*starbench::format_from_extension(path))) {
            continue;
        }
        starbench::save_image(image, path);
        const auto info = starbench::inspect_image(path);
        CHECK(info.image_count == 1);
        CHECK(info.left_out.empty());
        CHECK(starbench::inspect_image_header(path).left_out.empty());
        CHECK_NOTHROW(starbench::check_replaces_one_image(path));
    }
    // A path without a file, and a file that is no image.
    CHECK(starbench::held_beside_image(directory / "none.fits").empty());
    CHECK_NOTHROW(starbench::check_replaces_one_image(directory / "none.fits"));
    starbench::test::write_file(directory / "text.fits", "no image");
    CHECK(starbench::held_beside_image(directory / "text.fits").empty());
    CHECK_NOTHROW(starbench::check_replaces_one_image(directory / "text.fits"));

    const std::vector<LeftOut> parts{
        {LeftOutKind::tables, 2}, {LeftOutKind::layers, 1}, {LeftOutKind::properties, 1}};
    CHECK(starbench::left_out_list(parts) ==
          "2 tables, the layers of a Starbench project and 1 property");
}

TEST_CASE("a frame of a FITS file without ROWORDER names its colours by the default order",
          "[image_io]") {
    const auto directory = starbench::test::fresh_directory("image_io_default_order");
    Image image(4, 4, 1);
    image.metadata().keywords = {{"BAYERPAT", std::string("RGGB"), ""}};
    const auto path = directory / "frame.fits";
    starbench::save_image(image, path);
    // The writer's ROWORDER taken out, as in the files of programs that do not know it.
    std::string bytes = starbench::test::read_file(path);
    const auto record = bytes.find("ROWORDER");
    REQUIRE(record != std::string::npos);
    bytes.replace(record, 8, "MADE-UP ");
    starbench::test::write_file(path, bytes);

    const auto pattern = [&](starbench::RowOrder order) {
        starbench::LoadOptions options;
        options.default_row_order = order;
        const Image loaded = starbench::load_image_with_pattern(path, options);
        for (const auto& keyword : loaded.metadata().keywords) {
            if (keyword.name == "BAYERPAT") {
                return std::get<std::string>(keyword.value);
            }
        }
        return std::string();
    };
    CHECK(pattern(starbench::RowOrder::top_down) == "RGGB");
    CHECK(pattern(starbench::RowOrder::bottom_up) == "GBRG");
}
