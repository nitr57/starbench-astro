// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic star fields for the tests of the plate solver: a sky of invented catalogue stars
// around a centre, with a distribution of magnitudes like that of Gaia DR3
// (catalogue/sky_density.h), and an image of it rendered through a known solution (gnomonic
// projection with optional SIP distortion), with noise, saturated stars, hot pixels, a gradient,
// stars that the catalogue lacks and catalogue stars that the image lacks, and proper motions
// between the catalogue's epoch and the image's. Fields for the colour calibration have
// black-body stars with spectra, rendered through a camera's curves with known channel gains.
// Everything follows from the seed; no standard distribution is used (they differ between
// libraries).

#pragma once

#include <starbench/image.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace starbench {
struct CameraResponse;
} // namespace starbench

namespace starbench::test {

/// What a synthetic field looks like.
struct FieldSpec {
    SkyPosition centre{150.0, 30.0};
    std::size_t width = 640;
    std::size_t height = 480;
    /// Arcseconds per pixel, the rotation (degrees east of north of the image's up direction) and
    /// the parity, as WorldCoordinates::from_pointing takes them.
    double scale = 2.0;
    double rotation = 0.0;
    bool mirrored = false;
    /// SIP distortion of terms of order 2 to distortion_order (0 for none), displacing the
    /// corners by about distortion pixels.
    int distortion_order = 0;
    double distortion = 0.0;
    /// The epoch of the image (Julian year); the catalogue's positions are those of 2016.0.
    double epoch = gaia_dr3_epoch;
    /// A share of the stars moves fast: proper_motion mas/yr in a random direction.
    double fast_share = 0.0;
    double proper_motion = 0.0;
    /// The density of the sky as a share of Gaia's mean density, and about how many of its stars
    /// fall into the image: the sky goes down to the magnitude where they do.
    double density = 0.5;
    std::size_t image_stars = 1500;
    /// The radius of the sky around the centre in degrees; 0 for 1.5 field radii.
    double sky_radius = 0.0;
    /// The noise of one pixel, the background, and a gradient across the image (added at the
    /// right edge).
    double noise = 0.001;
    double background = 0.05;
    double gradient = 0.0;
    std::size_t hot_pixels = 0;
    /// Shares of stars in the image that the catalogue lacks, and of catalogue stars that the
    /// image lacks.
    double extra_stars = 0.0;
    double missing_stars = 0.0;
    /// Each catalogue star lies this many pixels (a standard deviation in each axis) off where
    /// the solution puts it in the image, as seeing and the catalogue's own errors move stars.
    double jitter = 0.0;
    std::size_t channels = 1;
    unsigned seed = 1;
};

/// A rendered field.
struct SyntheticField {
    /// The solution the image was rendered through (reference pixel at the image's centre).
    WorldCoordinates truth;
    /// The catalogue's stars.
    std::vector<CatalogueSource> sky;
    Image image;
};

[[nodiscard]] SyntheticField make_field(const FieldSpec& spec);

/// A field for the colour calibration: black-body stars (catalogue_test_support.h) whose
/// spectra the catalogue has, rendered through a camera's curves with known channel gains, so
/// that the calibration must give the factors of true_colour_factors back. The stars do not
/// move (no proper motions) and none is saturated.
struct ColourFieldSpec {
    SkyPosition centre{150.0, 30.0};
    std::size_t width = 480;
    std::size_t height = 360;
    double scale = 3.0;
    double rotation = 20.0;
    /// Catalogue stars in a cone of 1.2 field radii, G evenly from brightest to faintest; a
    /// share of them has a spectrum.
    std::size_t stars = 220;
    double brightest = 9.0;
    double faintest = 14.0;
    double spectrum_share = 1.0;
    /// Every star's BP and RP: its colour index is the one the colour-temperature relation of
    /// star_colour.h gives its temperature (the stars are black bodies), with G, BP and RP in
    /// agreement. Interstellar reddening dims every star by 10^(-0.4 A (lambda / 550 nm)^-1.3)
    /// with A = extinction (magnitudes at 550 nm), which reddens its BP - RP by A times the
    /// difference of that law at 511 and 777 nm (the middles of BP and RP); colour_noise adds a
    /// normal error of that standard deviation (magnitudes) to each colour index.
    double extinction = 0.0;
    double colour_noise = 0.0;
    /// The camera's curves; null for the ideal bands with the flat sensor. (Held by pointer so
    /// that this header leaves out starbench/spectral_calibration.h, whose method named signals
    /// the app's tests, which include Qt, cannot read.)
    std::shared_ptr<const CameraResponse> camera;
    std::array<double, 3> gains{0.7, 1.0, 0.55};
    std::array<double, 3> background{0.02, 0.03, 0.015};
    double noise = 0.0005;
    double fwhm = 3.0;
    /// The solution in the header keywords; the header always has the position (RA, DEC), the
    /// scale (FOCALLEN, XPIXSZ) and DATE-OBS a capture program writes, from which the image can
    /// be solved.
    bool solved = true;
    /// Every sample raised to this power after rendering: 1 for a linear image, 0.5 for one
    /// stretched as a square root.
    double power = 1.0;
    unsigned seed = 1;
};

struct ColourField {
    WorldCoordinates truth;
    std::vector<CatalogueSource> sky;
    /// The spectra of the sources that have one, by source_id.
    std::map<std::int64_t, SampledSpectrum> spectra;
    std::shared_ptr<const CameraResponse> camera;
    Image image;
};

[[nodiscard]] ColourField make_colour_field(const ColourFieldSpec& spec);

/// The camera of the ideal bands (ideal_red, ideal_green, ideal_blue) with the flat sensor.
[[nodiscard]] std::shared_ptr<const CameraResponse> ideal_test_camera();

/// The factors that make the white reference neutral, green 1, for a camera with the gains.
[[nodiscard]] std::array<double, 3> true_colour_factors(const CameraResponse& camera,
                                                        const Curve& white,
                                                        const std::array<double, 3>& gains);

/// A catalogue in memory that answers queries by going through every source, as the archive
/// would answer them (brightest first, equal G by source_id, positions at the query's epoch).
/// It plays a local catalogue stored down to stored_through as well: a query of the stored tiles
/// alone (ConeQuery::stored_only) is answered down to that G at most.
class MemoryCatalogue : public StarCatalogue {
  public:
    explicit MemoryCatalogue(std::vector<CatalogueSource> sky,
                             std::map<std::int64_t, SampledSpectrum> spectra = {})
        : sky_(std::move(sky)), spectra_(std::move(spectra)) {}

