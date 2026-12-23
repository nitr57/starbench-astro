// SPDX-License-Identifier: GPL-3.0-or-later

// The process icons of the workspace as a model (process_icons.h): creating, renaming, moving,
// duplicating, deleting, selecting, the reading order, arranging, and keeping them in a store
// file between runs. Store files are in the test output directory, never in the user's data
// location.

#include "app_test_support.h"
#include "process_icons.h"
#include "test_support.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QDir>
#include <QFile>
#include <QSignalSpy>

#include <filesystem>

using starbench::app::ProcessIcon;
using starbench::app::ProcessIcons;
using starbench::app::test::process;

namespace {

QString path_text(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

ProcessIcon icon_of(const char* identifier, QString name = {},
                    std::optional<QPoint> position = std::nullopt) {
    ProcessIcon icon = ProcessIcon::with_defaults(process(identifier));
    if (!name.isEmpty()) {
        icon.name = std::move(name);
    }
    icon.position = position;
    return icon;
}

QByteArray contents_of(const QString& path) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

void write_text(const QString& path, const QByteArray& text) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(text) == text.size());
}

} // namespace

TEST_CASE("process icons: create, rename, move, duplicate, delete", "[app][process_icons]") {
    ProcessIcons icons;
    icons.set_area(QSize(800, 600));
    QSignalSpy changed(&icons, &ProcessIcons::changed);

    const ProcessIcons::Id first = icons.add(icon_of("midtone_stretch"));
    const ProcessIcons::Id second = icons.add(icon_of("crop", QStringLiteral("Edges")));
    CHECK(changed.size() == 2);
    REQUIRE(icons.size() == 2);
    CHECK(first != second);
    CHECK(icons.find(first)->icon.name == QStringLiteral("Histogram Stretch"));
    // New icons go to free places at the bottom left, side by side.
    const QPoint a = *icons.find(first)->icon.position;
    const QPoint b = *icons.find(second)->icon.position;
    CHECK(a.x() == ProcessIcons::gap);
    CHECK(a.y() == 600 - ProcessIcons::icon_size.height() - ProcessIcons::gap);
    CHECK(b.y() == a.y());
    CHECK(b.x() == a.x() + ProcessIcons::icon_size.width() + ProcessIcons::gap);

    CHECK(icons.rename(first, QStringLiteral("  Gentle\nstretch ")));
    CHECK(icons.find(first)->icon.name == QStringLiteral("Gentle stretch"));
    CHECK_FALSE(icons.rename(first, QStringLiteral(" \t ")));
    CHECK(icons.find(first)->icon.name == QStringLiteral("Gentle stretch"));
    CHECK_FALSE(icons.rename(9999, QStringLiteral("x")));

    const std::vector<std::pair<ProcessIcons::Id, QPoint>> moves{{first, QPoint(300, 200)},
                                                                 {second, QPoint(5, 5000000)}};
    icons.move(moves);
    CHECK(*icons.find(first)->icon.position == QPoint(300, 200));
    // Kept within the limits of the file format, and shown inside the workspace.
    CHECK(icons.find(second)->icon.position->y() == starbench::app::process_icon_max_coordinate);
    CHECK(icons.shown_position(*icons.find(second)).y() == 600 - ProcessIcons::icon_size.height());

    const std::vector<ProcessIcons::Id> originals{first};
    const auto copies = icons.duplicate(originals);
    REQUIRE(copies.size() == 1);
    const ProcessIcons::Entry* copy = icons.find(copies.front());
    CHECK(copy->icon.name == QStringLiteral("Gentle stretch (copy)"));
    CHECK(copy->icon.parameters == icons.find(first)->icon.parameters);
    CHECK(*copy->icon.position == QPoint(316, 216));

    {
        starbench::ParameterSet parameters = process("midtone_stretch").default_parameters();
        parameters.set("midtone", 0.2);
        icons.set_parameters(first, parameters);
        CHECK(icons.find(first)->icon.parameters.real("midtone") == 0.2);
        // A set of another process is not taken.
        icons.set_parameters(first, process("crop").default_parameters());
        CHECK(icons.find(first)->icon.parameters.real("midtone") == 0.2);
    }

    const std::vector<ProcessIcons::Id> selected{first, copies.front()};
    icons.set_selection(selected);
    CHECK(icons.selection() == selected);
    const std::vector<ProcessIcons::Id> gone{first, 12345};
    QSignalSpy selection_changed(&icons, &ProcessIcons::selection_changed);
    icons.remove(gone);
    CHECK(icons.size() == 2);
    CHECK(icons.find(first) == nullptr);
    CHECK(icons.selection() == std::vector<ProcessIcons::Id>{copies.front()});
    CHECK(selection_changed.size() == 1);
    // Identifiers are not given again.
    CHECK(icons.add(icon_of("crop")) > copies.front());
}

