// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the process broadband_star_colour (starbench/broadband_star_colour.h): the colours
// of stars through the target curves, the colour temperatures of stars measured in the image's
// own channels, and the recolouring of the stars in the image.
//
// Colours are kept as the natural logarithms of red over green and blue over green relative to
// the white reference (the white reference gives 0, 0), and given to the recolouring as linear
// red, green and blue of BT.709 luminance 1.
//
// The idea of giving narrowband stars the broadband colour of the black body that their
// narrowband ratio implies is that of R. Raupach, Planck Star Color Mapping,
// https://github.com/DrRaupach/PSCM (GPL-3.0); no code of it is used.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_colour.h>
#include <starbench/synthetic_photometry.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace starbench::detail {

/// A colour as natural logarithms of red over green and blue over green.
using LogColour = std::array<double, 2>;

/// The linear red, green and blue of BT.709 luminance 1 of a colour.
[[nodiscard]] std::array<double, 3> unit_luminance_colour(const LogColour& colour) noexcept;

/// The colours of spectra and black bodies through the target curves, relative to the white
/// reference. Black bodies are integrated over the wavelengths of the sampled spectra (as the
/// colour calibration does), so that their colours and those of spectra compare.
class TargetColours {
  public:
    /// Throws CurveError for curves that cannot be used.
    TargetColours(const CameraResponse& target, const Curve& white);

    [[nodiscard]] LogColour spectrum(std::span<const double> fluxes) const;
    /// Temperatures from coolest_black_body to hottest_black_body K.
    [[nodiscard]] LogColour black_body(double temperature) const;

  private:
    SyntheticPhotometry spectra_;
    BlackBodyPhotometry bodies_;
    std::array<double, 3> white_{};
};

/// The colours black bodies give in the image's own channels (absolute signals, as a camera
/// measures them before any colour balance), and the temperature whose colour fits a measured
/// one best.
class ChannelTemperature {
  public:
    /// The temperatures searched.
    static constexpr double coolest = 2500.0;
    static constexpr double hottest = 40000.0;

    /// Throws CurveError for curves that cannot be used.
    explicit ChannelTemperature(const CameraResponse& channels);

    [[nodiscard]] LogColour colour(double temperature) const;
    /// The colours of a spectrum sampled on the grid of the catalogue's spectra.
    [[nodiscard]] LogColour spectrum(std::span<const double> fluxes) const;
    /// The colours of the white reference in the channels.
    [[nodiscard]] LogColour white(const Curve& white_reference) const;

    /// The temperature whose colour lies nearest the measured one in the sense of least squares
    /// weighted by the variances (an infinite variance leaves the colour out); nothing when no
    /// colour has a finite variance or no colour changes with the temperature.
    [[nodiscard]] std::optional<double> fit(const LogColour& measured,
                                            const LogColour& variance) const;

  private:
    CameraResponse channels_;
    SyntheticPhotometry spectra_;
    BlackBodyPhotometry bodies_;
    /// ln T and the colours on a grid from coolest to hottest.
    std::vector<double> log_temperatures_;
    std::vector<LogColour> colours_;
    /// Whether each colour changes with the temperature.
    std::array<bool, 2> informative_{};
};

/// The background around a star: a quadratic surface in the offsets dx, dy (pixels) from its
/// centre, with the terms of 1, dx, dy, dx^2, dx dy and dy^2.
struct BackgroundSurface {
    std::array<double, 6> terms{};

    [[nodiscard]] double at(double dx, double dy) const noexcept {
        return terms[0] + dx * (terms[1] + dx * terms[3] + dy * terms[4]) +
               dy * (terms[2] + dy * terms[5]);
    }
    /// A level without slopes.
    [[nodiscard]] static BackgroundSurface flat(double level) noexcept {
        BackgroundSurface surface;
        surface.terms[0] = level;
        return surface;
    }
};

/// The light of a star in each channel above its local background.
struct ChannelFluxes {
    std::array<double, 3> flux{};
    /// From the noise of the annulus: that of the aperture's pixels and that of the fitted
    /// background. The photon noise of the star itself is not in it.
    std::array<double, 3> variance{};
    /// The local background per channel (a surface fitted to the annulus, which follows a
    /// nebula's gradient and curvature) and its noise per pixel.
    std::array<BackgroundSurface, 3> background{};
    std::array<double, 3> noise{};
    /// The background was measured: the annulus has enough pixels with values.
    bool has_background = false;
    /// The light was measured too: the aperture lies inside the image and has values.
    bool measured = false;
};

/// The radii of the photometry, in pixels.
struct ApertureRadii {
    double aperture = 0.0;
    double inner = 0.0;
    double outer = 0.0;
};

/// Measures a star at its centre: the light in the aperture less the background surface fitted
/// to the annulus (with outliers clipped). For a saturated star (clip above 0) only the pixels
/// whose samples all lie below clip count, in the aperture as in the annulus: the wings, not the
/// flat core.
[[nodiscard]] ChannelFluxes measure_channels(const Image& image, double x, double y,
                                             const ApertureRadii& radii, double clip);

/// A star for the recolouring: its fitted profile in the brightness of the image, its local
/// background per channel, and the colour it is to take (nothing: left as it is, but its light
/// still counts where it overlaps others).
struct RecolourStar {
    double x = 0.0;
    double y = 0.0;
    /// The height of the profile above the background.
    double amplitude = 0.0;
    /// The standard deviations along the longest and the shortest axis, and the direction of
    /// the longest in radians from the x axis towards the y axis.
    double sigma_long = 1.0;
    double sigma_short = 1.0;
    double angle = 0.0;
    /// The local background per channel.
    std::array<BackgroundSurface, 3> background{};
    std::optional<std::array<double, 3>> colour;
};

struct RecolourOptions {
    /// 0 to 1: how far the stars' colours go to the target colours.
    double strength = 1.0;
    /// 0 to 4: the saturation of the target colours (1 as they are, 0 grey).
    double saturation = 1.0;
    /// 0.5 to 3: the profiles widened by this, so that the footprints take in the halos.
    double reach = 1.5;
    /// The level of the brightness at which a footprint ends: the noise of one pixel.
    double threshold = 0.0;
};

/// Recolours the stars of a colour image, row by row: in each star's footprint the light above
/// the local background keeps its luminance and takes the colour of the star (shared among
/// overlapping stars by their profiles), fading out over the outer third of the footprint;
/// samples outside every footprint are not touched. Colours outside the range 0 to 1 (widened
/// to the samples) are moved into it as move_into_range does. Returns the pixels changed. The
/// result is the same with any number of threads; throws ProcessCancelled.
std::size_t recolour_stars(Image& image, std::span<const RecolourStar> stars,
                           const RecolourOptions& options, const ExecutionContext& context);

} // namespace starbench::detail
