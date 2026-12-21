// SPDX-License-Identifier: GPL-3.0-or-later

// The PSF signal of a frame: the light of its stars measured inside their fitted profiles,
// against its noise and the spread of its background, per channel. From it come two weights by
// which integrate_frames can weigh frames of one target: the PSF signal weight, which ranks
// frames by transparency, seeing and noise together, and the PSF signal to noise ratio. What it
// measures is written as header keywords where frames are calibrated (mono frames) and debayered
// (colour frames), before registration resamples them, and read back by integrate_frames.
// docs/architecture.md (section "Weighting frames by their PSF signal") gives the method and its
// sources.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Which stars are measured.
struct PsfSignalOptions {
    /// The brightest stars measured, at most. From 1 to 1000000.
    std::size_t most_stars = 24576;
    /// Stars with a sample above this level are left out: a share of the highest sample of
    /// the channel (saturation_relative) or a sample value. From 0 (exclusive) to 1.
    double saturation_level = 1.0;
    bool saturation_relative = true;
    /// The measurement region of each star, the ellipse of the fitted profile at a tenth of its
    /// maximum, is grown by this factor. From 0.5 to 4.
    double growth = 1.0;
};

/// The PSF signal of one channel.
struct PsfSignalChannel {
    /// The sum over the measured stars of the samples above the star's fitted local background,
    /// less that background, inside the star's measurement region: sum of f.
    double flux = 0.0;
    /// The sum over the same stars of f / (pi r_x r_y), r_x and r_y the semi-axes of the
    /// measurement region: how concentrated the light is.
    double mean_flux = 0.0;
    /// M*: the median of b - v over the samples v with 0 < v < b, b the large-scale background
    /// of the channel at the scale of 256 pixels.
    double background = 0.0;
    /// N*: 2.48308 times the median absolute deviation of the same distances, an estimate of
    /// the noise from the background alone.
    double background_noise = 0.0;
    /// The stars measured.
    std::size_t stars = 0;
};

/// The profile measure_psf_signal fits, as the keyword PSFSGTYP names it: an elliptical Moffat
/// profile of exponent 4. Frames measured with the exponent fitted per star carry "Moffat".
inline constexpr std::string_view psf_signal_profile = "Moffat4";

/// The PSF signal of a frame, per channel.
struct PsfSignal {
    std::vector<PsfSignalChannel> channels;
    /// The profile the stars were fitted with (PSFSGTYP): psf_signal_profile where
    /// measure_psf_signal measured it; as the header gives it where read_psf_signal read it,
    /// empty where the header has no PSFSGTYP.
    std::string profile{psf_signal_profile};
};

/// Measures the PSF signal of every channel of the frame: the stars found and fitted with an
/// elliptical Moffat profile of exponent 4 per channel (starbench/star_measurement.h),
/// saturated stars and stars at the edge left out. A channel without stars has flux 0. Throws
/// ParameterError for options outside their ranges and ProcessCancelled. The result is the same
/// with any number of threads.
[[nodiscard]] PsfSignal measure_psf_signal(const Image& frame, const PsfSignalOptions& options = {},
                                           const ExecutionContext& context = {});

/// The PSF signal weight c1 (sum of f) (sum of f / A) / (c2 sigma_n M*), with c1 = 8.0832e-6,
/// c2 = 9.0e6 and sigma_n the noise of the channel; 0 where the channel has no flux, and where
/// the noise or M* is not positive. The constants bring the weights of usual frames near 1.
[[nodiscard]] double psf_signal_weight(const PsfSignalChannel& channel, double noise);

/// The PSF signal to noise ratio c3 (sum of f)^2 / (c4 sigma_n^2), with c3 = 1.350e-7 and
/// c4 = 4.987e6; 0 where the channel has no flux or the noise is not positive.
[[nodiscard]] double psf_snr(const PsfSignalChannel& channel, double noise);

/// The header keywords of the PSF signal, per channel nn = 00, 01, ...: PSFFLXnn (sum of f),
/// PSFMFLnn (sum of the mean fluxes), PSFMSTnn (M*), PSFNSTnn (N*), PSFSGNnn (stars), and
/// PSFSGTYP (the profile fitted, signal.profile; left out where that is empty).
[[nodiscard]] std::vector<HeaderKeyword> psf_signal_keywords(const PsfSignal& signal);

/// Whether a keyword is one psf_signal_keywords writes.
[[nodiscard]] bool is_psf_signal_keyword(const std::string& name);

/// The PSF signal of channels channels from the header, if every channel has PSFFLXnn, PSFMFLnn,
/// PSFMSTnn and PSFSGNnn with finite values, none negative; PSFNSTnn and PSFSGTYP are read
/// where present.
[[nodiscard]] std::optional<PsfSignal> read_psf_signal(const ImageMetadata& metadata,
                                                       std::size_t channels);

} // namespace starbench
