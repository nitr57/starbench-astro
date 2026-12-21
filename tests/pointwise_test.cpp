// SPDX-License-Identifier: GPL-3.0-or-later

// The declared property ProcessDeclaration::pointwise, checked for every process that declares
// it: the result for a set of pixels arranged as an image of their own (a crop, every k-th pixel,
// any choice of rows and columns) is the result for the whole image at those pixels, bit for bit,
// for the defaults, the examples of every point list and every option of every choice.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstring>
#include <string>
#include <variant>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

/// The processes that declare themselves pointwise.
std::vector<const Process*> pointwise_processes() {
    std::vector<const Process*> result;
    for (const Process* process : starbench::all_processes()) {
        if (process->declaration().pointwise) {
            result.push_back(process);
        }
    }
    return result;
}

/// The defaults and the examples of every point list, each with every option of every choice
/// (one choice at a time, the others at their defaults), but for the options with which the
/// process measures the image (ProcessDeclaration::measures_image_when).
std::vector<ParameterSet> parameter_sets(const Process& process) {
    std::vector<ParameterSet> bases{process.default_parameters()};
    for (const auto& parameter : process.declaration().parameters) {
        if (const auto* list = std::get_if<starbench::PointListParameter>(&parameter.kind)) {
            for (const auto& example : list->examples) {
                ParameterSet set = process.default_parameters();
                set.set(parameter.identifier, example);
                bases.push_back(set);
            }
        }
    }
    std::vector<ParameterSet> sets;
    for (const ParameterSet& base : bases) {
        sets.push_back(base);
        for (const auto& parameter : process.declaration().parameters) {
            if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
                for (const auto& option : choice->options) {
                    if (option.identifier != choice->default_value) {
                        ParameterSet set = base;
                        set.set(parameter.identifier, option.identifier);
                        if (starbench::pointwise_with(set)) {
                            sets.push_back(set);
                        }
                    }
                }
            }
        }
    }
    return sets;
}

/// The pixels of image at the given columns and rows, as an image of their own.
Image pick(const Image& image, const std::vector<std::size_t>& columns,
           const std::vector<std::size_t>& rows) {
    Image picked(columns.size(), rows.size(), image.channels());
    picked.metadata() = image.metadata();
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t v = 0; v < rows.size(); ++v) {
            for (std::size_t u = 0; u < columns.size(); ++u) {
                picked.at(u, v, c) = image.at(columns[u], rows[v], c);
            }
        }
    }
    return picked;
}

std::vector<std::size_t> range(std::size_t first, std::size_t end, std::size_t step) {
    std::vector<std::size_t> values;
    for (std::size_t value = first; value < end; value += step) {
        values.push_back(value);
    }
    return values;
}

/// Whether the samples are the same bits (NaN equals NaN); metadata is not compared.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(),
                       a.samples().size() * sizeof(float)) == 0;
}

Image applied(const Process& process, Image image, const ParameterSet& parameters) {
    process.apply(image, parameters);
    return image;
}

} // namespace

TEST_CASE("pointwise processes keep the size and make no selection", "[process][pointwise]") {
    for (const Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        if (declaration.pointwise) {
            CHECK(declaration.keeps_size);
            CHECK_FALSE(declaration.makes_selection);
            CHECK(declaration.external_tool.empty());
        }
    }
    CHECK_FALSE(starbench::ProcessDeclaration{}.pointwise);
    CHECK_FALSE(pointwise_processes().empty());
}

TEST_CASE("the settings with which a pointwise process measures the image name its choices",
          "[process][pointwise]") {
    for (const Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        CHECK((declaration.pointwise || declaration.measures_image_when.empty()));
        CHECK(starbench::pointwise_with(process->default_parameters()) == declaration.pointwise);
        for (const auto& condition : declaration.measures_image_when) {
            CAPTURE(condition.parameter);
            const auto* parameter = declaration.find_parameter(condition.parameter);
            REQUIRE(parameter != nullptr);
            const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter->kind);
            REQUIRE(choice != nullptr);
            REQUIRE_FALSE(condition.options.empty());
            for (const std::string& option : condition.options) {
                CAPTURE(option);
                CHECK(option != choice->default_value);
                ParameterSet set = process->default_parameters();
                set.set(condition.parameter, option);
                CHECK_FALSE(starbench::pointwise_with(set));
            }
        }
    }
}

TEST_CASE("a pointwise process gives on chosen pixels what it gives there on the whole image",
          "[process][pointwise]") {
    for (const Process* process : pointwise_processes()) {
        CAPTURE(process->declaration().identifier);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            Image image = starbench::test::varied_image(97, 61, channels, 5);
            starbench::test::add_special_values(image, 3);
            for (const ParameterSet& parameters : parameter_sets(*process)) {
                // A set the size refuses (the chroma of curves on one channel) has no result.
                if (process->check_for(parameters, starbench::ImageSize{
                                                       image.width(), image.height(), channels})) {
                    continue;
                }
                const Image whole = applied(*process, image, parameters);

                // A crop.
                const auto crop_columns = range(13, 54, 1);
                const auto crop_rows = range(7, 36, 1);
                CHECK(same_samples(
                    applied(*process, pick(image, crop_columns, crop_rows), parameters),
                    pick(whole, crop_columns, crop_rows)));

                // Every k-th pixel in each direction, from several offsets.
                for (const std::size_t k : {2U, 3U, 5U}) {
                    for (const std::size_t offset : {std::size_t{0}, k - 1}) {
                        CAPTURE(k, offset);
                        const auto columns = range(offset, image.width(), k);
                        const auto rows = range(offset, image.height(), k);
                        CHECK(
                            same_samples(applied(*process, pick(image, columns, rows), parameters),
                                         pick(whole, columns, rows)));
                    }
                }

                // Any choice of rows and columns: in another order, some twice, the last ones.
                const std::vector<std::size_t> columns{96, 0, 4, 4, 50, 8, 95};
                const std::vector<std::size_t> rows{60, 1, 30, 2, 2};
                CHECK(same_samples(applied(*process, pick(image, columns, rows), parameters),
                                   pick(whole, columns, rows)));
            }
        }
    }
}
