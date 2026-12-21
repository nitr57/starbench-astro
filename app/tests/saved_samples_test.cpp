// SPDX-License-Identifier: GPL-3.0-or-later

// What Save As and Export say when integer samples limited samples outside 0 to 1: once, after
// the message of the step and in the console, in the program's language, never for floating
// point; and the words of saved_samples_message.

#include "app_test_support.h"
#include "image_session.h"
#include "log.h"
#include "saved_samples_text.h"
#include "test_support.h"

#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/sample_range.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QTranslator>

#include <algorithm>
#include <any>
#include <filesystem>
#include <memory>
#include <vector>

using starbench::Image;
using starbench::SampleRangeCount;
using starbench::SampleRangeFindings;
using starbench::app::ImageSession;
using starbench::app::LogLevel;
using starbench::app::saved_samples_message;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

/// A grey image with 2 samples above 1 (the highest 4) and 1 below 0 (-0.5).
Image outlying_image() {
    Image image(6, 4, 1);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    image.at(0, 0) = 4.0F;
    image.at(1, 0) = 1.5F;
    image.at(2, 0) = -0.5F;
    return image;
}

/// The result of the step a call starts on the session, once it has finished.
template <typename Start> StepResult finished(ImageSession& session, Start start) {
    QObject owner;
    std::vector<StepResult> results;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* /*by*/, const StepResult& result) { results.push_back(result); });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return !results.empty() && !session.busy(); }));
    REQUIRE(results.size() == 1);
    return results.front();
}

/// The warnings of the log since the given number of entries.
std::vector<QString> warnings_after(const starbench::app::Log& log, std::size_t from) {
    std::vector<QString> found;
    for (std::size_t i = from; i < log.entries().size(); ++i) {
        if (log.entries()[i].level == LogLevel::warning) {
            found.push_back(log.entries()[i].text);
        }
    }
    return found;
}

std::shared_ptr<const SampleRangeFindings> stored_findings(const StepResult& result) {
    const auto* range = std::any_cast<std::shared_ptr<const SampleRangeFindings>>(&result.findings);
    REQUIRE(range != nullptr);
    REQUIRE(*range != nullptr);
    return *range;
}

} // namespace

