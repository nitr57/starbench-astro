# SPDX-License-Identifier: GPL-3.0-or-later

"""Field Illumination from Python: the falloff of a synthetic flat, the correction test of a
frame divided by it, the header's situation and the refusals."""

import numpy as np
import pytest

import starbench

HEIGHT = 400
WIDTH = 600
CENTRE_X = 280.0
CENTRE_Y = 210.0


def falloff():
    """cos^4 falloff about (CENTRE_X, CENTRE_Y), the radius scaled to the half diagonal."""
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH] + 0.5
    r = np.hypot(x - CENTRE_X, y - CENTRE_Y) / (0.5 * np.hypot(WIDTH, HEIGHT))
    return np.cos(np.arctan(0.3 * r)) ** 4


def corner_falloff(shape):
    centre = shape[HEIGHT // 2, WIDTH // 2]
    corners = [shape[0, 0], shape[0, -1], shape[-1, 0], shape[-1, -1]]
    return float(np.mean([1.0 - c / centre for c in corners]))


def flat_image(offset=0.0, seed=1):
    rng = np.random.default_rng(seed)
    data = offset + 0.5 * falloff() + rng.normal(0.0, 0.0005, (HEIGHT, WIDTH))
    image = starbench.Image(data.astype(np.float32))
    image.keywords = [starbench.Keyword("IMAGETYP", "Master Flat"),
                      starbench.Keyword("HISTORY", None, "subtracted from every frame: dark.fits")]
    return image


def corrected(left=0.0, seed=2):
    rng = np.random.default_rng(seed)
    shape = falloff()
    light = left + 0.02 * shape + rng.normal(0.0, 0.0005, shape.shape)
    return (light / (shape / np.median(shape))).astype(np.float32)


def test_flat_falloff_and_centre():
    report = starbench.inspect_illumination(flat_image())
    assert report["situation"] == "flat" and report["situation_from_header"]
    overall = report["overall"]
    assert overall["falloff"] == pytest.approx(corner_falloff(falloff()), abs=0.004)
    assert overall["centre_known"]
    assert overall["centre_x"] == pytest.approx(CENTRE_X, abs=4.0)
    assert overall["centre_y"] == pytest.approx(CENTRE_Y, abs=4.0)
    assert len(overall["tiles"]) == 9 and overall["tiles"][4] == pytest.approx(1.0)
    assert overall["radial"][0][1] > overall["radial"][-1][1]
    kinds = [finding["kind"] for finding in report["findings"]]
    assert "falloff" in kinds and "flat_level" in kinds
    assert "falloff in the flat" in report["verdict"]
    assert report["correction"] is None


def test_correction_right_and_over_corrected():
    flat = flat_image()
    right = starbench.inspect_illumination(corrected(), situation="corrected", flat=flat)
    test = right["correction"]
    assert test["tested"] and test["judged"]
    assert abs(test["error"]) <= max(3.0 * test["error_error"], 0.002)
    kinds = [finding["kind"] for finding in right["findings"]]
    assert "correct" in kinds and "over_corrected" not in kinds

    over = starbench.inspect_illumination(corrected(left=0.0015), situation="corrected",
                                          flat=flat)
    assert over["correction"]["offset"] == pytest.approx(0.0015, rel=0.2)
    assert "over_corrected" in [finding["kind"] for finding in over["findings"]]


def test_flat_of_another_size_is_refused():
    other = np.full((HEIGHT, WIDTH - 10), 0.5, dtype=np.float32)
    report = starbench.inspect_illumination(corrected(), situation="corrected", flat=other)
    assert not report["correction"]["tested"]
    assert "pixel grid" in report["correction"]["problem"]
    assert report["overall"]["fitted"]


def test_images_and_paths(tmp_path):
    path = tmp_path / "flat.fits"
    starbench.save_image(flat_image(), path)
    report = starbench.inspect_illumination(path, images=True, dust=False)
    assert not report["dust_searched"]
    assert report["background"].width == WIDTH
    flattened = report["flattened"].samples
    assert flattened.shape == (1, HEIGHT, WIDTH)
    assert np.median(flattened[0, :20, :20]) == pytest.approx(
        np.median(flattened[0, 190:210, 290:310]), rel=0.01)


def test_refusals():
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_illumination(flat_image(), situation="dark")
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_illumination(flat_image(), cells=8)
    # A stack is measured as it is: no bias or dark.
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_illumination(corrected(), situation="stack", offset=flat_image())


def stack_image(keyword, value):
    image = starbench.Image(corrected())
    image.keywords = [starbench.Keyword(keyword, value)]
    return image


def test_stack_from_the_header_and_chosen():
    for keyword in ("NCOMBINE", "STACKCNT", "NSTACK"):
        report = starbench.inspect_illumination(stack_image(keyword, 25), dust=False)
        assert report["situation"] == "stack" and report["situation_from_header"]
        assert report["stack_evidence"] == f"{keyword} = 25"
        assert report["frames"] == 25
        assert not report["flat_divided"] and not report["mosaic"]
        assert not report["offset_known"]
        kinds = [finding["kind"] for finding in report["findings"]]
        assert "stack" in kinds and "offset_unknown" not in kinds
        assert report["verdict"].startswith("This is a stack of 25 frames; its header does not")
    chosen = starbench.inspect_illumination(corrected(), situation="stack", dust=False)
    assert chosen["situation"] == "stack" and not chosen["situation_from_header"]
    # The same figures as measured as a flat-corrected image: only the words differ.
    same = starbench.inspect_illumination(corrected(), situation="corrected", dust=False)
    assert chosen["overall"]["falloff"] == same["overall"]["falloff"]


def test_flat_search_beside_and_above(tmp_path):
    lights = tmp_path / "night" / "lights"
    lights.mkdir(parents=True)
    (tmp_path / "night" / "masters").mkdir()
    starbench.save_image(flat_image(), tmp_path / "night" / "masters" / "flat_L.fits")
    light = starbench.Image(corrected())
    light.keywords = [starbench.Keyword("IMAGETYP", "Light Frame"),
                      starbench.Keyword("HISTORY", None,
                                        "divided by master flat flat_L.fits normalised by the "
                                        "mean")]
    starbench.save_image(light, lights / "light.fits")
    report = starbench.inspect_illumination(lights / "light.fits", dust=False)
    assert report["flat_origin"] == "named" and report["flat_place"] == "above_folder"
    assert report["flat"].endswith("flat_L.fits")
    assert report["correction"]["tested"]
    search = report["flat_search"]
    assert search["named"] == "flat_L.fits" and search["taken"] == 0
    assert search["candidates"][0]["place"] == "above_folder"

    # Two that fit: none is taken; one given by path is chosen.
    starbench.save_image(flat_image(), lights / "flat_L.fits")
    report = starbench.inspect_illumination(lights / "light.fits", dust=False)
    assert report["correction"] is None and report["flat_origin"] is None
    assert len(report["flat_search"]["candidates"]) == 2
    assert report["flat_search"]["taken"] is None
    chosen = starbench.inspect_illumination(lights / "light.fits", flat=lights / "flat_L.fits",
                                            dust=False)
    assert chosen["flat_origin"] == "chosen" and chosen["flat_search"] is None
