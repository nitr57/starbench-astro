// SPDX-License-Identifier: GPL-3.0-or-later

// World coordinates of an image: where on the sky each pixel looks (an astrometric solution), as
// the FITS World Coordinate System describes it, and the approximate pointing that the usual
// acquisition keywords give before an image is solved.
//
// The model is the gnomonic (tangent-plane, TAN) projection of the FITS WCS papers, with the
// optional polynomial distortion of the SIP convention:
// - E. W. Greisen and M. R. Calabretta, "Representations of world coordinates in FITS",
//   A&A 395, 1061 (2002) (Paper I): pixel coordinates, the reference pixel CRPIX, the linear
//   transformation CD (or PC with CDELT) to intermediate world coordinates, CRVAL, CTYPE, CUNIT;
// - M. R. Calabretta and E. W. Greisen, "Representations of celestial coordinates in FITS",
//   A&A 395, 1077 (2002) (Paper II): the projection TAN (section 5.1.3), the spherical rotation
//   to celestial coordinates (section 2.3, with LONPOLE 180 degrees, the default for zenithal
//   projections away from the north pole), RADESYS and EQUINOX (section 3.1);
// - D. L. Shupe et al., "The SIP Convention for Representing Distortion in FITS Image Headers",
//   ASP Conference Series 347, 491 (2005): the polynomials A and B added to the pixel offsets
//   before the linear transformation, and AP and BP for the way back.
//
// Pixel coordinates are those of starbench/star_measurement.h: x to the right, y downwards, the
// centre of the top left pixel at (0.5, 0.5). Starbench keeps the first row of a FITS file as the
// top row of the image (FITS files that it writes say so with ROWORDER), so the FITS pixel
// coordinates of Paper I, which put the centre of the first pixel at (1, 1), are x + 0.5 and
// y + 0.5. As crop (src/processes/crop.cpp) does, CRPIX counts from the top left pixel as
// Starbench stores the image.

#pragma once

#include <starbench/image.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// A direction on the sky in the ICRS: right ascension and declination in degrees.
struct SkyPosition {
    double ra = 0.0;
    double dec = 0.0;

    friend bool operator==(const SkyPosition&, const SkyPosition&) = default;
};

/// A position in an image in pixels, as in starbench/star_measurement.h.
struct PixelPosition {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const PixelPosition&, const PixelPosition&) = default;
};

/// The angle between two directions in degrees, accurate at every separation (it uses the
/// arctangent of the cross and dot products of the unit vectors).
[[nodiscard]] double angular_distance(const SkyPosition& a, const SkyPosition& b) noexcept;

/// The direction at an angular distance (degrees) from a position along a position angle
/// (degrees east of north).
[[nodiscard]] SkyPosition offset_position(const SkyPosition& from, double position_angle,
                                          double distance) noexcept;

/// The position angle (degrees east of north, 0 to 360) of the great circle from one direction
/// towards another.
[[nodiscard]] double position_angle(const SkyPosition& from, const SkyPosition& to) noexcept;

/// One SIP polynomial: the sum of c(p, q) u^p v^q over p + q from 0 to the order. An order of 0
/// with no coefficients is no polynomial at all (zero everywhere).
class SipPolynomial {
  public:
    SipPolynomial() = default;
    /// A polynomial of the order (0 to 9, as the convention allows) with all coefficients 0.
    explicit SipPolynomial(int order);

    [[nodiscard]] int order() const noexcept { return order_; }
    [[nodiscard]] bool empty() const noexcept;

    /// The coefficient of u^p v^q; 0 for p + q above the order.
    [[nodiscard]] double coefficient(int p, int q) const noexcept;
    /// Sets a coefficient; p + q must not exceed the order.
    void set_coefficient(int p, int q, double value);

    [[nodiscard]] double operator()(double u, double v) const noexcept;
    /// The partial derivatives with respect to u and v.
    [[nodiscard]] std::array<double, 2> gradient(double u, double v) const noexcept;

