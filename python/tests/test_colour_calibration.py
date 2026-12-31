# SPDX-License-Identifier: GPL-3.0-or-later

"""The spectrophotometric colour calibration from Python, without a network: a synthetic field of
black-body stars and a local catalogue of their spectra, written by the make_colour_field program
of the C++ tests (rendered through the ideal bands with the channel gains 0.7, 1 and 0.55);
calibrate_colour fits and applies, the parameters it returns repeat the result without the
catalogue, stars without a spectrum count as black bodies of their colour index, its refusals
say what to do, and the camera is described by its kind, a colour camera by its sensor, with the
settings of earlier versions meaning what they meant."""

import os
import subprocess
import warnings

import numpy as np
import pytest

import starbench

MAKE_FIELD = os.environ.get("STARBENCH_TEST_MAKE_COLOUR_FIELD")
pytestmark = pytest.mark.skipif(not MAKE_FIELD,
                                reason="STARBENCH_TEST_MAKE_COLOUR_FIELD is not set")

IDENTIFIER = "spectrophotometric_colour_calibration"


@pytest.fixture(scope="module")
def field(tmp_path_factory):
    folder = tmp_path_factory.mktemp("colour")
    subprocess.run([MAKE_FIELD, str(folder)], check=True)
    return folder


def catalogue(field):
    return {"local": field / "catalogue", "cache": field / "cache", "online": False}


def test_the_factors_are_fitted_and_applied(field):
    original = starbench.load_image(field / "colour.fits")
    image = original.copy()
    messages = []
    result = starbench.calibrate_colour(image, progress=messages.append, **catalogue(field))
    red, green, blue = result["factors"]
    # The ideal bands with the gains 0.7, 1 and 0.55 for the average spiral galaxy (the C++
    # tests check them within 1 % of the truth).
    assert green == 1.0
    assert red == pytest.approx(1.16, rel=0.02)
    assert blue == pytest.approx(2.62, rel=0.02)
    assert result["stars_used"] > 30
    assert result["stars_used"] + result["stars_rejected"] <= result["spectrum_stars"]
    assert result["spectrum_stars"] <= result["field_stars"] <= result["catalogue_stars"]
    assert result["magnitude_limit"] == 15.0
    assert all(0 <= scatter < 0.05 for scatter in result["scatter"])
    assert all(slope == pytest.approx(1.0, abs=0.1) for slope in result["slopes"])
    assert result["warnings"] == []
    assert result["solved"] is False
    assert result["summary"].startswith("Factors red ")
    assert result["summary"].endswith(" All of them had a spectrum.")
    assert messages[-1] == result["summary"]
    # Every star of the field has a spectrum: none is taken through its colour index.
    assert result["colour_index_stars"] == 0
    assert result["colour_index_stars_used"] == 0
    assert result["spectrum_stars_used"] == result["stars_used"]
    assert result["colour_index_as"] is None
    used = [star for star in result["stars"] if star["used"]]
    assert len(used) == result["stars_used"]
    for star in used:
        assert star["left_out"] is None
        assert star["expected_from"] == "spectrum"
        assert star["bp_rp"] is not None
        assert len(star["expected_colour"]) == 2 and len(star["measured_colour"]) == 2
    assert any(star["left_out"] for star in result["stars"])

    # The parameters repeat the result without the catalogue, bit for bit.
    parameters = result["parameters"]
    assert parameters["factors"] == "given"
    assert parameters["red_factor"] == red
    again = original.copy()
    starbench.spectrophotometric_colour_calibration(again, **parameters)
    np.testing.assert_array_equal(again.samples, image.samples)
    assert not np.array_equal(original.samples, image.samples)


@pytest.fixture(scope="module")
def field_without_spectra(tmp_path_factory):
    folder = tmp_path_factory.mktemp("colour_without_spectra")
    subprocess.run([MAKE_FIELD, str(folder), "without-spectra"], check=True)
    return folder


def test_stars_without_a_spectrum_count_as_black_bodies(field_without_spectra):
    image = starbench.load_image(field_without_spectra / "colour.fits")
    result = starbench.calibrate_colour(image, apply=False, **catalogue(field_without_spectra))
    # The same factors as with the spectra, within what the C++ tests allow.
    assert result["factors"][0] == pytest.approx(1.16, rel=0.02)
    assert result["factors"][2] == pytest.approx(2.62, rel=0.02)
    assert result["spectrum_stars"] == 0
    assert result["colour_index_stars"] > 30
    assert result["colour_index_stars_used"] == result["stars_used"] > 30
    assert result["colour_index_as"] == "black_body"
    assert result["colour_index_uncertainty"] == (0.05, 0.05)
    assert result["unreliable_colour_index"] == 0
    assert "No star in the image has a spectrum" in result["warnings"][0]
    assert "None of them had a spectrum" in result["summary"]
    for star in result["stars"]:
        assert star["expected_from"] == "black_body"
        assert star["bp_rp"] is not None
    with pytest.raises(starbench.ProcessError, match="have a spectrum, and the fit needs"):
        starbench.calibrate_colour(image, apply=False, colour_index_stars=False,
                                   **catalogue(field_without_spectra))


