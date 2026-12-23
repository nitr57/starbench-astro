# SPDX-License-Identifier: GPL-3.0-or-later

"""The plate solver from Python, without a network: a synthetic field and a local catalogue of its
sky, written by the make_plate_field program of the C++ tests, solved with the hint of its header
keywords and with one given; the solution written into the header; the failures with their status,
and cancellation from the progress callback."""

import os
import subprocess

import pytest

import starbench

MAKE_FIELD = os.environ.get("STARBENCH_TEST_MAKE_PLATE_FIELD")
pytestmark = pytest.mark.skipif(not MAKE_FIELD,
                                reason="STARBENCH_TEST_MAKE_PLATE_FIELD is not set")

# The field of make_plate_field: centred at RA 150, Dec +30, 2 arcsec/pixel, turned by 30 degrees.
CENTRE = (150.0, 30.0)


@pytest.fixture(scope="module")
def field(tmp_path_factory):
    folder = tmp_path_factory.mktemp("plate")
    subprocess.run([MAKE_FIELD, str(folder / "field.fits"), str(folder / "catalogue")],
                   check=True)
    return folder


def test_a_field_is_solved_from_its_header(field):
    image = starbench.load_image(field / "field.fits")
    assert starbench.read_world_coordinates(image) is None
    messages = []
    result = starbench.solve(image, local=field / "catalogue", online=False,
                             cache=field / "cache", progress=messages.append)
    solution = result["solution"]
    assert solution.field_centre(640, 480) == pytest.approx(CENTRE, abs=1e-5)
    assert solution.pixel_scale == pytest.approx(2.0, rel=1e-4)
    assert solution.rotation == pytest.approx(30.0, abs=0.02)
    assert not solution.mirrored
    assert result["order"] == 2
    assert result["centre"] == pytest.approx(CENTRE, abs=1e-5)
    assert result["rms_pixels"] < 0.2
    assert result["catalogue_depth"] >= result["search_depth"] > 8.0
    assert result["catalogue_source"] == "the local catalogue"
    assert result["hint_offset"] == pytest.approx(0.11, abs=0.01)
    assert result["hint_scale_ratio"] == pytest.approx(2.0 / 2.0627, rel=1e-3)
    assert result["epoch"] == pytest.approx(2024.17, abs=0.01)
    assert len(result["matches"]) > 100
    for match in result["matches"]:
        x, y = solution.sky_to_pixel(match["ra"], match["dec"])
        assert abs(x - match["x"]) < 1 and abs(y - match["y"]) < 1
        assert match["residual_pixels"] < 1
    assert any(message.startswith("Trying the field") for message in messages)
    # Applied: the header holds it, and a saved file keeps it.
    assert starbench.read_world_coordinates(image) == solution
    starbench.save_image(image, field / "solved.fits")
    assert starbench.read_world_coordinates(
        starbench.load_image(field / "solved.fits")) == solution


def test_a_hint_given_and_no_distortion(field):
    image = starbench.load_image(field / "field.fits")
    result = starbench.solve(image, centre=(150.05, 29.98), focal_length=1000, pixel_size=9.7,
                             order=0, local=field / "catalogue", online=False,
                             cache=field / "cache", apply=False, threads=1)
    assert result["solution"].a == {}
    assert result["solution"].pixel_scale == pytest.approx(2.0, rel=1e-4)
    assert starbench.read_world_coordinates(image) is None


def test_an_image_solved_before_starts_from_its_solution(field):
    image = starbench.load_image(field / "field.fits")
    before = starbench.WorldCoordinates.from_pointing(CENTRE, 640, 480, 2.0, rotation=30.0)
    starbench.write_world_coordinates(image, before)
    # The other keywords give a centre 5 degrees off and twice the scale.
    changed = {"OBJCTRA": "10 20 00", "FOCALLEN": 200.0}
    image.keywords = [(keyword.name, changed.get(keyword.name, keyword.value), keyword.comment)
                      for keyword in image.keywords]
    options = {"radius": 0, "local": field / "catalogue", "online": False,
               "cache": field / "cache", "apply": False}
    result = starbench.solve(image, **options)
    assert result["centre"] == pytest.approx(CENTRE, abs=1e-5)
    assert result["hint_offset"] == pytest.approx(0.0, abs=1e-4)
    assert result["hint_scale_ratio"] == pytest.approx(1.0, rel=1e-4)
    # What is given goes before the solution.
    result = starbench.solve(image, centre=(150.02, 30.0), **options)
    assert result["hint_offset"] == pytest.approx(0.0173, abs=1e-3)
    assert result["hint_scale_ratio"] == pytest.approx(1.0, rel=1e-4)
    result = starbench.solve(image, scale=2.1, **options)
    assert result["hint_offset"] == pytest.approx(0.0, abs=1e-4)
    assert result["hint_scale_ratio"] == pytest.approx(2.0 / 2.1, rel=1e-3)


def test_failures_say_why(field):
    image = starbench.load_image(field / "field.fits")
    with pytest.raises(starbench.PlateSolveError, match="no match within 0.00 degrees") as caught:
        starbench.solve(image, centre=(150.5, 30.0), radius=0, local=field / "catalogue",
                        online=False, cache=field / "cache")
    assert caught.value.status == "no_match"
    with pytest.raises(starbench.PlateSolveError, match="online queries are off") as caught:
        starbench.solve(image, online=False, cache=field / "empty")
    assert caught.value.status == "no_catalogue"
    with pytest.raises(ValueError, match="either scale or focal_length"):
        starbench.solve(image, scale=2.0, focal_length=400, pixel_size=4)
    with pytest.raises(starbench.ParameterError):
        starbench.solve(image, order=7, local=field / "catalogue", online=False)
    assert starbench.read_world_coordinates(image) is None


def test_blind_solving_without_skyshot(field, monkeypatch):
    monkeypatch.delenv("STARBENCH_SKYSHOT", raising=False)
    monkeypatch.delenv("STARBENCH_SKYSHOT_INDEX", raising=False)
    image = starbench.load_image(field / "field.fits")
    image.keywords = []
    # Without a centre: the blind solver is asked, and without Skyshot says why it gave none.
    with pytest.raises(starbench.PlateSolveError, match="Skyshot was not found") as caught:
        starbench.solve(image, local=field / "catalogue", online=False, cache=field / "cache")
    assert caught.value.status == "no_hint"
    with pytest.raises(starbench.PlateSolveError) as caught:
        starbench.solve(image, local=field / "catalogue", online=False, cache=field / "cache",
                        blind="off")
    assert caught.value.status == "no_hint"
    assert "Skyshot" not in str(caught.value)
    with pytest.raises(ValueError, match="when_needed"):
        starbench.solve(image, blind="sometimes")
    # The folder of its index.
    assert starbench.skyshot_index() is None
    starbench.set_skyshot_index(field)
    try:
        assert starbench.skyshot_index() == str(field)
    finally:
        starbench.set_skyshot_index(None)
    assert starbench.skyshot_index() is None


def test_an_exception_of_the_progress_callback_stops_the_search(field):
    image = starbench.load_image(field / "field.fits")

    def progress(message):
        if message.startswith("Trying"):
            raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        starbench.solve(image, local=field / "catalogue", online=False, cache=field / "cache",
                        progress=progress)
    assert starbench.read_world_coordinates(image) is None