TEST_CASE("process icons: reading order, arranging, shown positions", "[app][process_icons]") {
    ProcessIcons icons;
    icons.set_area(QSize(500, 400));
    // Two rows; within a row the tops differ by less than half an icon.
    const auto c = icons.add(icon_of("crop", {}, QPoint(300, 105)));
    const auto a = icons.add(icon_of("crop", {}, QPoint(10, 100)));
    const auto d = icons.add(icon_of("crop", {}, QPoint(5, 250)));
    const auto b = icons.add(icon_of("crop", {}, QPoint(150, 90)));
    const std::vector<ProcessIcons::Id> all{c, a, d, b};
    CHECK(icons.in_reading_order(all) == std::vector<ProcessIcons::Id>{a, b, c, d});

    icons.arrange();
    // Three per row at this width: the bottom row is full (b, c, d), a is above it at the left.
    const int step_x = ProcessIcons::icon_size.width() + ProcessIcons::gap;
    const int step_y = ProcessIcons::icon_size.height() + ProcessIcons::gap;
    CHECK(*icons.find(a)->icon.position == QPoint(ProcessIcons::gap, 400 - 2 * step_y));
    CHECK(*icons.find(b)->icon.position == QPoint(ProcessIcons::gap, 400 - step_y));
    CHECK(*icons.find(c)->icon.position == QPoint(ProcessIcons::gap + step_x, 400 - step_y));
    CHECK(*icons.find(d)->icon.position == QPoint(ProcessIcons::gap + 2 * step_x, 400 - step_y));
    CHECK(icons.in_reading_order(all) == std::vector<ProcessIcons::Id>{a, b, c, d});
    for (const auto& entry : icons.entries()) {
        CHECK(QRect(QPoint(0, 0), icons.area()).contains(icons.shown_rect(entry)));
    }

    // A smaller workspace shows every icon inside it; a larger one gives back the places.
    icons.move(std::vector<std::pair<ProcessIcons::Id, QPoint>>{{d, QPoint(450, 380)}});
    icons.set_area(QSize(200, 150));
    for (const auto& entry : icons.entries()) {
        CHECK(QRect(0, 0, 200, 150).contains(icons.shown_rect(entry)));
    }
    icons.set_area(QSize(1000, 1000));
    CHECK(icons.shown_position(*icons.find(d)) == QPoint(450, 380));
}

TEST_CASE("process icons: new places and Arrange avoid the windows", "[app][process_icons]") {
    ProcessIcons icons;
    icons.set_area(QSize(880, 400));
    // A window over the left half and one over the top right.
    icons.set_covered(
        [] { return std::vector<QRect>{QRect(0, 0, 400, 400), QRect(400, 0, 480, 200)}; });
    const auto a = icons.add(icon_of("crop"));
    const auto b = icons.add(icon_of("crop"));
    const int step_x = ProcessIcons::icon_size.width() + ProcessIcons::gap;
    const int step_y = ProcessIcons::icon_size.height() + ProcessIcons::gap;
    // The first places right of the left window, in the bottom row, from the left.
    CHECK(*icons.find(a)->icon.position == QPoint(ProcessIcons::gap + 3 * step_x, 400 - step_y));
    CHECK(*icons.find(b)->icon.position == QPoint(ProcessIcons::gap + 4 * step_x, 400 - step_y));

    // Arrange keeps them in places no window covers, in reading order.
    std::vector<ProcessIcons::Id> ids{a, b};
    for (int i = 0; i < 6; ++i) {
        ids.push_back(icons.add(icon_of("crop", {}, QPoint(10 * i, 10))));
    }
    icons.arrange();
    const std::vector<QRect> windows{QRect(0, 0, 400, 400), QRect(400, 0, 480, 200)};
    for (const auto& entry : icons.entries()) {
        for (const QRect& window : windows) {
            CHECK_FALSE(window.intersects(icons.shown_rect(entry)));
        }
    }
    // Eight icons, two uncovered places per row: four rows from the bottom.
    const auto ordered = icons.in_reading_order(ids);
    CHECK(icons.shown_position(*icons.find(ordered.front())).y() == 400 - 4 * step_y);
    CHECK(icons.shown_position(*icons.find(ordered.back())) ==
          QPoint(ProcessIcons::gap + 4 * step_x, 400 - step_y));

    // Without enough uncovered places, the whole grid is used.
    icons.set_covered([] { return std::vector<QRect>{QRect(0, 0, 880, 400)}; });
    icons.arrange();
    // Five places per row: three in the row above the bottom one, from the left.
    CHECK(icons.shown_position(*icons.find(ordered.front())) ==
          QPoint(ProcessIcons::gap, 400 - 2 * step_y));
}