TEST_CASE("saved samples: the message names each part with its count", "[app][range]") {
    CHECK(saved_samples_message({}).isEmpty());
    CHECK(saved_samples_message({.above = 2, .highest = 4.0, .below = 1, .lowest = -0.5}) ==
          QStringLiteral("The file holds integer samples, which hold 0 to 1 only, so they were "
                         "limited: 2 sample(s) above 1 (the highest 4) became 1; 1 sample(s) "
                         "below 0 (the lowest -0.5) became 0. A floating-point format (32-bit "
                         "float) keeps such samples."));
    CHECK(saved_samples_message({.infinite = 3, .without_value = 1})
              .contains(QStringLiteral(": 3 infinite sample(s) became 1 or 0; 1 sample(s) "
                                       "without a value became 0.")));
    CHECK(saved_samples_message({.above = 2'700'000'000, .highest = 2.0})
              .contains(QStringLiteral(": 2700000000 sample(s) above 1")));

    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    const QString one = saved_samples_message({.above = 1,
                                               .highest = 3.0,
                                               .below = 1,
                                               .lowest = -0.5,
                                               .infinite = 1,
                                               .without_value = 1});
    const QString two = saved_samples_message({.above = 2,
                                               .highest = 3.0,
                                               .below = 2,
                                               .lowest = -0.5,
                                               .infinite = 2,
                                               .without_value = 2});
    QCoreApplication::removeTranslator(&german);
    CHECK(one == QStringLiteral(
                     "Die Datei hält ganzzahlige Werte, die nur 0 bis 1 fassen; sie wurden "
                     "begrenzt: 1 Wert über 1 (der höchste: 3) wurde zu 1; 1 Wert unter 0 (der "
                     "niedrigste: -0.5) wurde zu 0; 1 unendlicher Wert wurde zu 1 oder 0; 1 Wert "
                     "ohne Inhalt wurde zu 0. Ein Gleitkommaformat (32-Bit-Gleitkomma) behält "
                     "solche Werte."));
    CHECK(two.contains(QStringLiteral(
        "2 Werte über 1 (der höchste: 3) wurden zu 1; 2 Werte unter 0 (der niedrigste: -0.5) "
        "wurden zu 0; 2 unendliche Werte wurden zu 1 oder 0; 2 Werte ohne Inhalt wurden zu 0.")));
}

TEST_CASE("saved samples: Save As and Export say what integers limited, once", "[app][range]") {
    const auto directory = starbench::test::fresh_directory("app_saved_samples");
    SessionEnvironment environment;
    auto session = environment.session(outlying_image());
    const auto path = [&](const char* name) {
        return QString::fromStdString((directory / name).string());
    };

    SECTION("16-bit integers") {
        starbench::SaveOptions options;
        options.sample_format = starbench::SampleFormat::uint16;
        const std::size_t before = environment.log.entries().size();
        const StepResult result = finished(*session, [&](QObject* owner) {
            return session->save_as(owner, path("limited.tif"), options, std::nullopt);
        });
        REQUIRE(result.kind == StepResult::Kind::saved);
        const QString caution =
            saved_samples_message({.above = 2, .highest = 4.0, .below = 1, .lowest = -0.5});
        // After the message of the save, in both languages, and once as a warning in the console.
        CHECK(result.message.startsWith(QStringLiteral("Saved ")));
        CHECK(result.message.endsWith(QLatin1Char(' ') + caution));
        CHECK(result.message.count(caution) == 1);
        CHECK(result.english_message.endsWith(caution));
        CHECK(warnings_after(environment.log, before) == std::vector<QString>{caution});
        const auto findings = stored_findings(result);
        CHECK(findings->kind == SampleRangeFindings::Kind::stored);
        CHECK(findings->file == "limited.tif");
        CHECK(findings->sample_format == "u16");
        CHECK(findings->count.above == 2);
        CHECK(findings->count.below == 1);
        REQUIRE(findings->warnings.size() == 1);
        CHECK(findings->warnings.front().starts_with("limited.tif: written with integer samples"));
        // The file is written, limited.
        CHECK(starbench::load_image(directory / "limited.tif").at(0, 0) == 1.0F);
    }
    SECTION("German") {
        QTranslator german;
        REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
        QCoreApplication::installTranslator(&german);
        starbench::SaveOptions options;
        options.sample_format = starbench::SampleFormat::uint8;
        const StepResult result = finished(*session, [&](QObject* owner) {
            return session->save_as(owner, path("german.fits"), options, std::nullopt);
        });
        QCoreApplication::removeTranslator(&german);
        CHECK(result.message.contains(QStringLiteral("Die Datei hält ganzzahlige Werte")));
        CHECK(result.message.contains(QStringLiteral("2 Werte über 1 (der höchste: 4)")));
    }
    SECTION("floating point") {
        const std::size_t before = environment.log.entries().size();
        const StepResult result = finished(*session, [&](QObject* owner) {
            return session->save_as(owner, path("kept.xisf"), starbench::SaveOptions{},
                                    std::nullopt);
        });
        REQUIRE(result.kind == StepResult::Kind::saved);
        CHECK_FALSE(result.message.contains(QStringLiteral("integer samples")));
        CHECK_FALSE(result.findings.has_value());
        CHECK(warnings_after(environment.log, before).empty());
    }
    SECTION("export") {
        const std::size_t before = environment.log.entries().size();
        const StepResult result = finished(*session, [&](QObject* owner) {
            return session->export_image(owner, path("shared.png"), starbench::ExportOptions{});
        });
        REQUIRE(result.kind == StepResult::Kind::exported);
        const QString caution =
            saved_samples_message({.above = 2, .highest = 4.0, .below = 1, .lowest = -0.5});
        CHECK(result.message.endsWith(QLatin1Char(' ') + caution));
        CHECK(warnings_after(environment.log, before) == std::vector<QString>{caution});
        CHECK(stored_findings(result)->sample_format == "u8");
    }
}
