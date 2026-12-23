// SPDX-License-Identifier: GPL-3.0-or-later

// Positions of older catalogues brought to the frame of Annotation (ICRS at J2000): precession
// from the equator and equinox of a Besselian epoch (B1875 of the constellation boundaries and
// Barnard's list, B1950 of the other older tables), and galactic coordinates.
//
// Precession follows the IAU 1976 model: J. H. Lieske, T. Lederle, W. Fricke and B. Morando,
// "Expressions for the Precession Quantities Based upon the IAU (1976) System of Astronomical
// Constants", Astronomy and Astrophysics 58 (1977) 1-16, the angles zeta, z and theta of their
// table 5 between two epochs, applied as J. Meeus, "Astronomical Algorithms" (2nd ed., 1998),
// chapter 21, writes it. Besselian epochs are turned into Julian dates by the length of the
// tropical year of 1900 (Lieske 1979). The small differences between the old FK4 frame and ICRS
// (the elliptic terms of aberration, at most 0.34 arcseconds, and the equinox correction of
// about half an arcsecond) are left out: together they are under an arcsecond, which does not show
// in a marker, and the positions are taken as good to half an arcminute at best (set_precision).
//
// Galactic coordinates are turned into ICRS by the rotation of the Hipparcos catalogue (ESA,
// "The Hipparcos and Tycho Catalogues", SP-1200, 1997, volume 1, section 1.5.3, equation
// 1.5.11), which defines the galactic system in ICRS.

#pragma once

#include <starbench/world_coordinates.h>

namespace starbench::detail::annotation {

/// The Julian date of a Besselian epoch, such as 1950.0.
[[nodiscard]] double besselian_epoch_date(double epoch) noexcept;

/// A position of the mean equator and equinox of one Julian date, at that of another.
[[nodiscard]] SkyPosition precessed(const SkyPosition& position, double from_date,
                                    double to_date) noexcept;

/// A position of the equator and equinox of a Besselian epoch (1875, 1950) at J2000, taken as
/// ICRS.
[[nodiscard]] SkyPosition from_besselian(const SkyPosition& position, double epoch) noexcept;

/// The reverse: a position at J2000 at the equator and equinox of a Besselian epoch.
[[nodiscard]] SkyPosition to_besselian(const SkyPosition& position, double epoch) noexcept;

/// Galactic longitude and latitude in degrees as ICRS right ascension and declination.
[[nodiscard]] SkyPosition from_galactic(double longitude, double latitude) noexcept;

} // namespace starbench::detail::annotation