TEST_CASE("process icons: kept in a store file and restored", "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_store");
    const QString store = path_text(directory / "icons" / "process-icons.sbicons");
    starbench::ParameterSet parameters = process("arcsinh_stretch").default_parameters();
    parameters.set("strength", 42.0);
    {
        ProcessIcons icons;
        const auto reading = icons.set_store_file(store);
        CHECK(reading.error.isEmpty());
        CHECK(reading.problems.isEmpty());
        CHECK(icons.size() == 0);
        const auto id = icons.add(ProcessIcon{&process("arcsinh_stretch"), parameters,
                                              QStringLiteral("Strong"), QPoint(40, 50)});
        icons.add(icon_of("crop", QStringLiteral("Edges"), QPoint(200, 50)));
        icons.rename(id, QStringLiteral("Very strong"));
        // Written soon after the changes, or when the icons go.
        REQUIRE(starbench::app::test::wait_until([&] { return QFile::exists(store); }));
    }
    ProcessIcons restored;
    const auto reading = restored.set_store_file(store);
    CHECK(reading.error.isEmpty());
    CHECK(reading.problems.isEmpty());
    REQUIRE(restored.size() == 2);
    const ProcessIcon& first = restored.entries().front().icon;
    CHECK(first.name == QStringLiteral("Very strong"));
    CHECK(first.parameters == parameters);
    CHECK(*first.position == QPoint(40, 50));
    CHECK(restored.entries().back().icon.name == QStringLiteral("Edges"));

    // Deleting is kept too.
    const std::vector<ProcessIcons::Id> one{restored.entries().back().id};
    restored.remove(one);
    restored.write_store();
    ProcessIcons again;
    (void)again.set_store_file(store);
    CHECK(again.size() == 1);
}

TEST_CASE("process icons: a store file with icons this version cannot read is kept aside",
          "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_unread");
    const QString store = path_text(directory / "process-icons.sbicons");
    {
        ProcessIcons icons;
        (void)icons.set_store_file(store);
        icons.add(icon_of("crop", QStringLiteral("Edges")));
        icons.add(icon_of("crop", QStringLiteral("Future")));
    }
    // An icon of a process this version does not have.
    QFile file(store);
    REQUIRE(file.open(QIODevice::ReadOnly));
    QByteArray text = file.readAll();
    file.close();
    const qsizetype at = text.lastIndexOf("\"crop\"");
    text.replace(at, 6, "\"star_reduction\"");
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(text);
    file.close();

    ProcessIcons icons;
    const auto reading = icons.set_store_file(store);
    CHECK(icons.size() == 1);
    REQUIRE(reading.problems.size() == 2);
    CHECK(reading.problems.front().contains(QStringLiteral("star_reduction")));
    CHECK(reading.problems.back().contains(QStringLiteral("is kept as")));
    const QStringList kept =
        QDir(path_text(directory)).entryList({QStringLiteral("process-icons-unread-*.sbicons")});
    REQUIRE(kept.size() == 1);
    QFile copy(QDir(path_text(directory)).filePath(kept.front()));
    REQUIRE(copy.open(QIODevice::ReadOnly));
    CHECK(copy.readAll() == text);
}

TEST_CASE("process icons: a store file that was not read whole is not overwritten without a copy",
          "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_no_copy");
    // The name leaves room for the temporary file of a save, but not for that of a copy.
    const QString store = path_text(directory) + QLatin1Char('/') + QString(230, QLatin1Char('n')) +
                          QStringLiteral(".sbicons");
    {
        ProcessIcons icons;
        icons.add(icon_of("crop", QStringLiteral("Edges")));
        icons.add(icon_of("invert", QStringLiteral("Future")));
        REQUIRE(icons.save(store).isEmpty());
    }
    QByteArray text = contents_of(store);
    text.replace("\"invert\"", "\"star_reduction\"");
    write_text(store, text);

    {
        ProcessIcons icons;
        QSignalSpy failed(&icons, &ProcessIcons::store_failed);
        const auto reading = icons.set_store_file(store);
        CHECK(icons.size() == 1);
        CHECK(reading.problems.size() == 2);
        CHECK(reading.problems.join(QLatin1Char(' ')).contains(QStringLiteral("no copy")));
        icons.add(icon_of("crop", QStringLiteral("New")));
        icons.write_store();
        CHECK(contents_of(store) == text);
        REQUIRE(failed.size() == 1);
        CHECK(failed.front().front().toString().contains(QStringLiteral("no copy")));
    }
    CHECK(contents_of(store) == text);
    CHECK(QDir(path_text(directory)).entryList(QDir::Files).size() == 1);
}