def test_the_header_keeps_the_curves_and_the_white(field):
    image = starbench.load_image(field / "colour.fits")
    starbench.calibrate_colour(image, white_reference="sun_measured", camera="mono",
                               red_filter="ideal_red", **catalogue(field))
    kept = {entry.name: entry.value for entry in image.keywords if entry.name.startswith("CAL")}
    assert kept == {"CALWHITE": "sun_measured", "CALSENS": "flat_qe", "CALFRONT": "none",
                    "CALGLASS": "none", "CALRED": "ideal_red", "CALGREEN": "ideal_green",
                    "CALBLUE": "ideal_blue"}

    # Only fitting writes nothing.
    untouched = starbench.load_image(field / "colour.fits")
    starbench.calibrate_colour(untouched, apply=False, **catalogue(field))
    assert not any(entry.name.startswith("CAL") for entry in untouched.keywords)


def test_only_fitting_leaves_the_image(field):
    image = starbench.load_image(field / "colour.fits")
    before = image.samples.copy()
    result = starbench.calibrate_colour(image, apply=False, white_reference="sun_measured",
                                        **catalogue(field))
    np.testing.assert_array_equal(image.samples, before)
    assert result["parameters"]["white_reference"] == "sun_measured"


def test_an_image_without_a_solution_is_refused_or_solved_first(field):
    image = starbench.load_image(field / "unsolved.fits")
    with pytest.raises(starbench.ProcessError, match="Solve it first: Process > Astrometry"):
        starbench.calibrate_colour(image, **catalogue(field))
    result = starbench.calibrate_colour(image, solve_first=True, **catalogue(field))
    assert result["solved"] is True
    assert starbench.read_world_coordinates(image) is not None
    assert result["factors"][0] == pytest.approx(1.16, rel=0.02)


def test_the_process_function_needs_given_factors(field):
    image = starbench.load_image(field / "colour.fits")
    assert starbench.process(IDENTIFIER).uses_catalogue
    with pytest.raises(starbench.ProcessError, match="starbench.calibrate_colour"):
        starbench.spectrophotometric_colour_calibration(image)
    with pytest.raises(starbench.ParameterError, match="calibrate_colour fits the factors"):
        starbench.calibrate_colour(image, factors="given", **catalogue(field))


def test_refusals_say_what_to_do(field):
    image = starbench.load_image(field / "colour.fits")
    with pytest.raises(starbench.ProcessError, match="The star catalogue cannot give the stars"):
        starbench.calibrate_colour(image, cache=field / "empty", online=False)
    with pytest.raises(
        starbench.ParameterError, match="'no_such_curve' of red_filter is not available"
    ):
        starbench.calibrate_colour(image, red_filter="no_such_curve", **catalogue(field))
    mono = starbench.Image(image.samples[1:2].copy())
    mono.keywords = image.keywords
    with pytest.raises(starbench.ProcessError, match="needs a colour image of three channels"):
        starbench.calibrate_colour(mono, **catalogue(field))


def test_an_exception_from_the_progress_callback_stops_it(field):
    image = starbench.load_image(field / "colour.fits")
    before = image.samples.copy()

    def progress(message):
        raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        starbench.calibrate_colour(image, progress=progress, **catalogue(field))
    np.testing.assert_array_equal(image.samples, before)


def test_the_camera_as_its_owner_knows_it(field):
    """A colour camera by its sensor, one choice by maker and model; the settings of earlier
    versions, which named the channels' curves, mean the same camera and the same factors."""
    declaration = starbench.process(IDENTIFIER)
    sensors = {option.identifier: option
               for option in declaration.parameter("colour_sensor").choices}
    assert sensors["spcc.sony_imx571"].group == "Sony"
    assert sensors["spcc.sony_imx571"].label == "IMX571"
    red = {option.identifier: option for option in declaration.parameter("red_filter").choices}
    assert not red["ideal_red"].unusual
    assert red["spcc.sony_imx571.red"].unusual
    # A copy of another curve is not offered, and stays valid.
    sensor = [option.identifier for option in declaration.parameter("sensor").choices]
    assert "spcc.sony_imx" not in sensor

    image = starbench.load_image(field / "colour.fits")
    not_known = starbench.calibrate_colour(image.copy(), **catalogue(field))
    earlier = starbench.calibrate_colour(image.copy(), red_filter="ideal_red",
                                         green_filter="ideal_green", blue_filter="ideal_blue",
                                         **catalogue(field))
    by_kind = starbench.calibrate_colour(image.copy(), camera="mono", **catalogue(field))
    assert earlier["factors"] == by_kind["factors"] == not_known["factors"]
    colour = starbench.calibrate_colour(image.copy(), camera="colour",
                                        colour_sensor="spcc.sony_imx571", **catalogue(field))
    assert len(colour["factors"]) == 3
    hidden = starbench.calibrate_colour(image.copy(), camera="mono", sensor="spcc.sony_imx",
                                        **catalogue(field))
    assert len(hidden["factors"]) == 3


