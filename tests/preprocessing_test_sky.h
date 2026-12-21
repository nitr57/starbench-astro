// SPDX-License-Identifier: GPL-3.0-or-later

// The sky of the synthetic nights (preprocessing_test_frames.h) for the tests that plate solve
// their stacks: the stars of nights_field where the lights point (nights_pointing, nights_scale,
// north up), and a local catalogue of them built through the fake archive
// (catalogue_test_support.h) as 'catalogue build' builds one, so that nothing asks the network.

#pragma once

#include "catalogue_test_support.h"
#include "preprocessing_test_frames.h"

#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

namespace starbench::test {

/// The stars of nights_field on the sky, with source ids of Gaia's kind (which hold the sky
/// tile).
inline std::vector<CatalogueSource> nights_sky() {
    const WorldCoordinates truth =
        WorldCoordinates::from_pointing({nights_pointing[0], nights_pointing[1]}, nights_width,
                                        nights_height, nights_scale, 0.0, false);
    std::vector<CatalogueSource> sky;
    std::int64_t serial = 1;
    for (const SyntheticStar& star : nights_field()) {
        sky.push_back(make_source(truth.pixel_to_sky({star.x, star.y}),
                                  static_cast<float>(14.0 - 2.5 * std::log10(star.flux)), serial++,
                                  false, std::numeric_limits<float>::quiet_NaN(),
                                  std::numeric_limits<float>::quiet_NaN()));
    }
    return sky;
}

/// Builds a local catalogue of nights_sky in folder: a radius of one degree about
/// nights_pointing, down to G = 20.
inline void build_nights_catalogue(const std::filesystem::path& folder) {
    FakeArchive archive(nights_sky());
    CatalogueBuildRequest request;
    request.centre = {nights_pointing[0], nights_pointing[1]};
    request.radius = 1.0;
    request.magnitude_limit = 20.0;
    build_local_catalogue(folder, request, archive);
}

} // namespace starbench::test