    [[nodiscard]] ConeResult query(const ConeQuery& query,
                                   const QueryControl& control = {}) const override;

    /// Called with each query before it is answered; it may throw (CatalogueError) or set flags.
    std::function<void(const ConeQuery&)> before_query;

    [[nodiscard]] std::size_t queries() const { return queries_; }
    /// Queries of the stored tiles alone, and other queries whose limit lies beyond
    /// stored_through: those that a catalogue stored so deep would have sent to the archive.
    [[nodiscard]] std::size_t stored_queries() const { return stored_queries_; }
    [[nodiscard]] std::size_t archive_queries() const { return archive_queries_; }

    /// How deep the stars are stored; minus infinity for none.
    double stored_through = std::numeric_limits<double>::infinity();

    /// What identity() says: empty unless a test gives one.
    std::string identity_text;
    [[nodiscard]] std::string identity() const override { return identity_text; }

  private:
    std::vector<CatalogueSource> sky_;
    /// Given with the stars that have one when a query asks for spectra.
    std::map<std::int64_t, SampledSpectrum> spectra_;
    mutable std::atomic<std::size_t> queries_{0};
    mutable std::atomic<std::size_t> stored_queries_{0};
    mutable std::atomic<std::size_t> archive_queries_{0};
};

/// The largest distance in pixels, over a grid of 9 by 9 points across an image of the size,
/// between a point and where the solved solution puts the sky position that the truth gives it.
[[nodiscard]] double pixel_error(const WorldCoordinates& solved, const WorldCoordinates& truth,
                                 std::size_t width, std::size_t height);

} // namespace starbench::test