def test_a_flux_calibration_that_goes_is_named(field):
    image = starbench.load_image(field / "colour.fits")
    starbench.calibrate_flux(image, **catalogue(field))
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.calibrate_colour(image, apply=False, **catalogue(field))
    assert starbench.read_flux_scale(image) is not None
    with pytest.warns(UserWarning, match="flux calibration"):
        starbench.calibrate_colour(image, **catalogue(field))
    assert starbench.read_flux_scale(image) is None
    # Nothing is left to remove.
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.calibrate_colour(image, **catalogue(field))


def test_duo_narrowband_keeps_rgb_and_can_run_without_stars(field):
    image = starbench.load_image(field / "colour.fits")
    before = image.samples.copy()
    sensor = "spcc.sony_imx477"
    starbench.duo_narrowband_calibration(image, factors="response", colour_sensor=sensor)
    assert image.samples.shape == before.shape
    ratios = image.samples / before
    for channel in ratios:
        np.testing.assert_allclose(channel, channel[0, 0], rtol=2e-6)
    assert np.max(ratios) == pytest.approx(1.0)
    assert np.min(ratios) < 1.0

    with pytest.raises(starbench.ParameterError, match="starbench.duo_narrowband_calibration"):
        starbench.calibrate_colour(image, duo_narrowband=True, factors="response",
                                   colour_sensor=sensor, **catalogue(field))


def test_duo_narrowband_gaia_replays_without_a_catalogue(tmp_path):
    field = tmp_path / "duo"
    subprocess.run([MAKE_FIELD, str(field), "duo"], check=True)
    image = starbench.load_image(field / "colour.fits")
    replay = image.copy()
    result = starbench.calibrate_colour(image, duo_narrowband=True,
                                        colour_sensor="spcc.sony_imx477", **catalogue(field))
    assert max(result["factors"]) == pytest.approx(1.0)
    assert result["parameters"]["factors"] == "given"
    assert result["colour_index_stars_used"] == 0
    starbench.duo_narrowband_calibration(replay, **result["parameters"])
    np.testing.assert_array_equal(replay.samples, image.samples)


def test_duo_narrowband_reports_the_physical_fallback():
    image = starbench.Image(np.full((3, 90, 90), 0.1, dtype=np.float32))
    with pytest.warns(UserWarning, match="Kept the physical balance") as caught:
        starbench.duo_narrowband_calibration(
            image, factors="response", mode="balanced", colour_sensor="spcc.sony_imx477")
    assert len(caught) == 1


@pytest.mark.parametrize("sigma, quantized", [(3.0, False), (3.0, True), (2.5, True), (2.2, True)])
def test_duo_narrowband_does_not_balance_a_noise_only_red_channel(sigma, quantized):
    rng = np.random.default_rng(42)
    samples = np.full((3, 512, 512), 100, dtype=np.float32)
    red = rng.normal(100, sigma, size=samples.shape[1:])
    samples[0] = np.rint(red) if quantized else red
    samples[1:, 256:] = 400
    physical = starbench.Image(samples / 65535)
    balanced = physical.copy()
    camera = {"factors": "response", "colour_sensor": "spcc.sony_imx477"}
    starbench.duo_narrowband_calibration(physical, **camera)
    with pytest.warns(UserWarning, match="Kept the physical balance"):
        starbench.duo_narrowband_calibration(balanced, mode="balanced", **camera)
    np.testing.assert_array_equal(balanced.samples, physical.samples)


def test_duo_narrowband_keeps_a_coherent_one_count_step():
    # Independent structures in red and cyan, with very bright outliers in red.
    samples = np.full((3, 512, 521), 100, dtype=np.float32)
    samples[0, 256:] += 1
    samples[0, 90:108, 90:108] = 60000
    samples[1:, :, 170:] += 10
    physical = starbench.Image(samples / 65535)
    balanced = physical.copy()
    turned = starbench.Image(np.rot90(samples, axes=(1, 2)).copy() / 65535)
    camera = {"factors": "response", "colour_sensor": "spcc.sony_imx477"}
    starbench.duo_narrowband_calibration(physical, **camera)
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        starbench.duo_narrowband_calibration(balanced, mode="balanced", strength=1.0, **camera)
        starbench.duo_narrowband_calibration(turned, mode="balanced", strength=1.0, **camera)
    relative = balanced.samples[:, 0, 0] / physical.samples[:, 0, 0]
    assert relative[0] / relative[1] == pytest.approx(4.0)
    np.testing.assert_array_equal(turned.samples, np.rot90(balanced.samples, axes=(1, 2)))


def test_duo_narrowband_needs_spectra_or_equal_gains(field_without_spectra):
    image = starbench.load_image(field_without_spectra / "colour.fits")
    with pytest.raises(starbench.ProcessError, match="Sensor and filter only") as refused:
        starbench.calibrate_colour(image, duo_narrowband=True, colour_sensor="spcc.sony_imx477",
                                   **catalogue(field_without_spectra))
    assert "Fewest stars" not in str(refused.value)