TEST_CASE("process icons: a store file of a newer format version is kept aside",
          "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_newer");
    const QString store = path_text(directory / "process-icons.sbicons");
    {
        ProcessIcons icons;
        icons.add(icon_of("crop", QStringLiteral("Edges")));
        REQUIRE(icons.save(store).isEmpty());
    }
    QByteArray text = contents_of(store);
    text.replace("\"format_version\": \"1.6\"", "\"format_version\": \"1.99\"");
    REQUIRE(text.contains("1.99"));
    write_text(store, text);

    ProcessIcons icons;
    const auto reading = icons.set_store_file(store);
    CHECK(icons.size() == 1);
    REQUIRE(reading.problems.size() == 1);
    CHECK(reading.problems.front().contains(QStringLiteral("1.99")));
    // A start without a change leaves no copy.
    icons.write_store();
    CHECK(QDir(path_text(directory)).entryList(QDir::Files).size() == 1);
    icons.add(icon_of("crop", QStringLiteral("New")));
    icons.write_store();
    CHECK_FALSE(contents_of(store).contains("1.99"));
    const QStringList kept =
        QDir(path_text(directory)).entryList({QStringLiteral("process-icons-unread-*.sbicons")});
    REQUIRE(kept.size() == 1);
    CHECK(contents_of(QDir(path_text(directory)).filePath(kept.front())) == text);
}

TEST_CASE("process icons: keeping switched on over an existing store file keeps a copy of it",
          "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_kept_on");
    const QString store = path_text(directory / "process-icons.sbicons");
    {
        ProcessIcons icons;
        icons.add(icon_of("crop", QStringLiteral("Of an earlier run")));
        REQUIRE(icons.save(store).isEmpty());
    }
    const QByteArray before = contents_of(store);
    const auto copies = [&] {
        return QDir(path_text(directory))
            .entryList({QStringLiteral("process-icons-unread-*.sbicons")});
    };

    ProcessIcons icons;
    QSignalSpy kept(&icons, &ProcessIcons::store_kept_aside);
    // An empty workspace replaces nothing.
    icons.keep_in_store_file(store);
    icons.write_store();
    CHECK(contents_of(store) == before);
    CHECK(copies().isEmpty());
    // The first icon does.
    icons.add(icon_of("invert", QStringLiteral("New")));
    icons.write_store();
    CHECK(contents_of(store).contains("New"));
    REQUIRE(copies().size() == 1);
    const QString copy = QDir(path_text(directory)).filePath(copies().front());
    CHECK(contents_of(copy) == before);
    REQUIRE(kept.size() == 1);
    CHECK(kept.front().front().toString() == copy);
    // Neither later changes nor switching off and on again with the same icons copy again.
    icons.rename(icons.entries().front().id, QStringLiteral("Newer"));
    icons.write_store();
    icons.keep_in_store_file(QString());
    icons.keep_in_store_file(store);
    icons.write_store();
    CHECK(contents_of(store).contains("Newer"));
    CHECK(copies().size() == 1);
    // Switched on with icons that differ, the file is copied under a name of its own.
    const QByteArray second = contents_of(store);
    icons.keep_in_store_file(QString());
    icons.rename(icons.entries().front().id, QStringLiteral("Newest"));
    icons.keep_in_store_file(store);
    icons.write_store();
    REQUIRE(copies().size() == 2);
    CHECK(contents_of(copy) == before);
    CHECK(kept.size() == 2);
    CHECK(contents_of(kept.back().front().toString()) == second);
}

TEST_CASE("process icons: saving and loading files", "[app][process_icons]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_icon_files");
    ProcessIcons icons;
    const auto a = icons.add(icon_of("crop", QStringLiteral("A")));
    icons.add(icon_of("auto_stretch", QStringLiteral("B")));
    const std::vector<ProcessIcons::Id> only_a{a};
    const QString path = path_text(directory / "shared.sbicons");
    CHECK(icons.save(path, only_a).isEmpty());
    CHECK(icons.save(path_text(directory / "all.sbicons")).isEmpty());

    ProcessIcons other;
    auto reading = other.load(path);
    CHECK(reading.error.isEmpty());
    REQUIRE(other.size() == 1);
    CHECK(other.entries().front().icon.name == QStringLiteral("A"));
    CHECK(other.selection().size() == 1);
    reading = other.load(path_text(directory / "all.sbicons"));
    CHECK(other.size() == 3);
    CHECK(other.selection().size() == 2);

    reading = other.load(path_text(directory / "missing.sbicons"));
    CHECK(reading.error.contains(QStringLiteral("cannot be read")));
    CHECK(other.size() == 3);

    // A folder that cannot be made.
    starbench::test::write_file(directory / "plain-file", "x");
    CHECK_FALSE(icons.save(path_text(directory / "plain-file" / "icons.sbicons")).isEmpty());
}