    /// Equal when every coefficient is equal, whatever the orders.
    friend bool operator==(const SipPolynomial& a, const SipPolynomial& b) noexcept;

  private:
    int order_ = 0;
    /// coefficients_[p * (order_ + 1) + q].
    std::vector<double> coefficients_;
};

/// The distortion of the SIP convention. A and B are the distortion itself: the offsets u, v of a
/// pixel from the reference pixel become u + A(u, v), v + B(u, v) before the linear
/// transformation. AP and BP approximate the way back, as a header may store them; the model
/// computes the way back exactly (see WorldCoordinates::sky_to_pixel) and only starts from them.
struct SipDistortion {
    SipPolynomial a;
    SipPolynomial b;
    SipPolynomial ap;
    SipPolynomial bp;

    /// Whether there is no distortion (A and B are empty).
    [[nodiscard]] bool empty() const noexcept { return a.empty() && b.empty(); }

    friend bool operator==(const SipDistortion&, const SipDistortion&) = default;
};

/// An astrometric solution: the gnomonic projection with the sky position of a reference pixel,
/// a linear transformation and an optional SIP distortion. Celestial coordinates are ICRS.
struct WorldCoordinates {
    /// The sky position of the reference pixel (CRVAL1, CRVAL2), in degrees.
    SkyPosition reference;
    /// The reference pixel in Starbench's pixel coordinates (CRPIX1 - 0.5, CRPIX2 - 0.5).
    PixelPosition reference_pixel;
    /// The linear transformation from pixel offsets to intermediate world coordinates in degrees
    /// (CD1_1, CD1_2, CD2_1, CD2_2): the first intermediate coordinate grows towards the east
    /// (increasing right ascension), the second towards the north.
    std::array<double, 4> matrix{};
    SipDistortion distortion;

    /// Whether the solution can be used: finite values, a declination within -90 to 90 degrees,
    /// an invertible matrix.
    [[nodiscard]] bool valid() const noexcept;

    /// The sky position of a pixel. Every pixel has one (the tangent plane covers the hemisphere
    /// around the reference).
    [[nodiscard]] SkyPosition pixel_to_sky(const PixelPosition& pixel) const;

    /// The pixel of a sky position: the exact inverse of pixel_to_sky within rounding. Nothing for
    /// a position 90 degrees or more away from the reference (the projection does not reach
    /// it), or where the distortion cannot be inverted (far outside the image it was fitted to).
    [[nodiscard]] std::optional<PixelPosition> sky_to_pixel(const SkyPosition& position) const;

    /// Arcseconds per pixel at the reference pixel, from the linear part: the square root of the
    /// absolute determinant of the matrix.
    [[nodiscard]] double pixel_scale() const noexcept;

    /// The position angle of the image's upward direction (towards its top edge as Starbench
    /// shows it) at the reference pixel, in degrees east of north, 0 to 360. An image shown with
    /// north up has 0, with east up 90.
    [[nodiscard]] double rotation() const noexcept;

    /// Whether the image as Starbench shows it is the mirror image of the sky as seen from the
    /// ground (where east is 90 degrees anticlockwise from north): the parity of the matrix.
    [[nodiscard]] bool mirrored() const noexcept;

    /// The sky position of the centre of an image of this size.
    [[nodiscard]] SkyPosition field_centre(std::size_t width, std::size_t height) const;

    /// The largest angular distance in degrees from the field centre to a corner of an image of
    /// this size: the radius of a cone that holds the whole image.
    [[nodiscard]] double field_radius(std::size_t width, std::size_t height) const;

    /// A solution without distortion whose reference pixel is the centre of an image of the size:
    /// the centre at a sky position, a pixel scale in arcseconds, the rotation and parity as
    /// rotation() and mirrored() give them.
    [[nodiscard]] static WorldCoordinates from_pointing(const SkyPosition& centre,
                                                        std::size_t width, std::size_t height,
                                                        double arcsec_per_pixel, double rotation,
                                                        bool mirrored);

