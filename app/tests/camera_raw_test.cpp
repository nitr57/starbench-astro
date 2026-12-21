// SPDX-License-Identifier: GPL-3.0-or-later

// The raw files of cameras in the graphical program: the dialogs and the File Browser offer
// them, opening one shows the mosaic of the sensor, and saving it proposes a FITS file beside it.

#include "app_test_support.h"
#include "file_browser_files.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "preprocessing_frames.h"
#include "raw_test_support.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QFileInfo>
#include <QStringList>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

using starbench::FileFormat;
using starbench::app::MainWindow;
using starbench::app::test::FileRequests;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

TEST_CASE("camera raw files are among the image files the program offers", "[app][camera_raw]") {
    const bool readable = starbench::format_readable(FileFormat::raw);
    CHECK(starbench::app::image_files_filter().contains(QStringLiteral("*.fits *.fit")));
    CHECK(starbench::app::image_files_filter().contains(QStringLiteral("*.cr2")) == readable);
    CHECK(starbench::app::image_and_text_files_filter().contains(QStringLiteral("*.nef")) ==
          readable);

    const auto kinds = starbench::app::browser::image_kinds();
    const auto raw = std::find_if(kinds.begin(), kinds.end(), [](const auto& kind) {
        return kind.name == QStringLiteral("Camera raw files");
    });
    REQUIRE((raw != kinds.end()) == readable);
    if (readable) {
        // Cameras write their extensions in capitals.
        CHECK(raw->takes(QStringLiteral("IMG_0001.CR2")));
        CHECK(raw->images_only());
        CHECK(kinds.front().takes(QStringLiteral("DSC_0001.NEF")));
    }

    // No format to save in is a raw format, and Save As proposes a FITS file beside the raw file.
    const auto formats = starbench::app::save_formats();
    CHECK(std::none_of(formats.begin(), formats.end(),
                       [](const auto& format) { return format.format == FileFormat::raw; }));
    const auto proposal = starbench::app::propose_save_file(
        QStringLiteral("/data/IMG_0001.CR2"), QStringLiteral("IMG_0001"), formats, false);
    CHECK(proposal.file_path == QStringLiteral("/data/IMG_0001.fits"));
}

TEST_CASE("a camera raw file opens as the mosaic of the sensor", "[app][camera_raw]") {
    if (!starbench::format_readable(FileFormat::raw)) {
        SKIP("built without camera raw support");
    }
    const auto directory = starbench::test::fresh_directory("app_camera_raw");
    const auto path = directory / "IMG_0001.DNG";
    const starbench::test::RawFile raw;
    starbench::test::write_raw(path, raw);
    const std::string before = starbench::test::read_file(path);
    const QString file = QString::fromStdString(path.string());
    CHECK(starbench::app::preprocessing::image_files({QString::fromStdString(directory.string())})
              .size() == 1);

    QThreadPool pool;
    TestSettings settings(QStringLiteral("app_camera_raw"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    window.open_files({file});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.image_windows().size() == 1);
    auto& session = window.image_windows().front()->session();
    CHECK(session.name() == QStringLiteral("IMG_0001"));
    const starbench::Image& image = *session.image();
    CHECK(image.width() == raw.right - raw.left);
    CHECK(image.height() == raw.bottom - raw.top);
    CHECK(image.channels() == 1);
    const auto& keywords = session.document().metadata().keywords;
    CHECK(std::any_of(keywords.begin(), keywords.end(), [](const auto& keyword) {
        return keyword.name == "BAYERPAT" &&
               keyword.value == starbench::HeaderValue(std::string("RGGB"));
    }));

    // Save asks for a file: the raw file is never written.
    FileRequests requests;
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save != nullptr);
    save->trigger();
    REQUIRE(wait_until([&] { return !requests.requests.empty(); }));
    CHECK(requests.requests.front().start.endsWith(QStringLiteral("IMG_0001.fits")));
    CHECK(starbench::test::read_file(path) == before);
}

TEST_CASE("every exposure of a camera raw file opens in a window of its own", "[app][camera_raw]") {
    if (!starbench::format_readable(FileFormat::raw)) {
        SKIP("built without camera raw support");
    }
    const auto directory = starbench::test::fresh_directory("app_camera_raw_series");
    const auto path = directory / "SERIES.DNG";
    starbench::test::RawFile raw;
    raw.images = 3;
    starbench::test::write_raw(path, raw);

    QThreadPool pool;
    TestSettings settings(QStringLiteral("app_camera_raw_series"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    window.open_files({QString::fromStdString(path.string())});
    REQUIRE(wait_until(
        [&] { return window.files_opening() == 0 && window.image_windows().size() == 3; }));
    QStringList names;
    std::vector<float> first;
    for (const auto* opened : window.image_windows()) {
        names << opened->session().name();
        CHECK(opened->session().file_image_count() == 3);
        first.push_back(opened->session().image()->samples()[0]);
    }
    names.sort();
    CHECK(names == QStringList{QStringLiteral("SERIES (image 1)"),
                               QStringLiteral("SERIES (image 2)"),
                               QStringLiteral("SERIES (image 3)")});
    std::sort(first.begin(), first.end());
    CHECK(std::adjacent_find(first.begin(), first.end()) == first.end());
}
