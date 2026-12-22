// SPDX-License-Identifier: GPL-3.0-or-later

// The part a process took out of an image (removed_part.h), and which processes say that they
// take one out.

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/removed_part.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <string>

using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::removed_part;
using starbench::RemovedPartForm;

namespace {

/// An image "before" with stars on a background that varies, and the same without the stars.
struct Pair {
    Image before;
    Image after;
};

Pair star_field(std::size_t width, std::size_t height, std::size_t channels) {
    Pair pair{Image(width, height, channels), Image(width, height, channels)};
    const std::size_t count = width * height * channels;
    for (std::size_t index = 0; index < count; ++index) {
        const double background = 0.05 + 0.3 * static_cast<double>(index % 97) / 97.0;
        // Every 13th sample carries a star of its own brightness, up to white.
        const double star = index % 13 == 0 ? static_cast<double>(index % 11) / 10.0 : 0.0;
        pair.after.samples()[index] = static_cast<float>(background);
        pair.before.samples()[index] =
            static_cast<float>(background + star - background * star); // screened on
    }
    return pair;
}

bool same_bits(const Image& a, const Image& b) {
    return a.sample_count() == b.sample_count() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.sample_count() * sizeof(float)) ==
               0;
}

} // namespace

TEST_CASE("removed part: added, the part is the difference and gives the image back",
          "[removed_part]") {
    const Pair pair = star_field(61, 47, 3);
    const Image part = removed_part(pair.before, pair.after, RemovedPartForm::added);
    REQUIRE(part.width() == 61);
    REQUIRE(part.height() == 47);
    REQUIRE(part.channels() == 3);
    for (std::size_t index = 0; index < part.sample_count(); ++index) {
        const float b = pair.before.samples()[index];
        const float a = pair.after.samples()[index];
        const float p = part.samples()[index];
        REQUIRE(p >= 0.0F);
        if (b > a) {
            REQUIRE(p == static_cast<float>(static_cast<double>(b) - static_cast<double>(a)));
            REQUIRE_THAT(static_cast<double>(a) + static_cast<double>(p),
                         WithinAbs(static_cast<double>(b), 1e-7));
        } else {
            REQUIRE(p == 0.0F);
        }
    }
}

TEST_CASE("removed part: screened, screen blending gives the image back", "[removed_part]") {
    const Pair pair = star_field(53, 40, 1);
    const Image part = removed_part(pair.before, pair.after, RemovedPartForm::screened);
    std::size_t stars = 0;
    for (std::size_t index = 0; index < part.sample_count(); ++index) {
        const auto b = static_cast<double>(pair.before.samples()[index]);
        const auto a = static_cast<double>(pair.after.samples()[index]);
        const auto p = static_cast<double>(part.samples()[index]);
        REQUIRE(p >= 0.0);
        REQUIRE(p <= 1.0);
        REQUIRE_THAT(a + p - a * p, WithinAbs(b, 2e-7));
        stars += p > 0.0 ? 1U : 0U;
    }
    CHECK(stars > 100);
}

TEST_CASE("removed part: where nothing was taken away, and special samples", "[removed_part]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    Image before(8, 1, 1);
    Image after(8, 1, 1);
    const float was[8] = {0.5F, 0.2F, nan, 0.5F, 1.5F, 0.9F, inf, 2.0F};
    const float is[8] = {0.5F, 0.4F, 0.1F, nan, 0.5F, 1.0F, 0.5F, 1.25F};
    for (std::size_t index = 0; index < 8; ++index) {
        before.samples()[index] = was[index];
        after.samples()[index] = is[index];
    }
    const Image added = removed_part(before, after, RemovedPartForm::added);
    const Image screened = removed_part(before, after, RemovedPartForm::screened);
    // Unchanged, made brighter by the process, NaN before, NaN after: nothing.
    for (std::size_t index = 0; index < 4; ++index) {
        CHECK(added.samples()[index] == 0.0F);
        CHECK(screened.samples()[index] == 0.0F);
    }
    // Above white before: the sum is as it is, the screened part is at most 1.
    CHECK(added.samples()[4] == 1.0F);
    CHECK(screened.samples()[4] == 1.0F);
    // White or more after: nothing can be screened onto it.
    CHECK(screened.samples()[5] == 0.0F);
    CHECK(added.samples()[5] == 0.0F);
    CHECK(std::isinf(added.samples()[6]));
    CHECK(screened.samples()[6] == 1.0F);
    CHECK(added.samples()[7] == 0.75F);
    CHECK(screened.samples()[7] == 0.0F);
}

TEST_CASE("removed part: minus infinity after the process", "[removed_part]") {
    const float inf = std::numeric_limits<float>::infinity();
    Image before(3, 1, 1);
    Image after(3, 1, 1);
    const float was[3] = {0.5F, inf, -inf};
    for (std::size_t index = 0; index < 3; ++index) {
        before.samples()[index] = was[index];
        after.samples()[index] = -inf;
    }
    const Image added = removed_part(before, after, RemovedPartForm::added);
    const Image screened = removed_part(before, after, RemovedPartForm::screened);
    for (std::size_t index = 0; index < 2; ++index) {
        CHECK(added.samples()[index] == inf);
        CHECK(screened.samples()[index] == 1.0F);
    }
    // Unchanged: nothing.
    CHECK(added.samples()[2] == 0.0F);
    CHECK(screened.samples()[2] == 0.0F);
}

TEST_CASE("removed part: sizes must agree, threads do not matter, cancelling works",
          "[removed_part]") {
    const Pair pair = star_field(900, 700, 3);
    CHECK_THROWS_AS(removed_part(pair.before, Image(900, 700, 1), RemovedPartForm::added),
                    ProcessError);
    CHECK_THROWS_AS(removed_part(pair.before, Image(899, 700, 3), RemovedPartForm::screened),
                    ProcessError);
    ExecutionContext one;
    one.thread_limit = 1;
    ExecutionContext seven;
    seven.thread_limit = 7;
    for (const RemovedPartForm form : {RemovedPartForm::added, RemovedPartForm::screened}) {
        CHECK(same_bits(removed_part(pair.before, pair.after, form, one),
                        removed_part(pair.before, pair.after, form, seven)));
    }
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(removed_part(pair.before, pair.after, RemovedPartForm::added, cancelled),
                    ProcessCancelled);
}

TEST_CASE("removed part: the star removals take out the stars, unless asked for the stars",
          "[removed_part]") {
    std::size_t removals = 0;
    for (const Process* process : starbench::all_processes()) {
        const ParameterSet defaults = process->default_parameters();
        const std::string& identifier = process->declaration().identifier;
        if (identifier == "rc_astro_star_removal" || identifier == "starnet_star_removal") {
            ++removals;
            CHECK(process->takes_out(defaults) == std::optional<std::string>("Stars"));
            for (const char* result : {"stars", "stars_unscreened"}) {
                ParameterSet parameters = defaults;
                parameters.set("result", std::string(result));
                CHECK_FALSE(process->takes_out(parameters).has_value());
            }
        } else {
            INFO(identifier);
            CHECK_FALSE(process->takes_out(defaults).has_value());
        }
    }
    CHECK(removals == 2);
}