    friend bool operator==(const WorldCoordinates&, const WorldCoordinates&) = default;
};

/// What read_world_coordinates found in a header.
struct WorldCoordinatesReading {
    /// The solution, when the header holds one that Starbench can use.
    std::optional<WorldCoordinates> solution;
    /// Why there is no solution although the header has world coordinate keywords (such as
    /// "the projection SIN is not supported"); empty when there is a solution or the header has
    /// no such keywords.
    std::string problem;
    /// With a solution: which distortion terms of the header are not in it, because CTYPE does not
    /// announce them (PVi_j, or SIP terms without -SIP), a sentence without its full stop;
    /// empty when there are none.
    std::string note;
};

/// Reads the solution from header keywords: CTYPE1 RA---TAN and CTYPE2 DEC--TAN (or both with
/// -SIP), CRVAL1/2, CRPIX1/2 and the linear transformation as CD1_1..CD2_2, as PC1_1..PC2_2 with
/// CDELT1/2, or as CDELT1/2 with CROTA2 (Paper II, section 6.1); CUNIT deg or absent; RADESYS ICRS,
/// or FK5 with EQUINOX 2000 or none (taken as ICRS, which differs by less than 0.03 arcseconds), or
/// no RADESYS (ICRS); LONPOLE 180 or absent, which means 0 for a reference point at the north pole
/// (CRVAL2 90), where 0 is read as well: the solution then has the right ascension CRVAL1 + 180,
/// which is the same with LONPOLE 180; with -SIP, A_ORDER, A_p_q, B_ORDER, B_p_q and optionally
/// AP_ORDER, AP_p_q, BP_ORDER, BP_p_q. Keyword values may be integers, reals or text that holds a
/// number.
[[nodiscard]] WorldCoordinatesReading read_world_coordinates(const ImageMetadata& metadata);

/// Whether the keyword belongs to a world coordinate system (FITS WCS or SIP): the ones
/// remove_world_coordinates removes.
[[nodiscard]] bool is_world_coordinate_keyword(std::string_view name);

/// Removes every world coordinate keyword (is_world_coordinate_keyword) from the metadata.
void remove_world_coordinates(ImageMetadata& metadata);

/// Replaces the world coordinate keywords of the metadata by the solution: WCSAXES, CTYPE1/2
/// (with -SIP when there is distortion), CUNIT1/2, CRVAL1/2, CRPIX1/2, CD1_1..CD2_2, RADESYS
/// ICRS, LONPOLE 180, and the SIP coefficients that are not zero. They go after the other
/// keywords, which keep their order. Throws std::invalid_argument for a solution that is not
/// valid().
void write_world_coordinates(ImageMetadata& metadata, const WorldCoordinates& solution);

/// The solution of the same sky for an image of the height whose rows are put in reverse order
/// (the top row last): y becomes height - y, which reflects the reference pixel, negates the
/// second column of the matrix and the terms of A, B, AP and BP that are odd in v, and B and BP
/// as a whole.
[[nodiscard]] WorldCoordinates with_rows_reversed(const WorldCoordinates& solution,
                                                  std::size_t height);

/// The solution of the same sky for an image whose content moved by an invertible affine map of
/// pixel positions: what lay at the position q lies at L q + o afterwards, with L the matrix
/// [matrix[0] matrix[1]; matrix[2] matrix[3]] acting on (x, y) and o the offset. Exact within
/// rounding: the reference pixel moves to L r + o; since SIP measures its offsets from the
/// reference pixel, the offsets u before and u' after are related by u = L^-1 u', so the matrix
/// becomes CD L^-1 and the distortion (A, B) becomes L (A, B)(L^-1 u'), again a pair of
/// polynomials of the same order (a linear substitution into a polynomial keeps its degree); AP
/// and BP turn alike. So moves, flips, rotations about any point and scales keep a solution
/// exactly; with_rows_reversed is the case L = diag(1, -1), o = (0, height). Throws
/// std::invalid_argument for a map that cannot be inverted or is not finite.
[[nodiscard]] WorldCoordinates with_pixels_moved(const WorldCoordinates& solution,
                                                 const std::array<double, 4>& matrix,
                                                 const PixelPosition& offset);

