# SPDX-License-Identifier: GPL-3.0-or-later

"""The flux calibration from Python, without a network: the synthetic field of black-body stars
and the local catalogue of their spectra that the make_colour_field program of the C++ tests
writes. calibrate_flux measures and writes the zero points into the header, the parameters it
returns record them again without the catalogue, read_flux_scale reads them back, the samples
can be scaled to janskys per square arcsecond, and the refusals say what to do. (The C++ tests
check the zero points against invented instruments of known throughput.)"""

import math
import os
import subprocess
import warnings

import numpy as np
import pytest

import starbench

MAKE_FIELD = os.environ.get("STARBENCH_TEST_MAKE_COLOUR_FIELD")
pytestmark = pytest.mark.skipif(not MAKE_FIELD,
                                reason="STARBENCH_TEST_MAKE_COLOUR_FIELD is not set")


@pytest.fixture(scope="module")
def field(tmp_path_factory):
    folder = tmp_path_factory.mktemp("flux")
    subprocess.run([MAKE_FIELD, str(folder)], check=True)
    return folder


def catalogue(field):
    return {"local": field / "catalogue", "cache": field / "cache", "online": False}


def keyword(image, name):
    for entry in image.keywords:
        if entry.name == name:
            return entry.value
    return None


def test_the_zero_points_are_measured_and_recorded(field):
    original = starbench.load_image(field / "colour.fits")
    image = original.copy()
    messages = []
    result = starbench.calibrate_flux(image, progress=messages.append, **catalogue(field))
    assert len(result["zero_points"]) == 3
    assert result["stars_used"] > 30
    assert result["warnings"] == []
    assert messages[-1] == result["summary"]
    assert result["summary"].startswith("Zero points (AB) red ")
    for zero_point, factor, error, slope in zip(result["zero_points"], result["factors"],
                                                result["zero_point_errors"], result["slopes"]):
        assert factor == pytest.approx(3631 * 10 ** (-0.4 * zero_point))
        assert 0 < error < 0.02
        assert slope == pytest.approx(1.0, abs=0.05)
    assert result["passbands"] == ("ideal_red", "ideal_green", "ideal_blue")
    assert result["pixel_scale"] == pytest.approx(3.0)
    assert 420 < result["pivot_wavelengths"][2] < 480
    used = [star for star in result["stars"] if star["used"]]
    assert len(used) == result["stars_used"]
    for star in used:
        assert star["left_out"] is None
        assert star["expected_from"] == "spectrum"
        assert len(star["expected"]) == 3 and len(star["measured"]) == 3

    # The samples stay; the header holds the zero points.
    np.testing.assert_array_equal(image.samples, original.samples)
    assert keyword(image, "PHOTSYS") == "AB"
    assert keyword(image, "PHOTZP_G") == pytest.approx(result["zero_points"][1])
    scale = starbench.read_flux_scale(image)
    assert scale["zero_points"] == pytest.approx(result["zero_points"])
    assert scale["samples_scaled"] is False
    assert starbench.read_flux_scale(original) is None

    # The parameters record the same without the catalogue.
    parameters = result["parameters"]
    assert parameters["measurement"] == "given"
    again = original.copy()
    starbench.flux_calibration(again, **parameters)
    assert starbench.read_flux_scale(again) == scale


def test_a_process_that_removes_the_calibration_says_so(field):
    image = starbench.load_image(field / "colour.fits")
    starbench.calibrate_flux(image, **catalogue(field))
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.apply(image, "crop", width=300, height=200)
    assert starbench.read_flux_scale(image) is not None
    with pytest.warns(UserWarning, match="flux calibration"):
        starbench.apply(image, "invert")
    assert starbench.read_flux_scale(image) is None
    # Nothing is left to remove.
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.apply(image, "invert")


def test_a_header_edit_that_changes_a_part_of_the_calibration_warns(field):
    image = starbench.load_image(field / "colour.fits")
    starbench.calibrate_flux(image, **catalogue(field))
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.image_header(image, edits="set OBJECT = 'Field'\nset PHOTZP_G / measured")
    with pytest.warns(UserWarning, match=r"a part of the flux calibration.*\(PHOTZP_G\)"):
        starbench.image_header(image, edits="set PHOTZP_G = 20.0 / by hand")
    # The edit is made all the same.
    assert starbench.read_flux_scale(image)["zero_points"][1] == pytest.approx(20.0)
    # Removed as a whole, there is none left that could be wrong.
    names = [k.name for k in image.keywords if k.name.startswith(("PHOT", "PHZ", "PHP", "PHM",
                                                                  "FLUX"))]
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.image_header(image, edits="\n".join(f"remove {name}" for name in names))
    assert starbench.read_flux_scale(image) is None


def test_the_samples_can_be_scaled_to_surface_brightness(field):
    image = starbench.load_image(field / "colour.fits")
    result = starbench.calibrate_flux(image, sample_scale="scale", **catalogue(field))
    scale = starbench.read_flux_scale(image)
    assert scale["samples_scaled"] is True
    assert keyword(image, "BUNIT") == "Jy/arcsec**2"
    # A sample of 1 Jy/arcsec^2 is 8.9 mag/arcsec^2: every channel has that zero point now.
    for zero_point in scale["zero_points"]:
        assert zero_point - 2.5 * math.log10(1.0 / 3.0 ** 2) == pytest.approx(
            2.5 * math.log10(3631), abs=1e-9)
    # The sky: the median, in mag/arcsec^2, as the measurement found it (samples are planes of
    # channels).
    for channel, sky in enumerate(result["sky_brightness"]):
        median = float(np.median(image.samples[channel]))
        assert -2.5 * math.log10(median / 3631) == pytest.approx(sky, abs=0.01)


def test_refusals_say_what_to_do(field):
    image = starbench.load_image(field / "unsolved.fits")
    with pytest.raises(starbench.ProcessError, match="Solve it first"):
        starbench.calibrate_flux(image, **catalogue(field))
    solved = starbench.load_image(field / "colour.fits")
    assert starbench.process("flux_calibration").uses_catalogue
    with pytest.raises(starbench.ProcessError, match="starbench.calibrate_flux"):
        starbench.flux_calibration(solved)
    with pytest.raises(starbench.ParameterError, match="calibrate_flux measures the scale"):
        starbench.calibrate_flux(solved, measurement="given", **catalogue(field))
    with pytest.raises(starbench.ProcessError, match="the fit needs at least 1000"):
        starbench.calibrate_flux(solved, apply=False, fewest_stars=1000, **catalogue(field))
