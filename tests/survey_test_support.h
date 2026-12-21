// SPDX-License-Identifier: GPL-3.0-or-later

// A stand-in for hips2fits, the cutout service of the CDS, in the tests of the survey reference
// (starbench/sky_survey.h): a transport that reads the grid from the request's URL as the
// service does (the parameters width, height and wcs, a JSON object of FITS world coordinate
// keywords) and answers with a FITS file of that grid whose samples are an invented sky. No
// network is involved. The FITS file is written here byte by byte as the FITS Standard 4.0
// describes it (80-character records, 2880-byte blocks, big-endian IEEE floats), independently
// of the engine's reader.

#pragma once

#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::test {

/// The grid of a hips2fits request.
struct HipsGrid {
    std::string hips;
    std::size_t width = 0;
    std::size_t height = 0;
    WorldCoordinates grid;
};

/// The grid that the URL of a hips2fits request asks for; nothing for another URL.
std::optional<HipsGrid> hips2fits_grid(std::string_view url);

/// An invented sky: its value at a position, NaN where it has none.
using SurveySky = std::function<double(const SkyPosition&)>;

/// The FITS file of the grid with the sky's value at each pixel centre, as 32-bit floats, its
/// world coordinates as CD keywords.
std::string survey_fits(const HipsGrid& grid, const SurveySky& sky);

/// The sky of the tests of the interfaces (fake_curl for the command line, Python and MCP): a
/// glow of 3 rayleighs with a nebula of 1 degree (sigma) and 10 rayleighs around RA 83.8, Dec 22
/// and clumps of 4 to 8 arcminutes over 10 x 8 degrees, seen at a resolution of 6 arcminutes.
double plain_survey_sky(const SkyPosition& at);

/// A transport that answers hips2fits requests from a sky.
class FakeSurvey : public HttpTransport {
  public:
    enum class Mode {
        /// Answers each request.
        answer,
        /// The first host fails with HTTP 503; the mirror answers.
        first_host_down,
        /// Both hosts fail with HTTP 503.
        both_down,
        /// Refuses with HTTP 400 and the service's JSON.
        refuse,
        /// Sets the flag given to cancel() and fails as a transport does when it is cancelled.
        cancel,
    };

    explicit FakeSurvey(SurveySky sky, Mode mode = Mode::answer)
        : sky_(std::move(sky)), mode_(mode) {}

    HttpResponse post(const HttpRequest& request, const std::atomic<bool>* cancel) override;
    HttpResponse get(const HttpRequest& request, const std::atomic<bool>* cancel) override;

    /// The flag the mode cancel sets.
    void cancel(std::atomic<bool>* flag) { flag_ = flag; }

    /// The URLs asked for, in order.
    [[nodiscard]] std::vector<std::string> urls() const;

  private:
    SurveySky sky_;
    Mode mode_;
    std::atomic<bool>* flag_ = nullptr;
    mutable std::mutex mutex_;
    std::vector<std::string> urls_;
};

} // namespace starbench::test