/// Reverses the solution in the metadata for an image of the height whose rows were put in
/// reverse order (with_rows_reversed), as reading a FITS file stored bottom-up does. World
/// coordinate keywords that read_world_coordinates cannot read are removed instead, since a
/// solution that no longer fits the pixels is worse than none. Returns whether the metadata
/// changed.
bool reverse_world_coordinate_rows(ImageMetadata& metadata, std::size_t height);

/// Where an image was pointed according to its acquisition keywords: the start for a plate
/// solver. Every part is empty when the header does not give it.
struct ApproximatePointing {
    /// The sky position: RA and DEC in degrees (numbers, or text in sexagesimal form, hours for
    /// RA), else OBJCTRA (hours) and OBJCTDEC (degrees) in sexagesimal form, else CRVAL1 and
    /// CRVAL2 where CTYPE1 and CTYPE2 name right ascension and declination.
    std::optional<SkyPosition> centre;
    /// The keywords the centre comes from: "RA/DEC", "OBJCTRA/OBJCTDEC" or "CRVAL1/CRVAL2".
    std::string centre_keywords;
    /// FOCALLEN, in millimetres.
    std::optional<double> focal_length;
    /// XPIXSZ (else PIXSIZE1, YPIXSZ, PIXSIZE2), in micrometres, and the keyword it comes from.
    /// The SBIG FITS extension (SBFITSEXT 1.0) defines XPIXSZ as the pixel width after binning,
    /// and most programs write it so.
    std::optional<double> pixel_size;
    std::string pixel_size_keyword;
    /// XBINNING; 1 when absent, and then binning_keyword is empty.
    double binning = 1.0;
    std::string binning_keyword;
    /// Arcseconds per pixel: 206.265 times pixel_size divided by focal_length, else PIXSCALE or
    /// SCALE as the header gives them; a value outside 0.01 to 3600 counts as none. A program that
    /// writes the pixel size before binning makes the first the scale of the unbinned sensor; a
    /// solver that does not succeed at this scale can try it multiplied by the binning.
    std::optional<double> pixel_scale;
    /// The keywords the scale comes from: "FOCALLEN/XPIXSZ" (or another pixel size keyword),
    /// "PIXSCALE" or "SCALE".
    std::string scale_keywords;
    /// The epoch of the observation as a Julian year (see observation_epoch).
    std::optional<double> epoch;
};

[[nodiscard]] ApproximatePointing approximate_pointing(const ImageMetadata& metadata);

/// The epoch of the observation as a Julian year (2000.0 plus days since JD 2451545.0 divided by
/// 365.25): from DATE-OBS (ISO 8601: a date, optionally with a time of day, as FITS writes it),
/// else from MJD-OBS. Times are taken as they are written (normally UTC); the difference to the
/// TCB of Gaia epochs, about a minute, does not matter for proper motions.
[[nodiscard]] std::optional<double> observation_epoch(const ImageMetadata& metadata);

/// The Julian year of an ISO 8601 date with optional time ("2024-03-01", "2024-03-01T22:15:30",
/// "2024-03-01T22:15:30.25"), nothing for other text.
[[nodiscard]] std::optional<double> julian_year_of_date(std::string_view text);

/// A sexagesimal value such as "05 35 17.3", "-05:23:28" or "+41 16 09.5", or a plain number,
/// in the unit of its first field (hours or degrees); the sign applies to all fields. Nothing
/// for other text or minutes and seconds of 60 or more.
[[nodiscard]] std::optional<double> parse_sexagesimal(std::string_view text);

} // namespace starbench
